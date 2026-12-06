# unzip

The `unzip` command: a thin shell over [libzip](../../README.md) - it parses the command line and calls the library.

```
unzip [-l] [-t] [-q] [-d directory] archive [name...]
```

| Option | |
|---|---|
| `-l` | list the entries |
| `-t` | test the data of the entries (CRC-32) without extracting |
| `-d dir` | extract under this directory (made when missing; default: the current one) |
| `-q` | quiet |
| `-o` | accepted: existing files are always overwritten |

With names, only the entries of exactly those names are extracted. A name that would leave the destination directory
(`/etc/x`, `../x`) is refused, and when an archive holds one, nothing is extracted. A file whose data fail the CRC check is removed.

```
unzip -d /ext/update update.zip
```
