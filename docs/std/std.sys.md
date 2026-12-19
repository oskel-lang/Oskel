# std.sys

Standard library: portable system primitives.

Imported as `import std.sys;` (qualified: `std.sys.time`),
`import std.sys.*;` (unqualified: `time`), `import std.sys as sys;` or
`import { time, clock } from std.sys;`.

`std.sys` is the target-independent half of the system surface: the wall
clock, the monotonic clock, the target names and the process exit. It uses
only builtins the VM and every AOT target seed, so it also builds for bare
metal. The process and filesystem half lives in `std.os`.

`memSize()` is deliberately not re-exported: only the bare-metal AOT target
backs it, so a re-export would make this module fail to build on every
hosted target.

## Functions

### `pointerSize(): int`

Returns the pointer size in bytes.

### `is64Bit(): bool`

True on a 64-bit target.

### `isWindows(): bool`

True on Windows.

### `isLinux(): bool`

True on Linux.

### `isMacOs(): bool`

True on macOS.

### `isBareMetal(): bool`

True in a bare-metal image.

## Constants and variables

### `platform`

let

The host platform name (`linux`, `windows`, `macos`, ...).

### `arch`

let

The host architecture name (`x86_64`, `aarch64`, ...).

### `time`

let

The wall-clock time in epoch seconds.

### `clock`

let

A monotonic clock in seconds, for measuring elapsed time.

### `exit`

let

Terminates the process with `code`.

