# std.internal.net

Internal standard library: TCP sockets.

This module is the hosted POSIX socket binding. It is deliberately internal:
user code imports `std.net` for address text and will get the public socket
facade when that layer lands. Import it as `import std.internal.net as net;`
(qualified: `net.socket(...)`).

Scope and limits:
  - IPv4 TCP only. `std.net.parseIPv4` supplies the address text, and
    `resolveIPv4` asks the host's resolver (`getaddrinfo`) for a name.
  - Hosted POSIX (Linux and macOS). The development VM resolves the symbols
    through libc; `oskel build --mode hosted` links them through the host C
    library. A Windows destination loads `net.windows.oskl` instead (the
    resolver's platform variant), so this file stays the POSIX binding.
    Freestanding and WebAssembly have no binding, so a program that imports
    the module there is a hosted-only program.
  - The functions are the thin C surface, not a connection object. A caller
    owns the descriptor and closes it with `close`.
  - The receive helpers return text: the bytes are decoded as UTF-8, so a
    multibyte payload round-trips and a stream that is not valid UTF-8 is a
    runtime error rather than a string of replacement code points. The
    `recvSomeBytes`/`sendAllBytes` pair works in raw bytes, so a caller that
    frames a message by a byte count -- or joins a sequence split across
    reads -- can decode once it has every byte. `setRecvTimeout` sets
    `SO_RCVTIMEO`, and `recvSomeBytesResult` reports whether a read stopped
    at EOF, at a timeout or on a socket error, which `recvSomeBytes` folds
    into an empty array.

A `sockaddr_in` is built and read with the pointer builtins, so no struct
crosses the FFI boundary. Linux uses:

  family  @ 0   (2 bytes, host order)
  port    @ 2   (2 bytes, network order)
  address @ 4   (4 bytes, network order)
  zero    @ 8   (8 bytes)

BSD and macOS put `sin_len` at 0 and `sin_family` at 1; the port and address
offsets are the same.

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

## C bindings

### `socket(domain: int32, kind: int32, protocol: int32): int32`

### `bind(fd: int32, addr: ptr, len: uint32): int32`

### `listen(fd: int32, backlog: int32): int32`

### `accept(fd: int32, addr: ptr, len: ptr): int32`

### `connect(fd: int32, addr: ptr, len: uint32): int32`

### `send(fd: int32, data: ptr, len: uint64, flags: int32): int64`

### `recv(fd: int32, data: ptr, len: uint64, flags: int32): int64`

### `setsockopt(fd: int32, level: int32, name: int32, value: ptr, len: uint32): int32`

### `getsockname(fd: int32, addr: ptr, len: ptr): int32`

### `shutdown(fd: int32, how: int32): int32`

### `close(fd: int32): int32`

### `getaddrinfo(node: cstring, service: cstring, hints: ptr, res: ptr): int32`

### `freeaddrinfo(res: ptr): void`

### `memcpy(dst: ptr, src: ptr, n: uint64): ptr`

