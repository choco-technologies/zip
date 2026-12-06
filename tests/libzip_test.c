#define DMOD_ENABLE_REGISTRATION ON
#include "dmod_test.h"
#include "libzip.h"
#include <string.h>

/* Everything the tests write goes under this directory (relative to where the test runs). */
#define WORK    "libzip_test_work"

/* A zip made by Python's zipfile (deflate + stored + a directory): proof of the reading against a foreign writer. */
static const uint8_t g_reference[] =
{
0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x50, 0x4b,
0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x8f, 0x52, 0xb1, 0x58,
0x8d, 0xb5, 0xc0, 0x5b, 0x19, 0x00, 0x00, 0x00, 0x58, 0x01, 0x00, 0x00,
0x09, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x61, 0x2e, 0x74, 0x78,
0x74, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0xc0, 0x47, 0xea, 0x28,
0xa4, 0xe4, 0xe6, 0xa7, 0x28, 0x72, 0xe1, 0x55, 0x34, 0xaa, 0x14, 0x55,
0x29, 0x00, 0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00,
0x8f, 0x52, 0xb1, 0x58, 0x88, 0xe2, 0xce, 0xce, 0x10, 0x00, 0x00, 0x00,
0x10, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x62, 0x2e, 0x62, 0x69,
0x6e, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14,
0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x00, 0x00, 0x00,
0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00,
0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x50, 0x4b, 0x01, 0x02, 0x14,
0x03, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x8f, 0x52, 0xb1, 0x58, 0x8d,
0xb5, 0xc0, 0x5b, 0x19, 0x00, 0x00, 0x00, 0x58, 0x01, 0x00, 0x00, 0x09,
0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80,
0x01, 0x22, 0x00, 0x00, 0x00, 0x64, 0x69, 0x72, 0x2f, 0x61, 0x2e, 0x74,
0x78, 0x74, 0x50, 0x4b, 0x01, 0x02, 0x14, 0x03, 0x14, 0x00, 0x00, 0x00,
0x00, 0x00, 0x8f, 0x52, 0xb1, 0x58, 0x88, 0xe2, 0xce, 0xce, 0x10, 0x00,
0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00,
0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x62, 0x00, 0x00, 0x00,
0x62, 0x2e, 0x62, 0x69, 0x6e, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00,
0x00, 0x03, 0x00, 0x03, 0x00, 0x9c, 0x00, 0x00, 0x00, 0x95, 0x00, 0x00,
0x00, 0x00, 0x00
};
#define REFERENCE_TEXT      "hello hello hello hello hello hello, dmod!\n"
#define REFERENCE_REPEATS   8
#define REFERENCE_CRC       1539356045u

static bool WriteFile( const char* path, const void* data, size_t size )
{
    void* file = Dmod_FileOpen( path, "wb" );
    if( file == NULL )
    {
        return false;
    }
    bool ok = size == 0 || Dmod_FileWrite( data, 1, size, file ) == size;
    Dmod_FileClose( file );
    return ok;
}

/* Reads a file into `buffer` (up to `capacity`), returns its size or -1. */
static int ReadFile( const char* path, void* buffer, size_t capacity )
{
    void* file = Dmod_FileOpen( path, "rb" );
    if( file == NULL )
    {
        return -1;
    }
    size_t size = Dmod_FileRead( buffer, 1, capacity, file );
    Dmod_FileClose( file );
    return (int)size;
}

static bool Exists( const char* path )
{
    void* file = Dmod_FileOpen( path, "rb" );
    if( file == NULL )
    {
        return false;
    }
    Dmod_FileClose( file );
    return true;
}

/* A zip with one stored entry of any name, written by hand: the writer of the library refuses unsafe names. */
static void Put16( uint8_t* p, uint32_t v ) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void Put32( uint8_t* p, uint32_t v ) { Put16( p, v & 0xFFFF ); Put16( p + 2, v >> 16 ); }

static size_t HandMade( uint8_t* out, const char* name, const char* data )
{
    uint32_t n = (uint32_t)strlen( name );
    uint32_t d = (uint32_t)strlen( data );
    uint32_t crc = libzip_crc32( 0, data, d );
    uint8_t* p = out;
    memset( out, 0, 512 );
    Put32( p, 0x04034b50 ); Put16( p + 4, 10 ); Put32( p + 14, crc ); Put32( p + 18, d ); Put32( p + 22, d ); Put16( p + 26, n );
    memcpy( p + 30, name, n ); memcpy( p + 30 + n, data, d );
    uint32_t cd = 30 + n + d;
    p = out + cd;
    Put32( p, 0x02014b50 ); Put16( p + 4, 20 ); Put16( p + 6, 10 ); Put32( p + 16, crc ); Put32( p + 20, d ); Put32( p + 24, d );
    Put16( p + 28, n ); memcpy( p + 46, name, n );
    uint32_t cd_size = 46 + n;
    p = out + cd + cd_size;
    Put32( p, 0x06054b50 ); Put16( p + 8, 1 ); Put16( p + 10, 1 ); Put32( p + 12, cd_size ); Put32( p + 16, cd );
    return cd + cd_size + 22;
}

