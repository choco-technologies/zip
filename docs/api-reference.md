# libzip API reference

Reading and writing of ZIP archives. All of the logic is here: the `zip` and `unzip` commands only parse
their command lines and call these functions.

Every function returns a `libzip_result_t` (0 or a positive number is success) or, for the ones that create
an object, takes an `int* result` to say why it failed.

## Types

| Type | Meaning |
|---|---|
| `libzip_reader_t` | an archive opened for reading (`libzip_open`) |
| `libzip_writer_t` | an archive being written (`libzip_create`) |
| `libzip_entry_t` | an entry: `name` (with `/`, a directory ends with `/`), `size`, `compressed_size`, `crc32`, `method`, `dos_date`, `dos_time`, `is_dir` |
| `libzip_progress_t` | `void (*)(const libzip_entry_t*, void* user)`: called before each entry is extracted, tested or added |

## Results

| Value | Meaning |
|---|---|
| `LIBZIP_OK` | success |
| `LIBZIP_ERR_PARAM` | an argument is NULL or out of range |
| `LIBZIP_ERR_IO` | a file could not be opened, read, written or created |
| `LIBZIP_ERR_MEMORY` | not enough memory |
| `LIBZIP_ERR_FORMAT` | not a ZIP archive, or a damaged one |
| `LIBZIP_ERR_UNSUPPORTED` | an encrypted entry, ZIP64 or an unknown compression method |
| `LIBZIP_ERR_CRC` | the data of an entry does not match its CRC-32 (or its size) |
| `LIBZIP_ERR_UNSAFE_PATH` | a name that would leave the destination directory |
| `LIBZIP_ERR_NOT_FOUND` | no such entry |
| `LIBZIP_ERR_TOO_BIG` | too many entries, or a file or an archive of 4 GiB or more |

`libzip_strerror(result)` gives the text.

## Reading

| Function | Description |
|---|---|
| `libzip_open(path, &result)` | open an archive (its central directory is read into memory) |
| `libzip_close(reader)` | close it (NULL is fine) |
| `libzip_count(reader)` | number of entries |
| `libzip_entry(reader, index, &entry)` | describe an entry (in order is fast, backwards is slower) |
| `libzip_find(reader, name)` | index of the entry of that name, or `LIBZIP_ERR_NOT_FOUND` |
| `libzip_read(reader, index, buffer, capacity)` | the data of an entry into memory, CRC checked; returns its size |
| `libzip_test(reader, index)` / `libzip_test_all(reader, progress, user)` | check data against the CRC-32 |
| `libzip_extract(reader, index, directory)` | extract one entry under a directory (made when missing) |
| `libzip_extract_all(reader, directory, progress, user)` | extract everything; the names are checked first, so nothing is written when one is unsafe |

Extraction overwrites existing files, creates the directories on the way and removes a file whose data fail the CRC check.

## Writing

| Function | Description |
|---|---|
| `libzip_create(path, &result)` | create an archive (an existing file is overwritten) |
| `libzip_add_file(writer, path, name, level)` | add a file |
| `libzip_add_data(writer, data, size, name, level)` | add data from memory as a file |
| `libzip_add_dir(writer, name)` | add an empty directory entry |
| `libzip_add_path(writer, path, name, level, flags, progress, user)` | add a file, or a directory with everything under it (`name` NULL: the path, without leading `/` and `./`; `LIBZIP_ADD_NO_RECURSE`: the directory entry only) |
| `libzip_finish(writer)` | write the central directory and close |
| `libzip_abort(writer)` | close and remove an unfinished archive (NULL is fine) |

`level` is `LIBZIP_LEVEL_STORE` (0), 1 (fastest) .. 9 (smallest) or `LIBZIP_LEVEL_DEFAULT` (6).
A file that does not shrink is stored. After a failure that leaves the archive half-written the writer refuses
further additions, and `libzip_finish()` reports the error and removes the file.

## Other

| Function | Description |
|---|---|
| `libzip_crc32(crc, data, size)` | CRC-32 of the ZIP, in pieces (start with 0) |
| `libzip_is_safe_name(name)` | `false` for an absolute name, a `..` component or a drive letter |

## Limits

- Methods: stored (0) and deflate (8, by dmcomp). No encryption, no ZIP64, no multi-disk archives; at most 65535 entries.
- A name has at most `LIBZIP_NAME_MAX - 1` bytes, a path on disk `LIBZIP_PATH_MAX - 1`; directories nest 16 deep when adding.
- Memory: a stored entry goes through a 2 kB buffer. A deflated entry is handled in memory: reading needs its compressed and
  its uncompressed size on the heap together (plus 2 kB of work memory), writing needs the file, the result and ~330 kB for the
  tables of the encoder. When there is not enough memory to compress a file, the writer stores it; the reader reports
  `LIBZIP_ERR_MEMORY`.
- Entries are written with the date 1980-01-01 (there is no clock in the library); the reader gives the stored date and time.
