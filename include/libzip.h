#ifndef LIBZIP_H
#define LIBZIP_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "dmod_types.h"
#include "libzip_defs.h"

/**
 * libzip: reading and writing ZIP archives.
 *
 * All of the logic of the `zip` and `unzip` commands lives here; the commands only parse their
 * command line and call these functions.
 *
 * What is supported:
 *  - methods 0 (stored) and 8 (deflate, by dmcomp); CRC-32 of every extracted file is checked;
 *  - archives of up to 65535 entries, no entry or archive of 4 GiB or more (no ZIP64);
 *  - no encryption, no multi-disk archives;
 *  - names with '/' (a '\' in an archive is read as '/'); a name that would leave the destination directory
 *    (absolute, a ".." component, a drive letter) is never extracted or added: LIBZIP_ERR_UNSAFE_PATH.
 *
 * Memory: a stored entry is copied through a small buffer. A deflated entry is handled in memory, so
 * reading it needs its compressed and its uncompressed size on the heap together (plus 2 kB of work memory),
 * and writing it needs the file, the result and ~330 kB of the encoder's tables. When there is not enough
 * memory to compress a file, the writer stores it instead; the reader reports LIBZIP_ERR_MEMORY.
 *
 * Paths are the paths of the file SAL of dmod (the same on a host and on a device). Extraction overwrites
 * existing files.
 */

/** Longest name of an entry, with the terminating zero */
#define LIBZIP_NAME_MAX         256

/** Longest path of a file on disk the library builds (destination + name), with the terminating zero */
#define LIBZIP_PATH_MAX         512

/** Compression level: store only */
#define LIBZIP_LEVEL_STORE      0

/** Compression level: the default one (6) */
#define LIBZIP_LEVEL_DEFAULT    (-1)

/** Compression method of an entry: stored */
#define LIBZIP_METHOD_STORED    0

/** Compression method of an entry: deflate */
#define LIBZIP_METHOD_DEFLATE   8

/** Results of the functions: 0 or a positive number is success */
typedef enum
{
    LIBZIP_OK               =  0,   //!< Success
    LIBZIP_ERR_PARAM        = -1,   //!< An argument is NULL or out of range
    LIBZIP_ERR_IO           = -2,   //!< A file could not be opened, read, written or created
    LIBZIP_ERR_MEMORY       = -3,   //!< Not enough memory
    LIBZIP_ERR_FORMAT       = -4,   //!< Not a ZIP archive, or a damaged one
    LIBZIP_ERR_UNSUPPORTED  = -5,   //!< An encrypted entry, ZIP64 or an unknown compression method
    LIBZIP_ERR_CRC          = -6,   //!< The data of an entry does not match its CRC-32 (or its size)
    LIBZIP_ERR_UNSAFE_PATH  = -7,   //!< A name that leaves the destination directory
    LIBZIP_ERR_NOT_FOUND    = -8,   //!< No such entry
    LIBZIP_ERR_TOO_BIG      = -9,   //!< Too many entries, or a file or an archive of 4 GiB or more
} libzip_result_t;

/** An entry of an archive */
typedef struct
{
    char        name[LIBZIP_NAME_MAX];  //!< Name with '/' separators; a directory ends with '/'
    uint32_t    size;                   //!< Size of the data when extracted
    uint32_t    compressed_size;        //!< Size of the data in the archive
    uint32_t    crc32;                  //!< CRC-32 of the data
    uint16_t    method;                 //!< LIBZIP_METHOD_STORED or LIBZIP_METHOD_DEFLATE
    uint16_t    dos_date;               //!< Modification date, MS-DOS format
    uint16_t    dos_time;               //!< Modification time, MS-DOS format
    bool        is_dir;                 //!< The entry is a directory
} libzip_entry_t;

/** Called for every entry just before it is extracted, added or tested */
typedef void (*libzip_progress_t)( const libzip_entry_t* entry, void* user );

/** Opened archive (reading) */
typedef struct libzip_reader* libzip_reader_t;

/** Archive being written */
typedef struct libzip_writer* libzip_writer_t;

/**
 * @brief Text of a result
 *
 * @param result    A libzip_result_t
 * @return Constant string, never NULL
 */
dmod_libzip_api(1.0, const char*, _strerror, ( int result ));

/**
 * @brief CRC-32 (IEEE 802.3, the one of ZIP) of a block of data
 *
 * @param crc       The CRC so far: 0 for the first block
 * @param data      The data
 * @param size      Size of the data
 * @return The CRC of the data so far
 */
dmod_libzip_api(1.0, uint32_t, _crc32, ( uint32_t crc, const void* data, size_t size ));

/**
 * @brief Check that a name is safe: relative and staying under the destination directory
 *
 * @param name      Name of an entry
 * @return true when it is
 */
dmod_libzip_api(1.0, bool, _is_safe_name, ( const char* name ));

/* ------------------------------------------------------------------------------------------------ */
/*                                           Reading                                                */
/* ------------------------------------------------------------------------------------------------ */

/**
 * @brief Open an archive for reading
 *
 * The central directory is read into memory (a few dozen bytes per entry).
 *
 * @param path      Path of the archive
 * @param result    Where to put the reason of a failure (may be NULL)
 * @return The archive, or NULL on a failure
 */
dmod_libzip_api(1.0, libzip_reader_t, _open, ( const char* path, int* result ));

/**
 * @brief Close an archive; safe with NULL
 */
dmod_libzip_api(1.0, void, _close, ( libzip_reader_t reader ));

