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

`spawnProcess`/`spawnArgs` start a child in the background and answer a process
record (`{pid, grouped}`), `isAlive` probes it, `wait` polls until it exits
and `terminate` stops it. A POSIX child is started in its own session when
the host has `setsid`, so `terminate` reaches the whole process group; the
record's `grouped` flag says which shape was used. Windows uses
`Start-Process` and `taskkill /T`, which walks the process tree.

The child inherits the caller's environment and working directory. Its
standard streams are discarded, so a tool that needs the output redirects it
to a file itself -- the same shape `exec` uses.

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

### `spawnProcess(command: string): map`

Starts a shell command in the background and returns its process record.

### `spawnArgs(program: string, args: array): map`

Starts a program with an argument vector in the background.

### `isAlive(process: map): bool`

True while the child (or its process group) is still running.

### `wait(process: map, timeoutMs: int): bool`

Waits for the child, with a timeout in milliseconds (`0` = forever).

### `terminate(process: map): bool`

Terminates the child and its process tree.

## C bindings

### `getenv(name: cstring): cstring`

### `system(command: cstring): int32`

