/*
 * libzip: reading and writing ZIP archives (stored and deflate). See include/libzip.h.
 *
 * The format (PKWARE APPNOTE): local file headers with the data, then the central directory (one record
 * per entry), then the end of central directory record. Everything is little-endian.
 */
#define DMOD_ENABLE_REGISTRATION ON
#include "dmod.h"
#include "libzip.h"
#include "dmcomp.h"
#include <string.h>

#define SIG_LOCAL           0x04034b50u
#define SIG_CENTRAL         0x02014b50u
#define SIG_EOCD            0x06054b50u

#define LOCAL_SIZE          30u
#define CENTRAL_SIZE        46u
#define EOCD_SIZE           22u
#define EOCD_MAX_COMMENT    65535u

#define FLAG_ENCRYPTED      0x0001u
#define FLAG_STRONG         0x0040u

#define CHUNK_SIZE          2048u
#define MAX_DEPTH           16
#define MAX_ENTRIES         0xFFFFu
#define SIZE_LIMIT          0xFFFFFFF0u     /* of an archive and of a file in it (no ZIP64) */
#define DOS_DATE_DEFAULT    0x0021u         /* 1980-01-01 */

#define VERSION_STORED      10u
#define VERSION_DEFLATE     20u
#define MADE_BY_UNIX        ((3u << 8) | 20u)
#define UNIX_FILE_ATTR      ((0100644u) << 16)
#define UNIX_DIR_ATTR       (((040755u) << 16) | 0x10u)

struct libzip_reader
{
    void*           file;
    uint32_t        archive_size;
    uint32_t        cd_offset;
    uint32_t        cd_size;
    int             count;
    uint8_t*        cd;                     /* the central directory */
    int             cursor_index;           /* where the last libzip_entry() stopped */
    uint32_t        cursor_offset;
    char            path[LIBZIP_PATH_MAX];
    uint8_t         chunk[CHUNK_SIZE];
};

struct libzip_writer
{
    void*           file;
    int             error;                  /* the first failure: the archive is not usable after it */
    uint32_t        offset;                 /* where the next local header goes */
    uint32_t        count;
    uint8_t*        cd;                     /* the central directory so far */
    uint32_t        cd_size;
    uint32_t        cd_capacity;
    char            path[LIBZIP_PATH_MAX];  /* the archive */
    char            source[LIBZIP_PATH_MAX];/* the file or directory being added */
    char            name[LIBZIP_NAME_MAX];  /* its name in the archive */
    libzip_entry_t  view;                   /* what the progress callback gets */
    uint8_t         chunk[CHUNK_SIZE];
};

/* ------------------------------------------------------------------------------------------------ */
/*                                         Little helpers                                           */
/* ------------------------------------------------------------------------------------------------ */

static uint16_t Rd16( const uint8_t* p )
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t Rd32( const uint8_t* p )
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void Wr16( uint8_t* p, uint32_t v )
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void Wr32( uint8_t* p, uint32_t v )
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static const uint32_t g_crc_table[16] =
{
    0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
    0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
};

static uint32_t Crc32( uint32_t crc, const void* data, size_t size )
{
    const uint8_t* p = data;
    crc = ~crc;
    for( size_t i = 0; i < size; i++ )
    {
        crc = (crc >> 4) ^ g_crc_table[(crc ^ p[i]) & 0x0F];
        crc = (crc >> 4) ^ g_crc_table[(crc ^ (p[i] >> 4)) & 0x0F];
    }
    return ~crc;
}

static bool IsSafeName( const char* name )
{
    if( name == NULL || name[0] == '\0' || name[0] == '/' || name[0] == '\\' )
    {
        return false;
    }
    if( name[1] == ':' )                                    /* "C:..." */
    {
        return false;
    }
    size_t component = 0;                                   /* the length of the component so far */
    size_t dots = 0;                                        /* ... and how much of it is dots */
    for( size_t i = 0; i <= LIBZIP_NAME_MAX; i++ )
    {
        char c = name[i];
        if( c == '/' || c == '\\' || c == '\0' )
        {
            if( component == 2 && dots == 2 )
            {
                return false;
            }
            if( c == '\0' )
            {
                return true;
            }
            component = 0;
            dots = 0;
            continue;
        }
        component++;
        if( c == '.' )
        {
            dots++;
        }
    }
    return false;                                           /* too long */
}

static bool IsDir( const char* path )
{
    void* dir = Dmod_OpenDir( path );
    if( dir == NULL )
    {
        return false;
    }
    Dmod_CloseDir( dir );
    return true;
}

/* Creates the directories of `path` (all of it with `include_last`, else without the last component). */
static int MakeDirs( char* path, bool include_last )
{
    size_t length = strlen( path );
    for( size_t i = 1; i <= length; i++ )
    {
        bool end = path[i] == '\0';
        if( path[i] != '/' && !( end && include_last ) )
        {
            continue;
        }
        char saved = path[i];
        path[i] = '\0';
        int made = IsDir( path ) ? 0 : Dmod_MakeDir( path, 0755 );
        if( made != 0 && !IsDir( path ) )
        {
            path[i] = saved;
            return LIBZIP_ERR_IO;
        }
        path[i] = saved;
    }
    return LIBZIP_OK;
}

static void CloseReader( libzip_reader_t reader );

static bool FileSize32( void* file, uint32_t* size )
{
    Dmod_FileSize_t value = Dmod_FileSize( file );
    if( value > SIZE_LIMIT )
    {
        return false;
    }
    *size = (uint32_t)value;
    return true;
}

