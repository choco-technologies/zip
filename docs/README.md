# libzip Documentation

Reading and writing of ZIP archives (stored and deflate) for DMOD, and the `zip` and `unzip` commands over it.

## Contents

- **[api-reference.md](api-reference.md)** - Complete API documentation

## Quick Reference

```c
#include "libzip.h"

libzip_reader_t reader = libzip_open("/ext/pack.zip", NULL);
libzip_extract_all(reader, "/ext/out", NULL, NULL);
libzip_close(reader);
```

View documentation using `dmf-man`:

```bash
dmf-man libzip          # Main documentation
dmf-man libzip api      # API reference
```
