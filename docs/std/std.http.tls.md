# std.http.tls

HTTPS for `std.http.client`: the same messages and transport, wrapped in the
TLS bridge the engine ships under `lib/oskel/tls`.

  import std.http.tls as tls;

  let response = tls.get("example.com", 443, "/");
  print(response.status, response.body);

A TLS connection is a map that carries its own writer, reader and closer, so
`std.http.client` stays plain HTTP: importing the client never loads
OpenSSL, and only a program that imports this module records the TLS host
requirement. The chain and the host name are verified against the system
trust store; `openWithCa` trusts one PEM file instead and `openInsecure`
skips verification for a test server. The session is released by `close`,
and a certificate failure is an `open` error value rather than a panic.

## Functions

### `open(host: string, port: int): map`

Opens a verified TLS connection to `host:port`.

### `openWithCa(host: string, port: int, caFile: string): map`

Opens a TLS connection that trusts only `caFile`.

### `openInsecure(host: string, port: int): map`

Opens a TLS connection without certificate verification.

### `openTimeout(host: string, port: int, timeoutMs: int): map`

Opens a verified TLS connection with a receive timeout.

### `openTimeoutWithCa(host: string, port: int, timeoutMs: int, caFile: string): map`

Opens a TLS connection that trusts only `caFile`, with a receive timeout.

### `request(host: string, port: int, request: Request): Response`

Sends `request` over TLS and returns the reply.

### `requestLimited(host: string, port: int, request: Request, limit: int): Response`

Sends `request` over TLS and returns the reply, capped at `limit`.

### `requestWithCa(host: string, port: int, request: Request, caFile: string): Response`

Sends `request` over TLS trusting only `caFile`.

### `get(host: string, port: int, path: string): Response`

`request` with `GET path`.

### `getWithCa(host: string, port: int, path: string, caFile: string): Response`

`requestWithCa` with `GET path`.

### `close(fd: any): int`

Closes a TLS connection and releases the session.

