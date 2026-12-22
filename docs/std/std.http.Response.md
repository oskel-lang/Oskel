# std.http.Response

`std.http.Response` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.http.Response;` bind the class
itself instead of the module table (docs/language.md §18.6).

An HTTP/1.1 response message. The reason phrase comes from
`std.http.status.statusText`, so the common case needs no text:

  let r = Response(404, "not here");
  r.setHeader("Content-Type", "text/plain");
  r.text()

`text()` is the wire form: the status line, the header block with
`Content-Length` added from the body's byte length when the message has no
explicit one, and the body. A field the caller set is never rewritten. A
body set with `setBodyBytes` has no text form; `bytes()` is the wire form
that carries it.

## Classes

### `Response`

An HTTP/1.1 response: status, reason, fields and body.

**Fields**

- `version: string` — The HTTP version (`HTTP/1.1`).
- `status: int` — The status code.
- `reason: string` — The reason phrase.
- `headers: array` — The header fields, in order.
- `body: string` — The message body, as text when it is valid UTF-8.
- `bodyBytes: array` — The message body, as raw bytes when it is not text.
- `hasBinaryBody: bool` — True when the body was set with `setBodyBytes` and is not text.

**Methods**

#### `init(status: int, body: any): void`

Builds a response with `status` and `body`.

#### `setStatus(status: int): void`

Replaces the status code.

#### `isSuccess(): bool`

True for a `2xx` status.

#### `isRedirect(): bool`

True for a `3xx` status.

#### `isClientError(): bool`

True for a `4xx` status.

#### `isServerError(): bool`

True for a `5xx` status.

#### `setHeader(name: string, value: string): void`

Replaces every value of `name`.

#### `addHeader(name: string, value: string): void`

Appends a value to `name`.

#### `getHeader(name: string): string?`

Returns the first value of `name`, or `nil`.

#### `getAllHeaders(name: string): array`

Returns every value of `name`.

#### `hasHeader(name: string): bool`

True when `name` is present.

#### `removeHeader(name: string): int`

Removes every value of `name` and returns how many it removed.

#### `headerNames(): array`

Returns the field names in order, without duplicates.

#### `setBodyBytes(values: array): void`

Sets a binary body from `values`.

#### `bodyByteLength(): int`

Returns the body's byte length, binary or text.

#### `head(): string`

Renders the status line and fields, without the body.

#### `text(): string`

Renders the response as HTTP/1.1 text.

#### `bytes(): array`

Renders the response as HTTP/1.1 bytes.

