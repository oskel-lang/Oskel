# std.fs.File

`std.fs.File` is a class module: one file, one public class. The PascalCase
file name is what makes `import std.fs.File;` bind the class itself instead
of the module table (docs/language.md §18.6).

A streaming file handle. The handle is an opaque `ptr` the `fs*` builtins
return; the class owns it and closes it exactly once.

  import std.fs.File;

  fn demo() {
    let f = File("notes.txt", "a");
    defer { f.close(); }
    f.writeln("line");
  }

Modes are `"r"` (read), `"w"` (create or truncate) and `"a"` (create or
append). Everything else is a runtime error.

## Classes

### `File`

A file handle opened with `std.fs.open`.

**Fields**

- `handle: ptr` — The native handle.
- `path: string` — The path the file was opened with.
- `mode: string` — The mode the file was opened with.
- `closed: bool` — True once the file has been closed.

**Methods**

#### `init(path: string, mode: string): void`

Opens `path` in `mode` (`"r"`, `"w"`, `"a"`, with an optional `b`).

#### `read(count: int): string`

Reads up to `count` bytes (or characters in text mode).

#### `readAll(): string`

Reads from the current position to the end.

#### `readLine(): string`

Reads the rest of the current line, without its newline.

#### `eof(): bool`

True when the position is at the end of the file.

#### `write(s: string): File`

Writes `s` and returns the file, so calls chain.

#### `writeln(s: string): File`

Writes `s` followed by a newline and returns the file.

#### `seek(offset: int, origin: string): int`

Moves the position to `offset` from `origin` (`"start"`, `"current"`, `"end"`) and returns it.

#### `position(): int`

Returns the current byte offset.

#### `size(): int`

Returns the file size in bytes.

#### `close(): void`

Closes the handle; calling it twice is harmless.

#### `isClosed(): bool`

True when the file has been closed.

