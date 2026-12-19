# std.os.process

Standard library: child processes and the environment.

Imported as `import std.os.process;` (qualified: `std.os.process.exec`),
`import std.os.process.*;` (unqualified: `exec`), `import std.os.process as
proc;` or `import { exec, env } from std.os.process;`.

This module is the `extern "C"` surface of the C library, so it needs a host.
The development VM and a hosted `oskel build` have one; a freestanding image,
a bare-metal image and a WASM module do not, and `oskel build` refuses a
program that imports it by name -- `std.os.process requires a hosted binary;
add '--mode hosted'`, or `std.os.process is unavailable on WebAssembly; it
runs the host shell` -- with exit 65, never a mis-compiled image. The
requirement is recorded on the module itself, so the import decides, not
whichever symbol the lowerer happens to reach first. That is also why `std.os`
stays freestanding-safe and does not re-export this module.

`exec` runs the host shell -- `/bin/sh -c` on Linux and macOS, `cmd /c` on
Windows -- so its argument is a *shell command line*, not a program plus an
argument vector. Quote every value with `shellQuote` before joining it, or a
path with a space silently becomes two arguments; `execArgs` does exactly
that and is what a tool should call.

The environment is read-only: `env` answers `""` for a variable that is not
set, `hasEnv` tells that apart from a variable set to the empty string, and
`envOr` takes the fallback.

## Functions

### `hasEnv(name: string): bool`

True when the environment variable is set.

### `env(name: string): string`

Returns the environment variable, or `nil` when it is unset.

### `envOr(name: string, fallback: string): string`

Returns the environment variable, or `fallback` when it is unset.

### `homeDir(): string`

Returns the home directory, or `nil` when the host does not report one.

### `tmpDir(): string`

Returns the temporary directory.

### `userName(): string`

Returns the current user name, or `nil` when the host does not report one.

### `shellQuote(text: string): string`

Quotes `text` for the host shell (`sh` or `cmd.exe`).

### `exec(command: string): int`

Runs `command` through the shell and returns its exit code.

### `execArgs(program: string, args: array): int`

## C bindings

### `getenv(name: cstring): cstring`

### `system(command: cstring): int32`

