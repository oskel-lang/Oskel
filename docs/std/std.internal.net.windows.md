# std.internal.net.windows

Internal standard library: TCP sockets, Windows/Winsock variant.

The resolver picks this file for `import std.internal.net` when the
destination is Windows (`ModuleResolver`'s platform variant), so the POSIX
binding in `net.oskl` stays the one Linux and macOS load. The public surface
is the same: a caller owns the descriptor and closes it with `closeSocket`,
`setRecvTimeout` takes a `DWORD` of milliseconds and `recvSomeBytesResult`
reports a timeout through `WSAGetLastError`, whose code is `WSAETIMEDOUT`
(`WSAEWOULDBLOCK` only names a non-blocking socket that has no data).

Winsock differs from the POSIX surface in three ways the declarations below
encode:
  - `SOCKET` is `UINT_PTR` (64-bit on x64), so every handle is an `int64`;
    the Oskel `int` that carries it is 64 bits too.
  - `send`/`recv` return a C `int`, not `ssize_t`, and their length is a C
    `int`; `bind`/`connect` take an `int` length.
  - `closesocket` replaces `close`, and the library must be started with
    `WSAStartup` before the first socket call.

`sockaddr_in` uses the Linux layout on Windows: `sin_family` at 0 (host
order), `sin_port` at 2 (network order), `sin_addr` at 4 and eight zero
bytes. There is no `sin_len`.

## Functions

### `setRecvTimeout(fd: int, ms: int): int`

Sets the receive timeout of a socket.

### `tcpSocket(): int`

Creates a TCP socket.

### `ipv4Address(host: string, port: int): ptr`

Packs `host:port` into a `sockaddr_in` buffer.

### `ipv4AddressValue(value: int, port: int): ptr`

Packs an address and port into a `sockaddr_in` value.

### `addressPort(addr: ptr): int`

Returns the port of a packed `sockaddr_in`.

### `localPort(fd: int): int`

Returns the local port bound to `fd`.

### `bindIPv4(fd: int, host: string, port: int): int`

Binds `fd` to `host:port`.

### `connectIPv4(fd: int, host: string, port: int): int`

Connects `fd` to `host:port`.

### `connectAddress(fd: int, value: int, port: int): int`

Connects `fd` to a packed address.

### `connectHost(fd: int, host: string, port: int): int`

Resolves `host` and connects `fd`.

### `resolveIPv4(host: string): int`

Resolves `host` to an IPv4 address string.

### `listenIPv4(host: string, port: int, backlog: int): map`

Binds and listens on `host:port`.

### `sendAll(fd: int, text: string): int`

Writes all of `text` to `fd`.

### `sendAllBytes(fd: int, values: array): int`

Writes all of `bytes` to `fd`.

### `recvExact(fd: int, count: int): string`

Reads exactly `count` bytes.

### `recvSomeBytes(fd: int, maxBytes: int): array`

Reads whatever is available, as bytes.

### `recvSomeBytesResult(fd: int, maxBytes: int): map`

Reads whatever is available, reporting timeout or close.

### `recvSome(fd: int, maxBytes: int): string`

Reads whatever is available, as text.

### `recvUntilClose(fd: int, limit: int, who: string): string`

Reads text until the peer closes, up to `limit`.

### `recvUntilCloseBytes(fd: int, limit: int, who: string): array`

Reads bytes until the peer closes, up to `limit`.

### `closeSocket(fd: int): int`

Closes `fd`.

## Constants and variables

### `AF_INET`

const

### `SOCK_STREAM`

const

### `IPPROTO_TCP`

const

### `SHUT_RDWR`

const

### `SOCKADDR_IN_BYTES`

const

### `SOCKLEN_BYTES`

const

### `SOCKET_ERROR`

const

### `SOL_SOCKET`

const

### `SO_RCVTIMEO`

const

### `WSAEINTR`

const

### `WSAEWOULDBLOCK`

const

### `WSAETIMEDOUT`

const

## C bindings

### `WSAStartup(version: int32, data: ptr): int32`

### `WSAGetLastError(): int32`

### `socket(af: int32, kind: int32, protocol: int32): int64`

### `bind(s: int64, addr: ptr, len: int32): int32`

### `listen(s: int64, backlog: int32): int32`

### `accept(s: int64, addr: ptr, len: ptr): int64`

### `connect(s: int64, addr: ptr, len: int32): int32`

### `send(s: int64, data: ptr, len: int32, flags: int32): int32`

### `recv(s: int64, data: ptr, len: int32, flags: int32): int32`

### `setsockopt(s: int64, level: int32, name: int32, value: ptr, len: int32): int32`

### `getsockname(s: int64, addr: ptr, len: ptr): int32`

### `shutdown(s: int64, how: int32): int32`

### `closesocket(s: int64): int32`

### `getaddrinfo(node: cstring, service: cstring, hints: ptr, res: ptr): int32`

### `freeaddrinfo(res: ptr): void`

### `memcpy(dst: ptr, src: ptr, n: uint64): ptr`

