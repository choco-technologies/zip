# libzip

[![License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![CI](https://github.com/choco-technologies/zip/actions/workflows/ci.yml/badge.svg)](https://github.com/choco-technologies/zip/actions/workflows/ci.yml)

Reading and writing of ZIP archives for DMOD, and the `zip` and `unzip` commands.

## Description

The repository holds three modules:

| Module | Kind | Contents | Size (cortex-m7) |
|---|---|---|---|
| `libzip` | library | **all of the logic**: reading (central directory, stored + deflate, CRC-32 check, extraction with protection against names that leave the destination directory) and writing (files, directories and whole trees, stored or deflated) | 15.5 kB |
| `zip` | application | a thin shell: parses the command line, calls `libzip` | 1.2 kB |
| `unzip` | application | a thin shell: parses the command line, calls `libzip` | 2.7 kB |

Compression is [dmcomp](https://github.com/choco-technologies/dmcomp) (raw DEFLATE, RFC 1951), linked into `libzip`.
The files are those of the file SAL of dmod, so the same code works on a host (through `dmod_loader`) and on a device (dmvfs).
Details and limits: [docs/api-reference.md](docs/api-reference.md).

```
zip [-r] [-0..-9] [-q] archive file...        add files (-r: and what is in the directories)
unzip [-l] [-t] [-q] [-d dir] archive [name...]   list, test or extract
```

## Building

### Using CMake

```bash
mkdir -p build
cd build
cmake ..
cmake --build .
```

CMake automatically uses an installed `dmod-dev` SDK. Without an SDK it fetches
dmod's `develop` branch from GitHub. With the SDK installed, a self-contained
module builds without a DMOD checkout or network access.

Pass `-DDMOD_DIR=/path/to/local/dmod` to select a local checkout, even when the
SDK is installed. The checkout needs its submodules: use `git clone --recursive`
or run `git submodule update --init --recursive` in an existing checkout.
To force the GitHub source build while an SDK is installed, pass
`-DDMOD_USE_INSTALLED_SDK=OFF`. Use separate build directories when switching
between source and installed SDK builds.

For an SDK in a custom prefix, pass `-DCMAKE_PREFIX_PATH=/path/to/prefix`.
Existing `DMOD_TOOLS_NAME` profiles also work with the SDK, for example
`-DDMOD_TOOLS_NAME=arch/armv7/cortex-m7` with the corresponding compiler
installed.

### Using Make

```bash
make DMOD_MODE=DMOD_MODULE DMOD_DIR=/path/to/dmod
```

The legacy Make integration uses a source checkout. For a `dmod-dev` installation,
use the CMake commands above.

## Testing

Tests are built automatically alongside the module (see `tests/`); they cover the round trip, a zip made by another writer (Python's), damaged data, zip-slip names and unfinished archives. Once built,
run them with `ctest`:

```bash
cd build
ctest --output-on-failure
```

`ctest` installs the test module's dependencies with `dmf-get` and then runs
it through `dmod_loader`. To run it manually instead:

```bash
export DMOD_DMF_DIR=$(pwd)/build/dmf
dmf-get install -d ${DMOD_DMF_DIR}/test_libzip-local.dmd -y
dmod_loader build/dmf/test_libzip.dmf
```

## Usage

A module that needs to unpack or pack archives links the library and calls it
(`dmod_link_modules(my_module libzip)`), instead of running the commands:

```c
#include "libzip.h"

int result = 0;
libzip_reader_t reader = libzip_open("/ext/update.zip", &result);
if (reader != NULL)
{
    result = libzip_extract_all(reader, "/ext/update", NULL, NULL);
    libzip_close(reader);
}
if (result != LIBZIP_OK)
{
    DMOD_LOG_ERROR("unzip: %s\n", libzip_strerror(result));
}
```

```c
libzip_writer_t writer = libzip_create("/ext/backup.zip", &result);
libzip_add_path(writer, "/ext/config", NULL, LIBZIP_LEVEL_DEFAULT, 0, NULL, NULL);
libzip_finish(writer);
```

## API

| Function | Description |
|----------|-------------|
| `libzip_open()`, `libzip_close()`, `libzip_count()`, `libzip_entry()`, `libzip_find()` | open an archive and look at its entries |
| `libzip_read()`, `libzip_test()`, `libzip_extract()`, `libzip_extract_all()`, `libzip_test_all()` | the data of the entries |
| `libzip_create()`, `libzip_add_file()`, `libzip_add_data()`, `libzip_add_dir()`, `libzip_add_path()`, `libzip_finish()`, `libzip_abort()` | write an archive |
| `libzip_crc32()`, `libzip_is_safe_name()`, `libzip_strerror()` | helpers |

See [include/libzip.h](include/libzip.h) for the full
declarations and [docs/api-reference.md](docs/api-reference.md) for the
complete reference.

## Documentation

See the `docs/` directory:

- **[api-reference.md](docs/api-reference.md)** - Complete API documentation

View documentation using `dmf-man libzip`.
## Project Structure

```
libzip/
├── docs/              # Documentation (markdown format)
├── include/           # Public headers
│   └── libzip.h
├── src/
│   └── libzip.c           # the whole library
├── tools/
│   ├── zip/               # the `zip` command (main.c, CMakeLists.txt, zip.dmr, README.md)
│   └── unzip/             # the `unzip` command
├── tests/
│   ├── CMakeLists.txt
│   └── libzip_test.c
├── CMakeLists.txt
├── Makefile
├── libzip.dmr
└── manifest.dmm
```

## Author

Patryk Kubiak

## License

MIT
