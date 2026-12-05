/*
 * zip: the command. All of the logic is in libzip; this only reads the command line.
 *
 *   zip [-r] [-0..-9] [-q] archive file...
 */
#include "dmod.h"
#include "libzip.h"
#include <string.h>

static void PrintUsage( void )
{
    Dmod_Printf( "Usage: zip [-r] [-0..-9] [-q] archive file...\n" );
    Dmod_Printf( "  -r   go into directories (without it a directory is added as an empty entry)\n" );
    Dmod_Printf( "  -0   store only; -1 fastest .. -9 smallest compression (default -6)\n" );
    Dmod_Printf( "  -q   quiet\n" );
}

static void Announce( const libzip_entry_t* entry, void* user )
{
    (void)user;
    Dmod_Printf( "  adding: %s\n", entry->name );
}

int main( int argc, char* argv[] )
{
    bool recursive = false;
    bool quiet = false;
    int level = LIBZIP_LEVEL_DEFAULT;
    int first = 1;

    for( ; first < argc && argv[first][0] == '-' && argv[first][1] != '\0'; first++ )
    {
        for( const char* o = &argv[first][1]; *o != '\0'; o++ )
        {
            if( *o == 'r' )
            {
                recursive = true;
            }
            else if( *o == 'q' )
            {
                quiet = true;
            }
            else if( *o >= '0' && *o <= '9' )
            {
                level = *o - '0';
            }
            else
            {
                PrintUsage();
                return 1;
            }
        }
    }
    if( argc - first < 2 )
    {
        PrintUsage();
        return 1;
    }

    const char* archive = argv[first];
    int result = LIBZIP_OK;
    libzip_writer_t writer = libzip_create( archive, &result );
    for( int i = first + 1; writer != NULL && i < argc && result == LIBZIP_OK; i++ )
    {
        result = libzip_add_path( writer, argv[i], NULL, level, recursive ? 0 : LIBZIP_ADD_NO_RECURSE,
                                  quiet ? NULL : Announce, NULL );
        if( result != LIBZIP_OK )
        {
            Dmod_Printf( "zip: %s: %s\n", argv[i], libzip_strerror( result ) );
        }
    }
    if( writer != NULL )
    {
        if( result == LIBZIP_OK )
        {
            result = libzip_finish( writer );
        }
        else
        {
            libzip_abort( writer );
        }
    }
    if( result != LIBZIP_OK )
    {
        Dmod_Printf( "zip: %s: %s\n", archive, libzip_strerror( result ) );
        return 1;
    }
    return 0;
}
