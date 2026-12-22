# std.http.server

The serving half of HTTP: read a request from a TCP connection, hand it to a
handler and write the response back.

  import std.http.*;
  import std.http.server as server;

  fn handle(req: Request): Response {
    return Response(200, "hello");
  }

  let listener = server.listen("127.0.0.1", 8080, server.DEFAULT_BACKLOG);
  server.serve(listener.fd, handle, server.DEFAULT_LIMIT);

`std.http` stays the message half and never opens a socket, so a program that
only builds or parses messages still runs on the VM, under `oskel build` and
on WebAssembly. Importing *this* module is what makes a program a host
program: it loads `std.internal.net`, and the compiler records that as a host
requirement, so a freestanding or WebAssembly destination refuses the build
by name instead of failing on an unresolved libc symbol.

The server is IPv4 TCP over `std.internal.net` (POSIX on Linux and macOS,
Winsock on Windows). It is deliberately small and blocking. A connection
serves requests until the peer closes, the request timeout expires, a
request asks for `Connection: close`, or `DEFAULT_MAX_REQUESTS` have been
answered; a pipelined request that arrived with the previous one stays in
the connection's buffer and is read next. `serveNTimeout`/`serveTimeout`
take a receive timeout in milliseconds, and `handleConnectionTimeout` is
the per-connection form. This listener is plaintext; `std.http.server.tls`
wraps an accepted connection in TLS, and the client side has HTTPS in
`std.http.tls`. Concurrency is composed from outside, by running `serveN` in
a `std.thread` worker.

A request body is framed by `Content-Length` or by
`Transfer-Encoding: chunked`; an `Expect: 100-continue` is answered before
the body is read. `HEAD` gets the headers of the corresponding `GET` with no
body, and every response carries a `Content-Length`. A body is read and
written as bytes, so a payload that is not valid UTF-8 round-trips through
`bodyBytes`; a body that decodes also fills `body`.

The building blocks (`listen`, `accept`, `readRequest`, `readRequestFrom`,
`sendResponse`, `handleConnection`, `handleConnectionTimeout`) exist for a
caller that wants to drive the loop itself; `serveOnce`/`serveN`/`serveNTimeout`/
`serve`/`serveTimeout` are the loop. A connection is a descriptor or a map
carrying its own `read`/`write`/`closeFn`, which is what lets
`std.http.server.tls` reuse this whole path. A malformed request is answered with
`400`, a timeout with `408`, an oversized one with `413` or `431`, an
unsupported transfer coding with `501`, and a handler that raises or does
not return a `Response` with `500` -- none of them aborts the process.

## Functions

### `listen(host: string, port: int, backlog: int): map`

Binds and listens on `host:port`.

### `accept(listener: any): map`

Accepts one connection from a listener or its descriptor.

### `close(value: any): int`

Closes a listener, a descriptor or a connection map.

### `readRequestFrom(conn: map): map`

### `readRequest(fd: any, limit: int): map`

Reads one HTTP request from `fd`, capped at `limit` bytes.

### `sendResponse(connection: any, response: Response): int`

Writes `response` to `fd` and closes it.

### `handleConnectionTimeout(fd: any, handler: any, limit: int, timeoutMs: int): map`

### `handleConnection(fd: any, handler: any, limit: int): map`

Serves requests on `fd` until the peer closes.

### `serveOnce(listenerFd: any, handler: any, limit: int): map`

Accepts one connection and serves it.

### `serveNTimeout(listenerFd: any, handler: any, count: int, limit: int, timeoutMs: int): map`

### `serveN(listenerFd: any, handler: any, count: int, limit: int): map`

Serves `count` connections sequentially.

### `serveTimeout(listenerFd: any, handler: any, limit: int, timeoutMs: int): map`

Serves connections until the listener is closed.

### `serve(listenerFd: any, handler: any, limit: int): map`

Serves connections until the listener is closed.

## Constants and variables

### `DEFAULT_LIMIT`

const

### `DEFAULT_BACKLOG`

const

### `DEFAULT_MAX_REQUESTS`

const