void dmod_test_setup( void )
{
    Dmod_MakeDir( WORK, 0755 );
}

void dmod_test_teardown( void )
{
}

DMOD_TEST_STEP( crc32_of_known_data )
{
    DMOD_TEST_EXPECT_EQ( libzip_crc32( 0, "123456789", 9 ), 0xCBF43926u );
    DMOD_TEST_EXPECT_EQ( libzip_crc32( 0, "", 0 ), 0u );
    uint32_t crc = libzip_crc32( 0, "12345", 5 );
    DMOD_TEST_EXPECT_EQ( libzip_crc32( crc, "6789", 4 ), 0xCBF43926u );     /* in pieces */
}

DMOD_TEST_STEP( names_are_checked )
{
    DMOD_TEST_EXPECT_TRUE( libzip_is_safe_name( "a.txt" ) );
    DMOD_TEST_EXPECT_TRUE( libzip_is_safe_name( "dir/sub/a.txt" ) );
    DMOD_TEST_EXPECT_TRUE( libzip_is_safe_name( "dir/" ) );
    DMOD_TEST_EXPECT_TRUE( libzip_is_safe_name( "..a/b..c/..." ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( NULL ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "" ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "/etc/passwd" ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "../evil" ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "a/../../evil" ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "a/.." ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "a\\..\\evil" ) );
    DMOD_TEST_EXPECT_FALSE( libzip_is_safe_name( "C:/evil" ) );
}

DMOD_TEST_STEP( reads_a_zip_of_another_writer )
{
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/ref.zip", g_reference, sizeof( g_reference ) ) );
    int result = 0;
    libzip_reader_t reader = libzip_open( WORK "/ref.zip", &result );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( result, LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_count( reader ), 3 );

    libzip_entry_t entry;
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 0, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_TRUE( entry.is_dir );
    DMOD_TEST_EXPECT_EQ( strcmp( entry.name, "dir/" ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 1, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( strcmp( entry.name, "dir/a.txt" ), 0 );
    DMOD_TEST_EXPECT_EQ( entry.method, LIBZIP_METHOD_DEFLATE );
    DMOD_TEST_EXPECT_EQ( entry.size, strlen( REFERENCE_TEXT ) * REFERENCE_REPEATS );
    DMOD_TEST_EXPECT_EQ( entry.crc32, REFERENCE_CRC );
    DMOD_TEST_EXPECT_TRUE( entry.compressed_size < entry.size );
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 0, &entry ), LIBZIP_OK );    /* going back */
    DMOD_TEST_EXPECT_EQ( strcmp( entry.name, "dir/" ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 3, &entry ), LIBZIP_ERR_PARAM );
    DMOD_TEST_EXPECT_EQ( libzip_find( reader, "b.bin" ), 2 );
    DMOD_TEST_EXPECT_EQ( libzip_find( reader, "nope" ), LIBZIP_ERR_NOT_FOUND );

    char text[512];
    int size = libzip_read( reader, 1, text, sizeof( text ) );
    DMOD_TEST_EXPECT_EQ( size, (int)( strlen( REFERENCE_TEXT ) * REFERENCE_REPEATS ) );
    DMOD_TEST_EXPECT_EQ( memcmp( text, REFERENCE_TEXT, strlen( REFERENCE_TEXT ) ), 0 );
    uint8_t small[8];
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 1, small, sizeof( small ) ), LIBZIP_ERR_PARAM );  /* too small a buffer */
    uint8_t binary[16];
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 2, binary, sizeof( binary ) ), 16 );
    DMOD_TEST_EXPECT_EQ( binary[15], 15 );

    DMOD_TEST_EXPECT_EQ( libzip_test_all( reader, NULL, NULL ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_extract_all( reader, WORK "/ref", NULL, NULL ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/ref/dir/a.txt", text, sizeof( text ) ), (int)( strlen( REFERENCE_TEXT ) * REFERENCE_REPEATS ) );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/ref/b.bin", binary, sizeof( binary ) ), 16 );
    libzip_close( reader );
}

