# std.zip

Standard library: ZIP archives (PKWARE APPNOTE 6.3).

Imported as `import std.zip;` (qualified: `std.zip.extract`),
`import std.zip.*;` or `import { extract } from std.zip;`.

`entries` reads the central directory and answers one map per entry
(`name`, `data`, `method`, `crc`, `compressedSize`, `size`), `extract` and
`has` look one up by name, and `names` lists them. `create` writes an
archive from maps carrying `name` and `data` (and an optional `method`,
`0` stored or `8` deflated, which defaults to the smaller of the two).

Stored (`0`) and deflated (`8`) entries are supported; an encrypted entry,
a ZIP64 archive and any other method are refused by name rather than
mis-decoded. Every entry's CRC-32 and size are verified on the way out.

The module is pure Oskel over `std.compress` and `std.hash`, so the VM, a
native binary and WebAssembly agree byte for byte.

## Functions

### `entries(data: array): array`

Every entry of `data`, as a map per entry.

### `names(data: array): array`

The names of every entry of `data`, in central-directory order.

### `has(data: array, name: string): bool`

Whether `data` holds an entry called `name`.

### `extract(data: array, name: string): array`

The uncompressed contents of the entry called `name`.

### `create(entries: array): array`

A ZIP archive holding `entries` (each a map with `name` and `data`).

