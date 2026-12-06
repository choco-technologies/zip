# zip

The `zip` command: a thin shell over [libzip](../../README.md) - it parses the command line and calls the library.

```
zip [-r] [-0..-9] [-q] archive file...
```

| Option | |
|---|---|
| `-r` | go into directories (without it a directory is added as an empty entry) |
| `-0` | store only |
| `-1` .. `-9` | compression from the fastest to the smallest (default `-6`) |
| `-q` | quiet |

Names in the archive are the paths as given, without a leading `/` and `./`. A file that does not shrink is stored.
The result is an ordinary ZIP archive: `unzip` of any system reads it.

```
zip -r backup.zip /ext/config
```
