# std.tar

Standard library: tar archives (POSIX ustar, with PAX and GNU extensions
read).

Imported as `import std.tar;` (qualified: `std.tar.extract`),
`import std.tar.*;` or `import { extract } from std.tar;`.

`entries` walks the 512-byte headers and answers one map per entry
(`name`, `data`, `type`, `mode`, `mtime`, `linkname`); `names`, `has` and
`extract` look one up by name, and `create` writes an archive from maps
carrying `name` and `data` (and an optional `type`, `mode` and `mtime`).

The reader accepts the ustar prefix field, a PAX extended header (`x`/`g`)
and the GNU long-name (`L`) and long-link (`K`) records, because that is
what `tar` and Python's `tarfile` emit for a long or non-ASCII path. Every
header's checksum is verified. The writer emits ustar, splits a long path
over the prefix field and falls back to a PAX `path` record for a name that
still does not fit.

The module is pure Oskel over arrays and strings, so the VM, a native
binary and WebAssembly agree byte for byte.

## Functions

### `entries(data: array): array`

Every entry of `data`, as a map per entry.

### `names(data: array): array`

The names of every entry of `data`, in archive order.

### `has(data: array, name: string): bool`

Whether `data` holds an entry called `name`.

### `extract(data: array, name: string): array`

The contents of the regular-file entry called `name`.

### `create(entries: array): array`

A tar archive holding `entries` (each a map with `name` and `data`).

