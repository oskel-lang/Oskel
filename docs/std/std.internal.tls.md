# std.internal.tls

Internal standard library: TLS over OpenSSL.

The module is the Oskel side of the bridge that ships under
`lib/oskel/tls`. It is deliberately internal: user code imports
`std.http.tls` and asks for a TLS connection there. The bridge
(`bindings/tls/tls_shim.c`) is the only file that includes OpenSSL; it links
the library statically into `oskel_tls`, so a program never passes
`--link-lib ssl` or installs OpenSSL itself.

A session is an opaque pointer owned by the caller's connection. The socket
descriptor stays separate: `connect(fd, ...)` wraps a descriptor that
`std.internal.net` already opened, and `close(session)` never closes the
descriptor -- the caller does that, in that order.

The module is hosted-only by construction. Using a function loads the
bridge, and the compiler records the `oskel_tls_*` externs as a host
requirement: a freestanding or WebAssembly destination refuses the build by
name.

## Functions

### `lastError(session: ptr): string`

### `connect(fd: int, host: string, verify: bool, caFile: string): map`

Wraps `fd` in a TLS client session, as `{ok, session, error}`.

### `accept(fd: int, certificate: string, privateKey: string): map`

Wraps `fd` in a TLS server session, as `{ok, session, error}`.

### `readSome(session: ptr, maxBytes: int): map`

Reads up to `maxBytes` bytes, as `{ok, data, error}`.

### `writeAll(session: ptr, values: array): int`

Writes every byte of `values`, returning the count or a negative error.

### `close(session: ptr): void`

Releases a TLS session; the socket descriptor stays the caller's.

## C bindings

### `oskel_tls_connect(fd: int64, host: cstring, verify: int32, caFile: cstring, error: ptr, errorSize: int32): ptr`

### `oskel_tls_accept(fd: int64, certificate: cstring, privateKey: cstring, error: ptr, errorSize: int32): ptr`

### `oskel_tls_read(session: ptr, data: ptr, size: int32): int32`

### `oskel_tls_write(session: ptr, data: ptr, size: int32): int32`

### `oskel_tls_last_error(session: ptr): cstring`

### `oskel_tls_close(session: ptr): void`

