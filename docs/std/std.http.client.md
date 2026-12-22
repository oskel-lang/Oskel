# std.http.client

The transport half of HTTP: the piece that moves `std.http` messages over a
TCP connection.

  import std.http.client as client;

  let response = client.get("127.0.0.1", 8080, "/items?limit=2");
  print(response.status, response.body);

`std.http` stays the message half and never opens a socket, so a program that
only builds or parses messages still runs on the VM, under `oskel build` and
on WebAssembly. Importing *this* module is what makes a program a host
program: it loads `std.internal.net`, and the compiler records that as a host
requirement, so a freestanding or WebAssembly destination refuses the build
by name instead of failing on an unresolved libc symbol.

The transport is IPv4 TCP over `std.internal.net` (POSIX on Linux and macOS,
Winsock on Windows). A reply is framed by `Content-Length` or by
`Transfer-Encoding: chunked`; a reply with neither is read until the peer
closes, which is also the only case that ends the connection. The message
parser decodes a chunked body (the chunks, the extensions and the trailers)
before the `Response` is returned, so a caller never sees the chunk framing.
`readResponseFrom` returns the bytes of the next reply in `rest` and whether
the connection stays open, so `open` + `sendRequest` + `readResponse` may be
repeated on one socket with `Connection: keep-alive`; `readResponse` is the
one-reply convenience and discards `rest`, so a caller that reads several
replies threads the previous `rest` into `readResponseFrom`. A request and a
reply travel as bytes, so a body that is not valid UTF-8 round-trips through
`bodyBytes`; a body that decodes also fills `body`. `host` is a name or a
dotted quad: `std.internal.net.resolveIPv4` asks the host resolver. TLS is
the separate `std.http.tls` module, so importing this one keeps no OpenSSL
dependency.

The building blocks (`open`, `openTimeout`, `setTimeout`, `sendRequest`,
`readResponse`, `readResponseFrom`, `readResponseNoBody`, `requestOn`,
`requestOnHost`, `close`) are what `request` composes. A caller that already has the two ends
of a loopback connection in one thread uses them directly; `request` and
`get` block until the peer answers, so they need a server in another thread
or process. A `HEAD` reply has no body: read it with `readResponseNoBody`.

## Functions

### `open(host: string, port: int): map`

Opens a TCP connection to `host:port`.

### `setTimeout(fd: any, ms: int): int`

Sets the receive timeout of a connection.

### `openTimeout(host: string, port: int, timeoutMs: int): map`

Opens a connection with a receive timeout.

### `sendRequest(fd: any, request: Request): int`

Writes `request` to the socket.

### `receive(fd: any, limit: int): string`

Reads the reply until the peer closes, as UTF-8 text.

### `receiveBytes(fd: any, limit: int): array`

Reads the reply until the peer closes, as bytes.

### `close(fd: any): int`

Closes the socket.

### `readResponseFrom(fd: any, limit: int, pending: array, noBody: bool): map`

Reads and parses one reply, leaving the next one in `rest`.

### `readResponse(fd: any, limit: int): map`

Reads and parses one reply, decoding a chunked body.

### `readResponseNoBody(fd: any, limit: int): map`

Reads and parses a reply with no body.

### `requestLimited(host: string, port: int, request: Request, limit: int): Response`

Sends `request` and reads the reply with a `limit`.

### `requestOn(fd: any, request: Request, limit: int): Response`

Sends a request on an open connection and reads one reply.

### `requestOnHost(fd: any, host: string, port: int, request: Request, limit: int): Response`

Sends `request` on an open connection, filling `Host` from `host:port`.

### `request(host: string, port: int, request: Request): Response`

Sends `request` and returns the reply.

### `get(host: string, port: int, path: string): Response`

Sends a `GET path` and returns the reply.

## Constants and variables

### `DEFAULT_LIMIT`

const

