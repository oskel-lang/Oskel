# std.internal.net_async

Internal standard library: asynchronous socket reads.

Hosted, like `std.internal.net`. The compiler's event loop owns
`awaitReady`: it parks the task in `poll(2)` on Linux/macOS and `WSAPoll` on
Windows until the descriptor is readable, so a read waits without burning a
step. The scheduler is single-threaded, so no other task can consume the
socket between the wake-up and `recv`; a blocking `recv` after readiness
therefore returns promptly.

The result map is `{ok, data, error}`. `error` is `"timeout"` when the wait
expires, `"closed"` when the peer closes or the read fails, and nil on
success. `recvExact` keeps the bytes it already read when a later wait fails.

## Functions

### `recvSome(fd: int, maxBytes: int, timeoutMs: int): map`

Reads whatever is available, parking until the socket is readable.

### `recvExact(fd: int, count: int, timeoutMs: int): map`

Reads exactly `count` bytes, parking until they arrive.

