# std.fs.dir

Standard library: directories and file metadata.

This is the half of `std.fs` that needs a host directory API. The AOT
backend implements it on every target with a file system, through the same
per-target prelude handles the streaming primitives use, and the WebAssembly
backend implements it through the host's file imports.

  import std.fs.dir;
  std.fs.dir.makeDir("out");
  std.fs.dir.makePath("out/logs/archive");   // every missing parent
  let names = std.fs.dir.listDir("out");
  let info = std.fs.dir.stat("out");
  let logs = std.fs.dir.find("logs", "*.log");
  let absolute = std.fs.dir.abspath("out");
  std.fs.dir.copyTree("out", "backup");
  std.fs.dir.removeTree("backup");           // a link is removed, not followed

Paths are ordinary strings, so `std.path.join` composes with every function.
A NUL byte is rejected at the primitive.

## Functions

### `remove(path: string): void`

Deletes the file at `path`.

### `rename(from: string, to: string): void`

Renames `from` to `to`.

### `makeDir(path: string): void`

Creates the directory `path`; the parent must exist and it must not.

### `makePath(path: string): void`

Creates `path` and any missing parents.

### `removeDir(path: string): void`

Removes the empty directory `path`.

### `removeTree(path: string): void`

Removes `path` and everything below it.

### `listDir(path: string): array`

Returns the entry names of `path`, sorted.

### `walk(path: string): array`

Returns every path below `path`, recursively, sorted.

### `files(path: string): array`

Returns the `.oskl` files below `path`, recursively, sorted.

### `find(path: string, pattern: string): array`

Returns the entries below `path` whose name matches the glob `pattern`.

### `copyTree(from: string, to: string): void`

Copies the directory `from` to `to`, recursively.

### `stat(path: string): map`

Returns a map with `size`, `isDir`, `modified` and the other fields the host provides.

### `exists(path: string): bool`

True when `path` exists.

### `isDir(path: string): bool`

True when `path` is a directory.

### `currentDir(): string`

Returns the current working directory.

### `abspath(path: string): string`

Returns the absolute form of `path`, without resolving symlinks.

### `changeDir(path: string): void`

Changes the current working directory to `path`.

