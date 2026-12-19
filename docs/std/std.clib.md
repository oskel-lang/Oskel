# std.clib

Standard library: the C error surface.

`import std.clib;` (qualified: `std.clib.errno`), `import std.clib.*;`
(unqualified: `errno`), `import std.clib as clib;` or
`import { errno, errorText } from std.clib;`.

C reports failure out of band: a call returns -1 or NULL and the reason lands
in `errno`, a per-thread integer the C library owns. Reading it is the one
thing a plain `extern "C"` binding cannot express, because `errno` is
`#define errno (*accessor())` rather than a symbol: there is nothing to
declare and nothing to link, and the accessor is spelled `__errno_location`
on glibc and musl, `__error` on macOS and `_errno` on the UCRT. The compiler
knows the target, so the `cErrno()`/`cSetErrno()` builtins bind the right one
and this module is the documented surface over them.

  extern "C" { fn fopen(path: cstring, mode: cstring): ptr; }
  let handle = fopen(cstring("/nope"), "r");
  if handle == nil { print(clib.errorText(clib.errno())); }

Read `errno()` immediately after the call that failed. C sets it only on
failure and never clears it, so a successful call leaves the previous value
in place; the number is meaningful only when the call reported an error.
`setErrno()` is the other direction: an Oskel callback that has to tell C it
failed returns -1 and sets the reason here.

Every hosted destination carries the module: Linux (glibc and musl), macOS
and Windows. A freestanding image has no C library to ask, so `oskel build`
needs `--mode hosted` and says so by name.

The constants follow the C library the program is linked against: the Linux
asm-generic numbers, Darwin's, or the UCRT's. The ones that differ are
resolved when the module loads, so a program compares `errno()` with the
name and gets the right number on every hosted platform. A constant the
target does not define keeps the Linux value and never matches a real error.

## Functions

### `errno(): int`

Returns the C library `errno` of the calling thread.

### `setErrno(code: int): void`

Sets the C library `errno`.

### `errorText(code: int): string`

Returns the C library message for `code`.

## Constants and variables

### `EPERM`

const

### `ENOENT`

const

### `ESRCH`

const

### `EINTR`

const

### `EIO`

const

### `ENXIO`

const

### `E2BIG`

const

### `ENOEXEC`

const

### `EBADF`

const

### `ECHILD`

const

### `EAGAIN`

let

### `ENOMEM`

const

### `EACCES`

const

### `EFAULT`

const

### `ENOTBLK`

const

### `EBUSY`

const

### `EEXIST`

const

### `EXDEV`

const

### `ENODEV`

const

### `ENOTDIR`

const

### `EISDIR`

const

### `EINVAL`

const

### `ENFILE`

const

### `EMFILE`

const

### `ENOTTY`

const

### `ETXTBSY`

let

### `EFBIG`

const

### `ENOSPC`

const

### `ESPIPE`

const

### `EROFS`

const

### `EMLINK`

const

### `EPIPE`

const

### `EDOM`

const

### `ERANGE`

const

### `ENAMETOOLONG`

let

### `ENOSYS`

let

### `ENOTEMPTY`

let

### `ELOOP`

let

### `EOVERFLOW`

let

### `EMSGSIZE`

let

### `EADDRINUSE`

let

### `EADDRNOTAVAIL`

let

### `ECONNABORTED`

let

### `ECONNRESET`

let

### `ENOBUFS`

let

### `EISCONN`

let

### `ENOTCONN`

let

### `ETIMEDOUT`

let

### `ECONNREFUSED`

let

### `EINPROGRESS`

let

## C bindings

### `strerror(code: int32): cstring`

