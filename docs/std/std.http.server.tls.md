# std.http.server.tls

The TLS serving half of HTTP: the same listener and request loop as
`std.http.server`, with every accepted connection wrapped in OpenSSL.

  import std.http.*;
  import std.http.server as server;
  import std.http.server.tls as tls;

  fn handle(req: Request): Response {
    return Response(200, "hello over TLS");
  }

  let listener = tls.listen("127.0.0.1", 8443, 64, certFile, keyFile);
  tls.serve(listener, handle, server.DEFAULT_LIMIT);

The module keeps `std.http.server` plaintext: importing it alone loads no
OpenSSL. A listener carries its certificate and private key, and `accept`
performs the handshake before the server sees a request. The connection it
returns is the `{fd, read, write, closeFn}` map the plain server also
accepts, so keep-alive, request timeouts, chunked bodies and binary bodies
work unchanged. TLS is hosted-only; a freestanding or WebAssembly destination
refuses the `oskel_tls_*` symbols by name.

## Functions

### `listen(host: string, port: int, backlog: int, certificate: string, privateKey: string): map`

Binds and listens with a certificate and key.

### `accept(listener: map): map`

Accepts one TLS connection from `listener`.

### `handleConnectionTimeout(connection: any, handler: any, limit: int, timeoutMs: int): map`

Serves requests on one TLS connection, with a request timeout.

### `handleConnection(connection: any, handler: any, limit: int): map`

Serves requests on one TLS connection.

### `serveOnce(listener: map, handler: any, limit: int): map`

Accepts and serves one TLS connection.

### `serveNTimeout(listener: map, handler: any, count: int, limit: int, timeoutMs: int): map`

Serves `count` TLS connections sequentially, with a request timeout.

### `serveN(listener: map, handler: any, count: int, limit: int): map`

Serves `count` TLS connections sequentially.

### `serveTimeout(listener: map, handler: any, limit: int, timeoutMs: int): map`

Serves TLS connections until the listener is closed, with a timeout.

### `serve(listener: map, handler: any, limit: int): map`

Serves TLS connections until the listener is closed.

### `close(value: any): int`

Closes a TLS listener or connection.

