# std.os

Standard library: process and host operating system.

Imported as `import std.os;` (qualified: `std.os.cwd`),
`import std.os.*;` (unqualified: `cwd`), `import std.os as os;` or
`import { cwd, chdir } from std.os;`.

This module is the high-level OS facade. `platform()` and `arch()` are the
names of the engine that is running the program (the host on the VM, the
compile-time target under `oskel build`); `cwd`/`chdir` sit on top of
`std.fs.dir`, and `exit` is the process exit builtin. The lower-level,
target-independent primitives live in `std.sys`.

`std.os` needs a process and a file system, so it is not a bare-metal
module. `std.sys` is the portable one. The command line stays the `args()`
builtin rather than a re-export: a Windows freestanding image has no argv,
so a re-export would make every import of this module fail there.

## Functions

### `cwd(): string`

Returns the current working directory.

### `chdir(path: string): void`

Changes the current working directory.

### `isWindows(): bool`

True when the program runs on Windows.

### `isLinux(): bool`

True when the program runs on Linux.

### `isMacOs(): bool`

True when the program runs on macOS.

### `pathSeparator(): string`

The directory separator (`\\` on Windows, `/` elsewhere).

### `lineSeparator(): string`

The line separator (`\r\n` on Windows, `\n` elsewhere).

### `envSeparator(): string`

The separator between the entries of a path list (`;` on Windows, `:` elsewhere).

## Constants and variables

### `platform`

let

### `arch`

let

### `exit`

let