/**
 * @brief Number of entries (files and directories) in the archive
 */
dmod_libzip_api(1.0, int, _count, ( libzip_reader_t reader ));

/**
 * @brief Describe the entry number `index` (0 .. count - 1)
 *
 * Going through the entries in order is fast; going back is slower.
 *
 * @return LIBZIP_OK, or LIBZIP_ERR_PARAM for a bad index, LIBZIP_ERR_FORMAT for a damaged directory
 */
dmod_libzip_api(1.0, int, _entry, ( libzip_reader_t reader, int index, libzip_entry_t* entry ));

/**
 * @brief Find an entry by its name
 *
 * @return The index of the entry, or LIBZIP_ERR_NOT_FOUND
 */
dmod_libzip_api(1.0, int, _find, ( libzip_reader_t reader, const char* name ));

/**
 * @brief Read the data of an entry into memory
 *
 * @param reader    The archive
 * @param index     The entry
 * @param buffer    Buffer for the data
 * @param capacity  Size of the buffer: at least the size of the entry
 * @return Size of the data, or a negative libzip_result_t (CRC checked)
 */
dmod_libzip_api(1.0, int, _read, ( libzip_reader_t reader, int index, void* buffer, size_t capacity ));

/**
 * @brief Check the data of an entry against its CRC-32, without storing it
 *
 * @return LIBZIP_OK, LIBZIP_ERR_CRC, or another error
 */
dmod_libzip_api(1.0, int, _test, ( libzip_reader_t reader, int index ));

/**
 * @brief Extract one entry under a directory
 *
 * Creates the directories on the way. A file whose data fails the CRC check is removed.
 *
 * @param reader    The archive
 * @param index     The entry
 * @param directory Destination directory ("." for the current one), created when missing
 * @return LIBZIP_OK or an error
 */
dmod_libzip_api(1.0, int, _extract, ( libzip_reader_t reader, int index, const char* directory ));

/**
 * @brief Extract all of the entries under a directory
 *
 * The names of all entries are checked first: when one of them is unsafe nothing is extracted.
 *
 * @param reader    The archive
 * @param directory Destination directory, created when missing
 * @param progress  Called before each entry (may be NULL)
 * @param user      Passed to `progress`
 * @return LIBZIP_OK, or the first error
 */
dmod_libzip_api(1.0, int, _extract_all, ( libzip_reader_t reader, const char* directory, libzip_progress_t progress, void* user ));

/**
 * @brief Check all of the entries against their CRC-32
 *
 * @return LIBZIP_OK, or the first error
 */
dmod_libzip_api(1.0, int, _test_all, ( libzip_reader_t reader, libzip_progress_t progress, void* user ));

/* ------------------------------------------------------------------------------------------------ */
/*                                           Writing                                                */
/* ------------------------------------------------------------------------------------------------ */

/**
 * @brief Create an archive (an existing file is overwritten)
 *
 * @param path      Path of the archive
 * @param result    Where to put the reason of a failure (may be NULL)
 * @return The archive, or NULL on a failure
 */
dmod_libzip_api(1.0, libzip_writer_t, _create, ( const char* path, int* result ));

/**
 * @brief Add a file
 *
 * @param writer    The archive
 * @param path      Path of the file to read
 * @param name      Name of the entry
 * @param level     LIBZIP_LEVEL_STORE, 1 (fastest) .. 9 (smallest), or LIBZIP_LEVEL_DEFAULT. A file that does
 *                  not shrink is stored.
 * @return LIBZIP_OK or an error
 */
dmod_libzip_api(1.0, int, _add_file, ( libzip_writer_t writer, const char* path, const char* name, int level ));

/**
 * @brief Add data from memory as a file
 *
 * @return LIBZIP_OK or an error
 */
dmod_libzip_api(1.0, int, _add_data, ( libzip_writer_t writer, const void* data, size_t size, const char* name, int level ));

/**
 * @brief Add an (empty) directory entry
 *
 * @param name      Name of the directory, with or without the closing '/'
 * @return LIBZIP_OK or an error
 */
dmod_libzip_api(1.0, int, _add_dir, ( libzip_writer_t writer, const char* name ));

/** Flag of libzip_add_path(): a directory is added as an entry only, without what is in it */
#define LIBZIP_ADD_NO_RECURSE   0x01

/**
 * @brief Add a file, or a directory with everything under it
 *
 * @param writer    The archive
 * @param path      Path of a file or a directory
 * @param name      Name of the entry for it; for a directory, the prefix of the names under it ("" is the root of the
 *                  archive). NULL: the name is the path without a leading '/' and "./" (like Info-ZIP does).
 * @param level     See libzip_add_file()
 * @param flags     LIBZIP_ADD_* flags
 * @param progress  Called before each entry (may be NULL)
 * @param user      Passed to `progress`
 * @return LIBZIP_OK or an error
 */
dmod_libzip_api(1.0, int, _add_path, ( libzip_writer_t writer, const char* path, const char* name, int level, uint32_t flags,
                                       libzip_progress_t progress, void* user ));

/**
 * @brief Write the central directory and close the archive; the handle is gone afterwards
 *
 * @return LIBZIP_OK or an error (the file is removed then)
 */
dmod_libzip_api(1.0, int, _finish, ( libzip_writer_t writer ));

/**
 * @brief Close and remove an archive that is not finished; safe with NULL
 */
dmod_libzip_api(1.0, void, _abort, ( libzip_writer_t writer ));

#endif // LIBZIP_H
