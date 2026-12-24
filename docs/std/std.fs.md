# std.fs

Standard library: streaming files.

Imported as `import std.fs;` (qualified: `std.fs.readText`),
`import std.fs.*;` (unqualified: `readText`), `import std.fs as fs;` or
`import { readText, writeText } from std.fs;`. The `File` class lives in its
own class module, so `import std.fs.File;` binds the class directly
(docs/language.md §18.6).

`std.io` is the in-memory stream module; this module is the disk one. File
access is built on the `fs*` primitives, which the VM implements on every
platform, the AOT backend implements for every target with a file system and
the WebAssembly backend implements through the host's file imports (Node's
`node:fs` and WASI preopens). Directory and metadata operations live in
`std.fs.dir`, which has the same coverage.

A path is an ordinary string, so `std.path.join` composes with every
function here. Paths are UTF-8 and a NUL byte is rejected at the primitive.

## Functions

### `open(path: string, mode: string): FileClass`

Opens `path` in `mode` (`"r"`, `"w"`, `"a"`, with an optional `b`).

### `readText(path: string): string`

Reads the whole file at `path` as text.

### `readBytes(path: string): array`

Reads the whole file at `path` as bytes.

### `writeText(path: string, text: string): void`

Writes `text` to `path`, creating or truncating it.

### `appendText(path: string, text: string): void`

Appends `text` to `path`, creating it when absent.

### `readLines(path: string): array`

Reads `path` and returns its lines.

### `writeLines(path: string, lines: array): void`

Writes `lines` to `path`, one per line.

### `copyFile(from: string, to: string): void`

Copies `from` to `to`, replacing `to` when it exists.

### `exists(path: string): bool`

True when `path` names an existing file or directory.

## Constants and variables

### `File`

let