DMOD_TEST_STEP( round_trip_of_data )
{
    static char big[20000];
    for( size_t i = 0; i < sizeof( big ); i++ )
    {
        big[i] = (char)( 'a' + ( i * i / 7 ) % 5 );             /* compresses well */
    }
    uint8_t noise[300];
    uint32_t state = 12345;
    for( size_t i = 0; i < sizeof( noise ); i++ )
    {
        state = state * 1664525u + 1013904223u;
        noise[i] = (uint8_t)( state >> 24 );                    /* does not */
    }

    int result = 0;
    libzip_writer_t writer = libzip_create( WORK "/data.zip", &result );
    DMOD_TEST_EXPECT_NOT_NULL( writer );
    DMOD_TEST_EXPECT_EQ( libzip_add_dir( writer, "docs" ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, big, sizeof( big ), "docs/big.txt", LIBZIP_LEVEL_DEFAULT ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, noise, sizeof( noise ), "noise.bin", 9 ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, big, 100, "stored.txt", LIBZIP_LEVEL_STORE ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, NULL, 0, "empty", LIBZIP_LEVEL_DEFAULT ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, "x", 1, "../escape", LIBZIP_LEVEL_DEFAULT ), LIBZIP_ERR_UNSAFE_PATH );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, "x", 1, "/abs", LIBZIP_LEVEL_DEFAULT ), LIBZIP_ERR_UNSAFE_PATH );
    DMOD_TEST_EXPECT_EQ( libzip_finish( writer ), LIBZIP_OK );

    libzip_reader_t reader = libzip_open( WORK "/data.zip", &result );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( libzip_count( reader ), 5 );

    libzip_entry_t entry;
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 1, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( entry.method, LIBZIP_METHOD_DEFLATE );
    DMOD_TEST_EXPECT_TRUE( entry.compressed_size < sizeof( big ) / 4 );
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 2, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( entry.method, LIBZIP_METHOD_STORED );          /* noise does not shrink */
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 3, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( entry.method, LIBZIP_METHOD_STORED );
    DMOD_TEST_EXPECT_EQ( libzip_entry( reader, 4, &entry ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( entry.size, 0u );

    static char back[sizeof( big )];
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 1, back, sizeof( back ) ), (int)sizeof( big ) );
    DMOD_TEST_EXPECT_EQ( memcmp( back, big, sizeof( big ) ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 2, back, sizeof( back ) ), (int)sizeof( noise ) );
    DMOD_TEST_EXPECT_EQ( memcmp( back, noise, sizeof( noise ) ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 4, back, sizeof( back ) ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_test_all( reader, NULL, NULL ), LIBZIP_OK );

    DMOD_TEST_EXPECT_EQ( libzip_extract_all( reader, WORK "/data", NULL, NULL ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/data/docs/big.txt", back, sizeof( back ) ), (int)sizeof( big ) );
    DMOD_TEST_EXPECT_EQ( memcmp( back, big, sizeof( big ) ), 0 );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/data/empty", back, sizeof( back ) ), 0 );
    DMOD_TEST_EXPECT_EQ( libzip_extract( reader, 3, WORK "/one" ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/one/stored.txt", back, sizeof( back ) ), 100 );
    libzip_close( reader );
}

static int g_announced = 0;

static void Count( const libzip_entry_t* entry, void* user )
{
    (void)entry;
    (*(int*)user)++;
    g_announced++;
}

DMOD_TEST_STEP( round_trip_of_a_tree )
{
    DMOD_TEST_EXPECT_EQ( Dmod_MakeDir( WORK "/tree", 0755 ) == 0 || Exists( WORK "/tree/top.txt" ), true );
    Dmod_MakeDir( WORK "/tree/sub", 0755 );
    Dmod_MakeDir( WORK "/tree/sub/deep", 0755 );
    Dmod_MakeDir( WORK "/tree/empty", 0755 );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/tree/top.txt", "top\n", 4 ) );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/tree/sub/mid.txt", "mid mid mid mid mid mid mid mid\n", 33 ) );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/tree/sub/deep/low.bin", "\x00\x01\x02\x03", 4 ) );

    int result = 0;
    libzip_writer_t writer = libzip_create( WORK "/tree.zip", &result );
    DMOD_TEST_EXPECT_NOT_NULL( writer );
    int seen = 0;
    DMOD_TEST_EXPECT_EQ( libzip_add_path( writer, WORK "/tree/", "pack", LIBZIP_LEVEL_DEFAULT, 0, Count, &seen ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_add_path( writer, WORK "/tree/top.txt", "copy.txt", LIBZIP_LEVEL_STORE, 0, NULL, NULL ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( libzip_finish( writer ), LIBZIP_OK );
    DMOD_TEST_EXPECT_EQ( seen, 7 );             /* pack/, top.txt, sub/, mid.txt, deep/, low.bin, empty/ */

    libzip_reader_t reader = libzip_open( WORK "/tree.zip", &result );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( libzip_count( reader ), 8 );
    DMOD_TEST_EXPECT_TRUE( libzip_find( reader, "pack/sub/deep/low.bin" ) >= 0 );
    DMOD_TEST_EXPECT_TRUE( libzip_find( reader, "pack/empty/" ) >= 0 );
    DMOD_TEST_EXPECT_EQ( libzip_extract_all( reader, WORK "/untree", NULL, NULL ), LIBZIP_OK );
    libzip_close( reader );

    char text[64];
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/untree/pack/top.txt", text, sizeof( text ) ), 4 );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/untree/pack/sub/mid.txt", text, sizeof( text ) ), 33 );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/untree/pack/sub/deep/low.bin", text, sizeof( text ) ), 4 );
    DMOD_TEST_EXPECT_EQ( ReadFile( WORK "/untree/copy.txt", text, sizeof( text ) ), 4 );
}

DMOD_TEST_STEP( zip_slip_is_refused )
{
    uint8_t zip[512];
    size_t size = HandMade( zip, "../libzip_evil.txt", "evil" );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/evil.zip", zip, size ) );
    libzip_reader_t reader = libzip_open( WORK "/evil.zip", NULL );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( libzip_count( reader ), 1 );
    DMOD_TEST_EXPECT_EQ( libzip_extract_all( reader, WORK "/jail", NULL, NULL ), LIBZIP_ERR_UNSAFE_PATH );
    DMOD_TEST_EXPECT_EQ( libzip_extract( reader, 0, WORK "/jail" ), LIBZIP_ERR_UNSAFE_PATH );
    DMOD_TEST_EXPECT_FALSE( Exists( WORK "/libzip_evil.txt" ) );
    DMOD_TEST_EXPECT_FALSE( Exists( "libzip_evil.txt" ) );
    libzip_close( reader );

    size = HandMade( zip, "fine.txt", "fine" );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/fine.zip", zip, size ) );
    reader = libzip_open( WORK "/fine.zip", NULL );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( libzip_extract_all( reader, WORK "/jail", NULL, NULL ), LIBZIP_OK );
    libzip_close( reader );
}

DMOD_TEST_STEP( damaged_data_is_detected )
{
    uint8_t zip[512];
    size_t size = HandMade( zip, "x.txt", "good data" );
    zip[30 + 5 + 2] ^= 0x20;                    /* a byte of the data */
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/bad.zip", zip, size ) );
    libzip_reader_t reader = libzip_open( WORK "/bad.zip", NULL );
    DMOD_TEST_EXPECT_NOT_NULL( reader );
    DMOD_TEST_EXPECT_EQ( libzip_test( reader, 0 ), LIBZIP_ERR_CRC );
    char buffer[32];
    DMOD_TEST_EXPECT_EQ( libzip_read( reader, 0, buffer, sizeof( buffer ) ), LIBZIP_ERR_CRC );
    DMOD_TEST_EXPECT_EQ( libzip_extract( reader, 0, WORK "/crc" ), LIBZIP_ERR_CRC );
    DMOD_TEST_EXPECT_FALSE( Exists( WORK "/crc/x.txt" ) );              /* the broken file is not left behind */
    libzip_close( reader );
}

DMOD_TEST_STEP( not_a_zip )
{
    int result = 0;
    DMOD_TEST_EXPECT_NULL( libzip_open( WORK "/missing.zip", &result ) );
    DMOD_TEST_EXPECT_EQ( result, LIBZIP_ERR_IO );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/text.zip", "this is certainly not a zip archive at all", 42 ) );
    DMOD_TEST_EXPECT_NULL( libzip_open( WORK "/text.zip", &result ) );
    DMOD_TEST_EXPECT_EQ( result, LIBZIP_ERR_FORMAT );
    DMOD_TEST_EXPECT_TRUE( WriteFile( WORK "/tiny.zip", "PK", 2 ) );
    DMOD_TEST_EXPECT_NULL( libzip_open( WORK "/tiny.zip", &result ) );
    DMOD_TEST_EXPECT_EQ( result, LIBZIP_ERR_FORMAT );
    DMOD_TEST_EXPECT_NULL( libzip_open( NULL, &result ) );
    DMOD_TEST_EXPECT_EQ( result, LIBZIP_ERR_PARAM );
    DMOD_TEST_EXPECT_NOT_NULL( libzip_strerror( LIBZIP_ERR_CRC ) );
    libzip_close( NULL );
    libzip_abort( NULL );
}

DMOD_TEST_STEP( an_unfinished_archive_is_removed )
{
    libzip_writer_t writer = libzip_create( WORK "/aborted.zip", NULL );
    DMOD_TEST_EXPECT_NOT_NULL( writer );
    DMOD_TEST_EXPECT_EQ( libzip_add_data( writer, "x", 1, "x", 0 ), LIBZIP_OK );
    libzip_abort( writer );
    DMOD_TEST_EXPECT_FALSE( Exists( WORK "/aborted.zip" ) );
}