static bool ReadAt( void* file, uint32_t offset, void* buffer, size_t size )
{
    if( Dmod_FileSeek( file, (Dmod_FileOffset_t)offset, DMOD_SEEK_SET ) != 0 )
    {
        return false;
    }
    return size == 0 || Dmod_FileRead( buffer, 1, size, file ) == size;
}

/* ------------------------------------------------------------------------------------------------ */
/*                                           Reading                                                */
/* ------------------------------------------------------------------------------------------------ */

/* Looks for the end of central directory record in the last 64 kB of the file; `record` gets its EOCD_SIZE bytes. */
static int FindEocd( libzip_reader_t reader, uint8_t* record )
{
    uint32_t size = reader->archive_size;
    if( size < EOCD_SIZE )
    {
        return LIBZIP_ERR_FORMAT;
    }
    uint32_t floor = size > EOCD_SIZE + EOCD_MAX_COMMENT ? size - EOCD_SIZE - EOCD_MAX_COMMENT : 0;
    uint32_t end = size;                                    /* the window is [start, end) */

    for( int window = 0; window < 80; window++ )
    {
        uint32_t start = end > CHUNK_SIZE ? end - CHUNK_SIZE : 0;
        if( !ReadAt( reader->file, start, reader->chunk, end - start ) )
        {
            return LIBZIP_ERR_IO;
        }
        if( end - start >= EOCD_SIZE )
        {
            for( uint32_t p = end - start - EOCD_SIZE + 1; p > 0; p-- )
            {
                const uint8_t* candidate = &reader->chunk[p - 1];
                uint32_t at = start + p - 1;
                if( Rd32( candidate ) == SIG_EOCD && at >= floor
                 && (uint64_t)at + EOCD_SIZE + Rd16( candidate + 20 ) <= size )
                {
                    memcpy( record, candidate, EOCD_SIZE );
                    return LIBZIP_OK;
                }
            }
        }
        if( start == 0 || start <= floor )
        {
            break;
        }
        end = start + EOCD_SIZE - 1;                        /* a signature may straddle two windows */
    }
    return LIBZIP_ERR_FORMAT;
}

/* Parses the central directory record at `offset`; `next` is where the following one starts. */
static int ParseRecord( libzip_reader_t reader, uint32_t offset, libzip_entry_t* entry, uint32_t* local_offset, uint32_t* next )
{
    if( (uint64_t)offset + CENTRAL_SIZE > reader->cd_size )
    {
        return LIBZIP_ERR_FORMAT;
    }
    const uint8_t* r = &reader->cd[offset];
    if( Rd32( r ) != SIG_CENTRAL )
    {
        return LIBZIP_ERR_FORMAT;
    }
    uint32_t name_length = Rd16( r + 28 );
    uint32_t total = CENTRAL_SIZE + name_length + Rd16( r + 30 ) + Rd16( r + 32 );
    if( (uint64_t)offset + total > reader->cd_size )
    {
        return LIBZIP_ERR_FORMAT;
    }
    *next = offset + total;
    if( name_length >= LIBZIP_NAME_MAX )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    uint16_t flags = Rd16( r + 8 );
    entry->method = Rd16( r + 10 );
    entry->dos_time = Rd16( r + 12 );
    entry->dos_date = Rd16( r + 14 );
    entry->crc32 = Rd32( r + 16 );
    entry->compressed_size = Rd32( r + 20 );
    entry->size = Rd32( r + 24 );
    *local_offset = Rd32( r + 42 );

    for( uint32_t i = 0; i < name_length; i++ )
    {
        char c = (char)r[CENTRAL_SIZE + i];
        entry->name[i] = c == '\\' ? '/' : c;
    }
    entry->name[name_length] = '\0';
    entry->is_dir = name_length > 0 && entry->name[name_length - 1] == '/';

    if( ( flags & ( FLAG_ENCRYPTED | FLAG_STRONG ) ) != 0
     || ( entry->method != LIBZIP_METHOD_STORED && entry->method != LIBZIP_METHOD_DEFLATE )
     || entry->size == 0xFFFFFFFFu || entry->compressed_size == 0xFFFFFFFFu || *local_offset == 0xFFFFFFFFu )
    {
        return LIBZIP_ERR_UNSUPPORTED;
    }
    return LIBZIP_OK;
}

/* Describes the entry `index`, moving the cursor there. */
static int GetEntry( libzip_reader_t reader, int index, libzip_entry_t* entry, uint32_t* local_offset )
{
    if( reader == NULL || entry == NULL || index < 0 || index >= reader->count )
    {
        return LIBZIP_ERR_PARAM;
    }
    if( index < reader->cursor_index )
    {
        reader->cursor_index = 0;
        reader->cursor_offset = 0;
    }
    uint32_t lo = 0;
    uint32_t next = reader->cursor_offset;
    while( reader->cursor_index < index )
    {
        int result = ParseRecord( reader, reader->cursor_offset, entry, &lo, &next );
        if( result == LIBZIP_ERR_UNSUPPORTED || result == LIBZIP_ERR_TOO_BIG )
        {
            result = LIBZIP_OK;                             /* only a record we are passing, its fields are fine */
        }
        if( result != LIBZIP_OK )
        {
            return result;
        }
        reader->cursor_offset = next;
        reader->cursor_index++;
    }
    uint32_t offset = reader->cursor_offset;
    int result = ParseRecord( reader, offset, entry, &lo, &next );
    if( local_offset != NULL )
    {
        *local_offset = lo;
    }
    return result;
}

