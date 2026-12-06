/*
 * unzip: the command. All of the logic is in libzip; this only reads the command line.
 *
 *   unzip [-l] [-t] [-q] [-d directory] archive [name...]
 */
#include "dmod.h"
#include "libzip.h"
#include <string.h>

static void PrintUsage( void )
{
    Dmod_Printf( "Usage: unzip [-l] [-t] [-q] [-d directory] archive [name...]\n" );
    Dmod_Printf( "  -l   list the entries\n" );
    Dmod_Printf( "  -t   test the data of the entries\n" );
    Dmod_Printf( "  -d   extract under this directory (default: the current one)\n" );
    Dmod_Printf( "  -q   quiet\n" );
    Dmod_Printf( "Existing files are overwritten.\n" );
}

static void Extracting( const libzip_entry_t* entry, void* user )
{
    Dmod_Printf( "%s: %s\n", (const char*)user, entry->name );
}

static int List( libzip_reader_t reader )
{
    Dmod_Printf( "  Length  Date        Time   Name\n" );
    Dmod_Printf( "--------  ----------  -----  ----\n" );
    uint32_t total = 0;
    int count = libzip_count( reader );
    for( int i = 0; i < count; i++ )
    {
        libzip_entry_t entry;
        int result = libzip_entry( reader, i, &entry );
        if( result != LIBZIP_OK && result != LIBZIP_ERR_UNSUPPORTED )
        {
            return result;
        }
        Dmod_Printf( "%8u  %04u-%02u-%02u  %02u:%02u  %s\n", (unsigned)entry.size,
                     1980 + ( entry.dos_date >> 9 ), ( entry.dos_date >> 5 ) & 15, entry.dos_date & 31,
                     entry.dos_time >> 11, ( entry.dos_time >> 5 ) & 63, entry.name );
        total += entry.size;
    }
    Dmod_Printf( "--------                     ----\n%8u                     %d files\n", (unsigned)total, count );
    return LIBZIP_OK;
}

int main( int argc, char* argv[] )
{
    bool list = false;
    bool test = false;
    bool quiet = false;
    const char* directory = ".";
    int first = 1;

    for( ; first < argc && argv[first][0] == '-'; first++ )
    {
        const char* o = &argv[first][1];
        if( strcmp( o, "d" ) == 0 && first + 1 < argc )
        {
            directory = argv[++first];
            continue;
        }
        for( ; *o != '\0'; o++ )
        {
            if( *o == 'l' )
            {
                list = true;
            }
            else if( *o == 't' )
            {
                test = true;
            }
            else if( *o == 'q' )
            {
                quiet = true;
            }
            else if( *o != 'o' )                            /* -o (overwrite) is what it does anyway */
            {
                PrintUsage();
                return 1;
            }
        }
    }
    if( first >= argc )
    {
        PrintUsage();
        return 1;
    }

    const char* archive = argv[first];
    int result = LIBZIP_OK;
    bool failed = false;
    libzip_reader_t reader = libzip_open( archive, &result );
    if( reader != NULL )
    {
        if( list )
        {
            result = List( reader );
        }
        else if( test )
        {
            result = libzip_test_all( reader, quiet ? NULL : Extracting, "testing" );
        }
        else if( first + 1 < argc )
        {
            for( int i = first + 1; i < argc && result == LIBZIP_OK; i++ )
            {
                int index = libzip_find( reader, argv[i] );
                result = index < 0 ? index : libzip_extract( reader, index, directory );
                if( result != LIBZIP_OK )
                {
                    Dmod_Printf( "unzip: %s: %s\n", argv[i], libzip_strerror( result ) );
                    result = LIBZIP_OK;                     /* the others are still extracted */
                    failed = true;
                }
            }
        }
        else
        {
            result = libzip_extract_all( reader, directory, quiet ? NULL : Extracting, "extracting" );
        }
        libzip_close( reader );
    }
    if( result != LIBZIP_OK )
    {
        Dmod_Printf( "unzip: %s: %s\n", archive, libzip_strerror( result ) );
        return 1;
    }
    return failed ? 1 : 0;
}
