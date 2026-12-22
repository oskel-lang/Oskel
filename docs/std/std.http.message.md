# std.http.message

Standard library: HTTP/1.1 message parsing.

Imported as `import std.http.message;`, `import std.http.message.*;` or with
an alias. Most callers reach it through the `std.http` facade, which aliases
the four functions below.

  let r = parseRequest("GET /a?b=1 HTTP/1.1\r\nHost: example.com\r\n\r\n");
  r.target    // "/a?b=1"
  r.host      // "example.com"

A message is read as a head and a body, split at the first blank line: CRLF
and a bare LF both end a line, and the body is kept byte for byte. A
`Transfer-Encoding` whose final coding is `chunked` is decoded here: the
chunk sizes, the extensions and the trailers are consumed, the trailers
become ordinary fields, `Content-Length` and `Trailer` are dropped, and the
`Transfer-Encoding` keeps only the codings in front of `chunked` (a
`gzip, chunked` body is de-chunked and still gzip-encoded). `parseRequest`
and `parseResponse` raise on a malformed message; the `try` forms return
`{ok, value, error}` so a server can answer 400 instead of aborting.
`tryParseRequestBytes`/`tryParseResponseBytes` take the head and body as one
byte array, so a body that is not valid UTF-8 fills `bodyBytes` instead of
being rejected; a body that decodes fills `body` and clears
`hasBinaryBody`.

This is plain Oskel over strings, arrays, `std.bytes` and `std.url`, so the
VM, `oskel build` and WebAssembly agree.

## Functions

### `tryParseRequest(text: any): map`

Parses a request into `{ok, value, error}`.

### `tryParseRequestBytes(values: array): map`

Parses request bytes into `{ok, value, error}`.

### `parseRequestBytes(values: array): Request`

Parses request bytes; malformed bytes raise.

### `parseRequest(text: any): Request`

Parses a request, raising on an invalid message.

### `tryParseResponse(text: any): map`

Parses a response into `{ok, value, error}`.

### `tryParseResponseBytes(values: array): map`

Parses response bytes into `{ok, value, error}`.

### `parseResponseBytes(values: array): Response`

Parses response bytes; malformed bytes raise.

### `parseResponse(text: any): Response`

Parses a response, raising on an invalid message.