static const char* Strerror( int result )
{
    switch( result )
    {
        case LIBZIP_OK:                 return "success";
        case LIBZIP_ERR_PARAM:          return "invalid argument";
        case LIBZIP_ERR_IO:             return "file error";
        case LIBZIP_ERR_MEMORY:         return "not enough memory";
        case LIBZIP_ERR_FORMAT:         return "not a zip archive or a damaged one";
        case LIBZIP_ERR_UNSUPPORTED:    return "unsupported feature (encryption, zip64 or compression method)";
        case LIBZIP_ERR_CRC:            return "data does not match its checksum";
        case LIBZIP_ERR_UNSAFE_PATH:    return "name leaves the destination directory";
        case LIBZIP_ERR_NOT_FOUND:      return "no such entry";
        case LIBZIP_ERR_TOO_BIG:        return "too many entries or too big";
        default:                        return "unknown error";
    }
}

dmod_libzip_api_declaration( 1.0, const char*, _strerror, ( int result ) )
{
    return Strerror( result );
}

dmod_libzip_api_declaration( 1.0, uint32_t, _crc32, ( uint32_t crc, const void* data, size_t size ) )
{
    return Crc32( crc, data, size );
}

dmod_libzip_api_declaration( 1.0, bool, _is_safe_name, ( const char* name ) )
{
    return IsSafeName( name );
}

dmod_libzip_api_declaration( 1.0, libzip_reader_t, _open, ( const char* path, int* result ) )
{
    int status = LIBZIP_ERR_PARAM;
    libzip_reader_t reader = NULL;
    if( path != NULL )
    {
        status = LIBZIP_ERR_MEMORY;
        reader = Dmod_Malloc( sizeof( *reader ) );
    }
    if( reader != NULL )
    {
        memset( reader, 0, sizeof( *reader ) );
        status = LIBZIP_ERR_IO;
        reader->file = Dmod_FileOpen( path, "rb" );
    }
    uint8_t record[EOCD_SIZE];
    if( reader != NULL && reader->file != NULL )
    {
        status = FileSize32( reader->file, &reader->archive_size ) ? FindEocd( reader, record ) : LIBZIP_ERR_TOO_BIG;
    }
    if( status == LIBZIP_OK )
    {
        reader->count = Rd16( record + 10 );
        reader->cd_size = Rd32( record + 12 );
        reader->cd_offset = Rd32( record + 16 );
        if( Rd16( record + 4 ) != 0 || Rd16( record + 6 ) != 0 || reader->cd_offset == 0xFFFFFFFFu || reader->cd_size == 0xFFFFFFFFu )
        {
            status = LIBZIP_ERR_UNSUPPORTED;
        }
        else if( (uint64_t)reader->cd_offset + reader->cd_size > reader->archive_size
              || (uint64_t)reader->count * CENTRAL_SIZE > reader->cd_size )
        {
            status = LIBZIP_ERR_FORMAT;
        }
    }
    if( status == LIBZIP_OK && reader->cd_size > 0 )
    {
        reader->cd = Dmod_Malloc( reader->cd_size );
        status = reader->cd == NULL ? LIBZIP_ERR_MEMORY
               : ReadAt( reader->file, reader->cd_offset, reader->cd, reader->cd_size ) ? LIBZIP_OK : LIBZIP_ERR_IO;
    }
    if( result != NULL )
    {
        *result = status;
    }
    if( status != LIBZIP_OK && reader != NULL )
    {
        CloseReader( reader );
        reader = NULL;
    }
    return reader;
}

static void CloseReader( libzip_reader_t reader )
{
    if( reader != NULL )
    {
        if( reader->file != NULL )
        {
            Dmod_FileClose( reader->file );
        }
        Dmod_Free( reader->cd );
        Dmod_Free( reader );
    }
}

dmod_libzip_api_declaration( 1.0, void, _close, ( libzip_reader_t reader ) )
{
    CloseReader( reader );
}

dmod_libzip_api_declaration( 1.0, int, _count, ( libzip_reader_t reader ) )
{
    return reader != NULL ? reader->count : 0;
}

dmod_libzip_api_declaration( 1.0, int, _entry, ( libzip_reader_t reader, int index, libzip_entry_t* entry ) )
{
    return GetEntry( reader, index, entry, NULL );
}

