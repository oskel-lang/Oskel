# std.http

HTTP/1.1 messages.

`std.http` is the facade over the focused submodules: `Request`, `Response`
and `CookieJar` are the class modules, `message` parses and `status` owns the
reason phrases. The media-type and cookie helpers live in `std.http.mime` and
`std.http.cookie`; this file keeps the grouped `import std.http.*` surface
working.

  let r = Request("GET", "https://example.com/a?b=1");
  r.setHeader("Accept", "text/plain");
  r.text()

This is the *message* half of HTTP: building, parsing and serializing the
text a request or a response is made of. It opens no socket and does no DNS
lookup, so it runs on WebAssembly and on a bare-metal image alike. The
transport is a separate module, `std.http.client` (hosted only); importing it
is what makes a program need a host. `std.http.client` is the plain client
transport, `std.http.tls` adds HTTPS to it, and `std.http.server` plus
`std.http.server.tls` are the plaintext and TLS serving halves.

Everything here is plain Oskel over strings, arrays, `std.url` and `std.net`,
so it runs identically on the VM, under `oskel build` and on WebAssembly.

## Functions

### `parseRequest(text: string): request`

Parses an HTTP/1.1 request; malformed text raises.

### `tryParseRequest(text: string): request?`

Returns `{ok, value, error}` instead of raising on malformed text.

### `parseRequestBytes(values: array): request`

Parses an HTTP/1.1 request from bytes; malformed bytes raise.

### `tryParseRequestBytes(values: array): request?`

Returns `{ok, value, error}` for request bytes instead of raising.

### `parseResponse(text: string): response`

Parses an HTTP/1.1 response; malformed text raises.

### `tryParseResponse(text: string): response?`

Returns `{ok, value, error}` instead of raising on malformed text.

### `parseResponseBytes(values: array): response`

Parses an HTTP/1.1 response from bytes; malformed bytes raise.

### `tryParseResponseBytes(values: array): response?`

Returns `{ok, value, error}` for response bytes instead of raising.

### `statusText(code: int): string`

Returns the reason phrase of a status code.

### `isSuccess(code: int): bool`

True for a `2xx` status.

### `isRedirect(code: int): bool`

True for a `3xx` status.

### `isClientError(code: int): bool`

True for a `4xx` status.

### `isServerError(code: int): bool`

True for a `5xx` status.

## Constants and variables

### `Request`

let

The HTTP request class, re-exported.

### `Response`

let

The HTTP response class, re-exported.

### `CookieJar`

let

The HTTP cookie jar, re-exported.