dmod_libzip_api_declaration( 1.0, int, _find, ( libzip_reader_t reader, const char* name ) )
{
    if( reader == NULL || name == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    libzip_entry_t* entry = Dmod_Malloc( sizeof( *entry ) );
    if( entry == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    int found = LIBZIP_ERR_NOT_FOUND;
    for( int i = 0; i < reader->count && found == LIBZIP_ERR_NOT_FOUND; i++ )
    {
        int result = GetEntry( reader, i, entry, NULL );
        if( result != LIBZIP_OK && result != LIBZIP_ERR_UNSUPPORTED )
        {
            found = result;
        }
        else if( strcmp( entry->name, name ) == 0 )
        {
            found = i;
        }
    }
    Dmod_Free( entry );
    return found;
}

/* Where the data of the entry starts in the file. */
static int LocateData( libzip_reader_t reader, const libzip_entry_t* entry, uint32_t local_offset, uint32_t* data_offset )
{
    uint8_t header[LOCAL_SIZE];
    if( (uint64_t)local_offset + LOCAL_SIZE > reader->archive_size )
    {
        return LIBZIP_ERR_FORMAT;
    }
    if( !ReadAt( reader->file, local_offset, header, sizeof( header ) ) )
    {
        return LIBZIP_ERR_IO;
    }
    if( Rd32( header ) != SIG_LOCAL )
    {
        return LIBZIP_ERR_FORMAT;
    }
    uint64_t start = (uint64_t)local_offset + LOCAL_SIZE + Rd16( header + 26 ) + Rd16( header + 28 );
    if( start + entry->compressed_size > reader->archive_size )
    {
        return LIBZIP_ERR_FORMAT;
    }
    *data_offset = (uint32_t)start;
    return LIBZIP_OK;
}

/* The whole entry in memory: `out` has entry->size bytes. The CRC and the size are checked. */
static int LoadEntry( libzip_reader_t reader, const libzip_entry_t* entry, uint32_t data_offset, uint8_t* out )
{
    int result = LIBZIP_OK;
    if( entry->method == LIBZIP_METHOD_STORED )
    {
        if( entry->compressed_size != entry->size )
        {
            return LIBZIP_ERR_FORMAT;
        }
        if( !ReadAt( reader->file, data_offset, out, entry->size ) )
        {
            return LIBZIP_ERR_IO;
        }
    }
    else
    {
        uint8_t* packed = Dmod_Malloc( entry->compressed_size > 0 ? entry->compressed_size : 1 );
        void* workspace = Dmod_Malloc( dmcomp_inflate_workspace_size() );
        if( packed == NULL || workspace == NULL )
        {
            result = LIBZIP_ERR_MEMORY;
        }
        else if( !ReadAt( reader->file, data_offset, packed, entry->compressed_size ) )
        {
            result = LIBZIP_ERR_IO;
        }
        else
        {
            size_t produced = 0;
            int status = dmcomp_inflate_ws( packed, entry->compressed_size, out, entry->size, &produced, workspace );
            result = status != DMCOMP_OK ? LIBZIP_ERR_FORMAT
                   : produced != entry->size ? LIBZIP_ERR_CRC : LIBZIP_OK;
        }
        Dmod_Free( packed );
        Dmod_Free( workspace );
    }
    if( result == LIBZIP_OK && Crc32( 0, out, entry->size ) != entry->crc32 )
    {
        result = LIBZIP_ERR_CRC;
    }
    return result;
}

typedef int (*sink_t)( void* context, const uint8_t* data, size_t size );

/* The data of an entry, checked, handed to `sink` in pieces (NULL: only checked). */
static int StreamEntry( libzip_reader_t reader, const libzip_entry_t* entry, uint32_t local_offset, sink_t sink, void* context )
{
    uint32_t data_offset = 0;
    int result = LocateData( reader, entry, local_offset, &data_offset );
    if( result != LIBZIP_OK || entry->size == 0 )
    {
        return result == LIBZIP_OK && entry->crc32 != 0 ? LIBZIP_ERR_CRC : result;
    }
    if( entry->method == LIBZIP_METHOD_STORED )
    {
        if( entry->compressed_size != entry->size )
        {
            return LIBZIP_ERR_FORMAT;
        }
        if( Dmod_FileSeek( reader->file, (Dmod_FileOffset_t)data_offset, DMOD_SEEK_SET ) != 0 )
        {
            return LIBZIP_ERR_IO;
        }
        uint32_t crc = 0;
        for( uint32_t done = 0; done < entry->size; )
        {
            size_t part = entry->size - done < CHUNK_SIZE ? entry->size - done : CHUNK_SIZE;
            if( Dmod_FileRead( reader->chunk, 1, part, reader->file ) != part )
            {
                return LIBZIP_ERR_IO;
            }
            crc = Crc32( crc, reader->chunk, part );
            if( sink != NULL && sink( context, reader->chunk, part ) != 0 )
            {
                return LIBZIP_ERR_IO;
            }
            done += (uint32_t)part;
        }
        return crc == entry->crc32 ? LIBZIP_OK : LIBZIP_ERR_CRC;
    }
    uint8_t* data = Dmod_Malloc( entry->size );
    if( data == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    result = LoadEntry( reader, entry, data_offset, data );
    if( result == LIBZIP_OK && sink != NULL && sink( context, data, entry->size ) != 0 )
    {
        result = LIBZIP_ERR_IO;
    }
    Dmod_Free( data );
    return result;
}

static int FileSink( void* context, const uint8_t* data, size_t size )
{
    return Dmod_FileWrite( data, 1, size, context ) == size ? 0 : -1;
}

dmod_libzip_api_declaration( 1.0, int, _read, ( libzip_reader_t reader, int index, void* buffer, size_t capacity ) )
{
    libzip_entry_t* entry = Dmod_Malloc( sizeof( *entry ) );
    if( entry == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    uint32_t local_offset = 0;
    uint32_t data_offset = 0;
    int result = GetEntry( reader, index, entry, &local_offset );
    if( result == LIBZIP_OK && ( buffer == NULL || capacity < entry->size || entry->size > 0x7FFFFFFFu ) )
    {
        result = entry->size > 0x7FFFFFFFu ? LIBZIP_ERR_TOO_BIG : LIBZIP_ERR_PARAM;
    }
    if( result == LIBZIP_OK )
    {
        result = LocateData( reader, entry, local_offset, &data_offset );
    }
    if( result == LIBZIP_OK && entry->size > 0 )
    {
        result = LoadEntry( reader, entry, data_offset, buffer );
    }
    if( result == LIBZIP_OK )
    {
        result = (int)entry->size;
    }
    Dmod_Free( entry );
    return result;
}

static int TestEntry( libzip_reader_t reader, int index, libzip_progress_t progress, void* user )
{
    libzip_entry_t* entry = Dmod_Malloc( sizeof( *entry ) );
    if( entry == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    uint32_t local_offset = 0;
    int result = GetEntry( reader, index, entry, &local_offset );
    if( result == LIBZIP_OK )
    {
        if( progress != NULL )
        {
            progress( entry, user );
        }
        result = entry->is_dir ? LIBZIP_OK : StreamEntry( reader, entry, local_offset, NULL, NULL );
    }
    Dmod_Free( entry );
    return result;
}

dmod_libzip_api_declaration( 1.0, int, _test, ( libzip_reader_t reader, int index ) )
{
    return TestEntry( reader, index, NULL, NULL );
}

dmod_libzip_api_declaration( 1.0, int, _test_all, ( libzip_reader_t reader, libzip_progress_t progress, void* user ) )
{
    if( reader == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    int result = LIBZIP_OK;
    for( int i = 0; i < reader->count && result == LIBZIP_OK; i++ )
    {
        result = TestEntry( reader, i, progress, user );
    }
    return result;
}

/* reader->path = directory/name (for a directory without the closing '/') */
static int BuildPath( libzip_reader_t reader, const char* directory, const char* name )
{
    size_t dir_length = strlen( directory );
    size_t name_length = strlen( name );
    while( name_length > 0 && name[name_length - 1] == '/' )
    {
        name_length--;
    }
    bool current = dir_length == 0 || ( dir_length == 1 && directory[0] == '.' );
    size_t total = ( current ? 0 : dir_length + 1 ) + name_length;
    if( total >= LIBZIP_PATH_MAX )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    size_t at = 0;
    if( !current )
    {
        memcpy( reader->path, directory, dir_length );
        at = dir_length;
        reader->path[at++] = '/';
    }
    memcpy( &reader->path[at], name, name_length );
    reader->path[at + name_length] = '\0';
    return LIBZIP_OK;
}

static int ExtractEntry( libzip_reader_t reader, int index, const char* directory, libzip_progress_t progress, void* user )
{
    libzip_entry_t* entry = Dmod_Malloc( sizeof( *entry ) );
    if( entry == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    uint32_t local_offset = 0;
    int result = GetEntry( reader, index, entry, &local_offset );
    if( result == LIBZIP_OK && !IsSafeName( entry->name ) )
    {
        result = LIBZIP_ERR_UNSAFE_PATH;
    }
    if( result == LIBZIP_OK )
    {
        result = BuildPath( reader, directory, entry->name );
    }
    if( result == LIBZIP_OK && progress != NULL )
    {
        progress( entry, user );
    }
    if( result == LIBZIP_OK )
    {
        result = MakeDirs( reader->path, entry->is_dir );
    }
    if( result == LIBZIP_OK && !entry->is_dir )
    {
        void* file = Dmod_FileOpen( reader->path, "wb" );
        if( file == NULL )
        {
            result = LIBZIP_ERR_IO;
        }
        else
        {
            result = StreamEntry( reader, entry, local_offset, FileSink, file );
            Dmod_FileClose( file );
            if( result != LIBZIP_OK )
            {
                Dmod_FileRemove( reader->path );
            }
        }
    }
    Dmod_Free( entry );
    return result;
}

dmod_libzip_api_declaration( 1.0, int, _extract, ( libzip_reader_t reader, int index, const char* directory ) )
{
    if( reader == NULL || directory == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    return ExtractEntry( reader, index, directory, NULL, NULL );
}

dmod_libzip_api_declaration( 1.0, int, _extract_all, ( libzip_reader_t reader, const char* directory, libzip_progress_t progress, void* user ) )
{
    if( reader == NULL || directory == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    libzip_entry_t* entry = Dmod_Malloc( sizeof( *entry ) );
    if( entry == NULL )
    {
        return LIBZIP_ERR_MEMORY;
    }
    int result = LIBZIP_OK;
    for( int i = 0; i < reader->count && result == LIBZIP_OK; i++ )     /* nothing is written before every name is checked */
    {
        result = GetEntry( reader, i, entry, NULL );
        if( result == LIBZIP_OK && !IsSafeName( entry->name ) )
        {
            result = LIBZIP_ERR_UNSAFE_PATH;
        }
    }
    Dmod_Free( entry );
    if( result == LIBZIP_OK )
    {
        result = BuildPath( reader, directory, "" );
    }
    if( result == LIBZIP_OK )
    {
        result = MakeDirs( reader->path, true );
    }
    for( int i = 0; i < reader->count && result == LIBZIP_OK; i++ )
    {
        result = ExtractEntry( reader, i, directory, progress, user );
    }
    return result;
}

/* ------------------------------------------------------------------------------------------------ */
/*                                           Writing                                                */
/* ------------------------------------------------------------------------------------------------ */

static bool WriteBytes( libzip_writer_t writer, const void* data, size_t size )
{
    if( size > 0 && Dmod_FileWrite( data, 1, size, writer->file ) != size )
    {
        return false;
    }
    writer->offset += (uint32_t)size;
    return true;
}

/* Adds a record to the central directory and writes the local header of an entry; `name` has its final form. */
static int BeginEntry( libzip_writer_t writer, const char* name, uint16_t method, uint32_t crc, uint32_t packed, uint32_t size, bool is_dir )
{
    size_t name_length = strlen( name );
    if( writer->count >= MAX_ENTRIES )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    if( (uint64_t)writer->offset + LOCAL_SIZE + name_length + packed + writer->cd_size + 2 * ( CENTRAL_SIZE + name_length ) + EOCD_SIZE > SIZE_LIMIT )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    uint32_t need = writer->cd_size + CENTRAL_SIZE + (uint32_t)name_length;
    if( need > writer->cd_capacity )
    {
        uint32_t capacity = writer->cd_capacity == 0 ? 1024 : writer->cd_capacity;
        while( capacity < need )
        {
            capacity *= 2;
        }
        uint8_t* grown = Dmod_Realloc( writer->cd, capacity );
        if( grown == NULL )
        {
            return LIBZIP_ERR_MEMORY;
        }
        writer->cd = grown;
        writer->cd_capacity = capacity;
    }
    uint32_t version = method == LIBZIP_METHOD_DEFLATE ? VERSION_DEFLATE : VERSION_STORED;

    uint8_t* c = &writer->cd[writer->cd_size];
    memset( c, 0, CENTRAL_SIZE );
    Wr32( c, SIG_CENTRAL );
    Wr16( c + 4, MADE_BY_UNIX );
    Wr16( c + 6, version );
    Wr16( c + 10, method );
    Wr16( c + 14, DOS_DATE_DEFAULT );
    Wr32( c + 16, crc );
    Wr32( c + 20, packed );
    Wr32( c + 24, size );
    Wr16( c + 28, (uint32_t)name_length );
    Wr32( c + 38, is_dir ? UNIX_DIR_ATTR : UNIX_FILE_ATTR );
    Wr32( c + 42, writer->offset );
    memcpy( c + CENTRAL_SIZE, name, name_length );

    uint8_t header[LOCAL_SIZE];
    memset( header, 0, sizeof( header ) );
    Wr32( header, SIG_LOCAL );
    Wr16( header + 4, version );
    Wr16( header + 8, method );
    Wr16( header + 12, DOS_DATE_DEFAULT );
    Wr32( header + 14, crc );
    Wr32( header + 18, packed );
    Wr32( header + 22, size );
    Wr16( header + 26, (uint32_t)name_length );
    if( !WriteBytes( writer, header, sizeof( header ) ) || !WriteBytes( writer, name, name_length ) )
    {
        return LIBZIP_ERR_IO;
    }
    writer->cd_size = need;
    writer->count++;
    return LIBZIP_OK;
}

/* Makes the name of an entry into writer->name: checked, with '/' at the end of a directory. */
static int PrepareName( libzip_writer_t writer, const char* name, bool is_dir )
{
    if( name == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    size_t length = strlen( name );
    if( is_dir )
    {
        while( length > 0 && name[length - 1] == '/' )
        {
            length--;
        }
    }
    if( length + 2 > LIBZIP_NAME_MAX )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    memcpy( writer->name, name, length );
    writer->name[length] = '\0';
    if( !IsSafeName( writer->name ) )
    {
        return LIBZIP_ERR_UNSAFE_PATH;
    }
    if( is_dir )
    {
        writer->name[length] = '/';
        writer->name[length + 1] = '\0';
    }
    return LIBZIP_OK;
}

static int Fail( libzip_writer_t writer, int result )
{
    if( result != LIBZIP_OK && result != LIBZIP_ERR_UNSAFE_PATH && result != LIBZIP_ERR_PARAM && writer->error == LIBZIP_OK )
    {
        writer->error = result;     /* what is written is no longer an archive; the checks of arguments leave it intact */
    }
    return result;
}

/* An entry from memory: compressed when it helps. writer->name is its name. */
static int PutMemory( libzip_writer_t writer, const uint8_t* data, size_t size, int level )
{
    if( size > SIZE_LIMIT )
    {
        return LIBZIP_ERR_TOO_BIG;
    }
    uint32_t crc = Crc32( 0, data, size );
    if( level != LIBZIP_LEVEL_STORE && size > 0 )
    {
        size_t capacity = dmcomp_deflate_bound( size );
        uint8_t* packed = Dmod_Malloc( capacity );
        void* workspace = Dmod_Malloc( dmcomp_deflate_workspace_size() );   /* ~330 kB, from the heap of this module */
        size_t produced = 0;
        int status = packed != NULL && workspace != NULL
                   ? dmcomp_deflate_ws( data, size, packed, capacity, &produced, level > 9 ? 9 : level, workspace )
                   : DMCOMP_ERR_MEMORY;
        Dmod_Free( workspace );
        if( status == DMCOMP_OK && produced < size )
        {
            int result = BeginEntry( writer, writer->name, LIBZIP_METHOD_DEFLATE, crc, (uint32_t)produced, (uint32_t)size, false );
            if( result == LIBZIP_OK && !WriteBytes( writer, packed, produced ) )
            {
                result = LIBZIP_ERR_IO;
            }
            Dmod_Free( packed );
            return result;
        }
        Dmod_Free( packed );
    }
    int result = BeginEntry( writer, writer->name, LIBZIP_METHOD_STORED, crc, (uint32_t)size, (uint32_t)size, false );
    if( result == LIBZIP_OK && !WriteBytes( writer, data, size ) )
    {
        result = LIBZIP_ERR_IO;
    }
    return result;
}

/* A file too big for memory (or with no level): stored, read twice (the CRC goes before the data). */
static int PutStreamed( libzip_writer_t writer, void* source, uint32_t size )
{
    uint32_t crc = 0;
    for( uint32_t done = 0; done < size; )
    {
        size_t part = size - done < CHUNK_SIZE ? size - done : CHUNK_SIZE;
        if( Dmod_FileRead( writer->chunk, 1, part, source ) != part )
        {
            return LIBZIP_ERR_IO;
        }
        crc = Crc32( crc, writer->chunk, part );
        done += (uint32_t)part;
    }
    int result = BeginEntry( writer, writer->name, LIBZIP_METHOD_STORED, crc, size, size, false );
    if( result != LIBZIP_OK )
    {
        return result;
    }
    if( Dmod_FileSeek( source, 0, DMOD_SEEK_SET ) != 0 )
    {
        return LIBZIP_ERR_IO;
    }
    uint32_t again = 0;
    for( uint32_t done = 0; done < size; )
    {
        size_t part = size - done < CHUNK_SIZE ? size - done : CHUNK_SIZE;
        if( Dmod_FileRead( writer->chunk, 1, part, source ) != part )
        {
            return LIBZIP_ERR_IO;
        }
        again = Crc32( again, writer->chunk, part );
        if( !WriteBytes( writer, writer->chunk, part ) )
        {
            return LIBZIP_ERR_IO;
        }
        done += (uint32_t)part;
    }
    return again == crc ? LIBZIP_OK : LIBZIP_ERR_IO;        /* the file changed while it was added */
}

static int AddFile( libzip_writer_t writer, const char* path, int level )
{
    void* source = Dmod_FileOpen( path, "rb" );
    if( source == NULL )
    {
        return LIBZIP_ERR_IO;
    }
    uint32_t size = 0;
    int result = FileSize32( source, &size ) ? LIBZIP_OK : LIBZIP_ERR_TOO_BIG;
    if( result == LIBZIP_OK )
    {
        uint8_t* data = level != LIBZIP_LEVEL_STORE && size > 0 ? Dmod_Malloc( size ) : NULL;
        if( data != NULL )
        {
            result = Dmod_FileRead( data, 1, size, source ) == size ? PutMemory( writer, data, size, level ) : LIBZIP_ERR_IO;
            Dmod_Free( data );
        }
        else
        {
            result = PutStreamed( writer, source, size );
        }
    }
    Dmod_FileClose( source );
    return result;
}

dmod_libzip_api_declaration( 1.0, libzip_writer_t, _create, ( const char* path, int* result ) )
{
    int status = LIBZIP_ERR_PARAM;
    libzip_writer_t writer = NULL;
    if( path != NULL && strlen( path ) < LIBZIP_PATH_MAX )
    {
        status = LIBZIP_ERR_MEMORY;
        writer = Dmod_Malloc( sizeof( *writer ) );
    }
    if( writer != NULL )
    {
        memset( writer, 0, sizeof( *writer ) );
        strcpy( writer->path, path );
        writer->file = Dmod_FileOpen( path, "wb" );
        status = writer->file != NULL ? LIBZIP_OK : LIBZIP_ERR_IO;
    }
    if( result != NULL )
    {
        *result = status;
    }
    if( status != LIBZIP_OK && writer != NULL )
    {
        Dmod_Free( writer );
        writer = NULL;
    }
    return writer;
}

dmod_libzip_api_declaration( 1.0, int, _add_data, ( libzip_writer_t writer, const void* data, size_t size, const char* name, int level ) )
{
    if( writer == NULL || ( data == NULL && size > 0 ) )
    {
        return LIBZIP_ERR_PARAM;
    }
    if( writer->error != LIBZIP_OK )
    {
        return writer->error;
    }
    int result = PrepareName( writer, name, false );
    if( result == LIBZIP_OK )
    {
        result = PutMemory( writer, data, size, level );
    }
    return Fail( writer, result );
}

dmod_libzip_api_declaration( 1.0, int, _add_file, ( libzip_writer_t writer, const char* path, const char* name, int level ) )
{
    if( writer == NULL || path == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    if( writer->error != LIBZIP_OK )
    {
        return writer->error;
    }
    int result = PrepareName( writer, name, false );
    if( result == LIBZIP_OK )
    {
        result = AddFile( writer, path, level );
    }
    return Fail( writer, result );
}

dmod_libzip_api_declaration( 1.0, int, _add_dir, ( libzip_writer_t writer, const char* name ) )
{
    if( writer == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    if( writer->error != LIBZIP_OK )
    {
        return writer->error;
    }
    int result = PrepareName( writer, name, true );
    if( result == LIBZIP_OK )
    {
        result = BeginEntry( writer, writer->name, LIBZIP_METHOD_STORED, 0, 0, 0, true );
    }
    return Fail( writer, result );
}

static void Announce( libzip_writer_t writer, libzip_progress_t progress, void* user, bool is_dir )
{
    if( progress != NULL )
    {
        Dmod_FileStat_t info;
        memset( &writer->view, 0, sizeof( writer->view ) );
        strcpy( writer->view.name, writer->name );
        writer->view.is_dir = is_dir;
        writer->view.dos_date = DOS_DATE_DEFAULT;
        if( !is_dir && Dmod_FileStat( writer->source, &info ) == 0 && info.Size <= SIZE_LIMIT )
        {
            writer->view.size = (uint32_t)info.Size;
        }
        progress( &writer->view, user );
    }
}

/* writer->source is a file or a directory, writer->name its name (empty for the top directory). */
static int AddTree( libzip_writer_t writer, int level, uint32_t flags, libzip_progress_t progress, void* user, int depth )
{
    size_t source_length = strlen( writer->source );
    size_t name_length = strlen( writer->name );
    if( strcmp( writer->source, writer->path ) == 0 )
    {
        return LIBZIP_OK;                                   /* the archive itself */
    }
    if( name_length > 0 && !IsSafeName( writer->name ) )
    {
        return LIBZIP_ERR_UNSAFE_PATH;
    }
    void* dir = depth < MAX_DEPTH ? Dmod_OpenDir( writer->source ) : NULL;
    if( dir == NULL )
    {
        if( IsDir( writer->source ) )
        {
            return LIBZIP_ERR_TOO_BIG;                      /* nested too deep */
        }
        Announce( writer, progress, user, false );
        return AddFile( writer, writer->source, level );
    }
    int result = LIBZIP_OK;
    if( name_length > 0 )
    {
        writer->name[name_length] = '/';
        writer->name[name_length + 1] = '\0';
        Announce( writer, progress, user, true );
        result = BeginEntry( writer, writer->name, LIBZIP_METHOD_STORED, 0, 0, 0, true );
        writer->name[name_length] = '\0';
    }
    const char* child = NULL;
    while( result == LIBZIP_OK && ( flags & LIBZIP_ADD_NO_RECURSE ) == 0 && ( child = Dmod_ReadDir( dir ) ) != NULL )
    {
        size_t length = strlen( child );
        if( strcmp( child, "." ) == 0 || strcmp( child, ".." ) == 0 )
        {
            continue;
        }
        size_t separator = name_length > 0 ? 1 : 0;
        if( source_length + 1 + length >= LIBZIP_PATH_MAX || name_length + separator + length + 2 > LIBZIP_NAME_MAX )
        {
            result = LIBZIP_ERR_TOO_BIG;
            break;
        }
        writer->source[source_length] = '/';
        strcpy( &writer->source[source_length + 1], child );
        if( separator != 0 )
        {
            writer->name[name_length] = '/';
        }
        strcpy( &writer->name[name_length + separator], child );

        result = AddTree( writer, level, flags, progress, user, depth + 1 );

        writer->source[source_length] = '\0';
        writer->name[name_length] = '\0';
    }
    Dmod_CloseDir( dir );
    return result;
}

/* The name of a path in the archive: without leading '/' and "./", and without the closing '/'. */
static const char* NameOfPath( const char* path )
{
    for( int i = 0; i < LIBZIP_PATH_MAX && ( path[0] == '/' || ( path[0] == '.' && path[1] == '/' ) ); i++ )
    {
        path += path[0] == '/' ? 1 : 2;
    }
    return strcmp( path, "." ) == 0 ? "" : path;
}

dmod_libzip_api_declaration( 1.0, int, _add_path, ( libzip_writer_t writer, const char* path, const char* name, int level,
                                                    uint32_t flags, libzip_progress_t progress, void* user ) )
{
    if( writer == NULL || path == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    if( writer->error != LIBZIP_OK )
    {
        return writer->error;
    }
    size_t path_length = strlen( path );
    while( path_length > 1 && path[path_length - 1] == '/' )
    {
        path_length--;
    }
    int result = path_length < LIBZIP_PATH_MAX ? LIBZIP_OK : LIBZIP_ERR_TOO_BIG;
    if( result == LIBZIP_OK )
    {
        memcpy( writer->source, path, path_length );
        writer->source[path_length] = '\0';
        const char* entry_name = name != NULL ? name : NameOfPath( writer->source );
        result = entry_name[0] == '\0' ? LIBZIP_OK : PrepareName( writer, entry_name, false );     /* "" is the root */
        if( entry_name[0] == '\0' )
        {
            writer->name[0] = '\0';
        }
        while( result == LIBZIP_OK && writer->name[0] != '\0' && writer->name[strlen( writer->name ) - 1] == '/' )
        {
            writer->name[strlen( writer->name ) - 1] = '\0';
        }
    }
    if( result == LIBZIP_OK )
    {
        result = AddTree( writer, level, flags, progress, user, 0 );
    }
    return Fail( writer, result );
}

static void AbortWriter( libzip_writer_t writer )
{
    if( writer != NULL )
    {
        if( writer->file != NULL )
        {
            Dmod_FileClose( writer->file );
        }
        Dmod_FileRemove( writer->path );
        Dmod_Free( writer->cd );
        Dmod_Free( writer );
    }
}

dmod_libzip_api_declaration( 1.0, void, _abort, ( libzip_writer_t writer ) )
{
    AbortWriter( writer );
}

dmod_libzip_api_declaration( 1.0, int, _finish, ( libzip_writer_t writer ) )
{
    if( writer == NULL )
    {
        return LIBZIP_ERR_PARAM;
    }
    int result = writer->error;
    uint32_t cd_offset = writer->offset;
    if( result == LIBZIP_OK && !WriteBytes( writer, writer->cd, writer->cd_size ) )
    {
        result = LIBZIP_ERR_IO;
    }
    if( result == LIBZIP_OK )
    {
        uint8_t eocd[EOCD_SIZE];
        memset( eocd, 0, sizeof( eocd ) );
        Wr32( eocd, SIG_EOCD );
        Wr16( eocd + 8, writer->count );
        Wr16( eocd + 10, writer->count );
        Wr32( eocd + 12, writer->cd_size );
        Wr32( eocd + 16, cd_offset );
        result = WriteBytes( writer, eocd, sizeof( eocd ) ) ? LIBZIP_OK : LIBZIP_ERR_IO;
    }
    if( result != LIBZIP_OK )
    {
        AbortWriter( writer );
        return result;
    }
    Dmod_FileClose( writer->file );
    Dmod_Free( writer->cd );
    Dmod_Free( writer );
    return LIBZIP_OK;
}

int dmod_init( const Dmod_Config_t *Config )
{
    (void)Config;
    DMOD_LOG_INFO( "libzip: ready\n" );
    return 0;
}

int dmod_deinit( void )
{
    return 0;
}
