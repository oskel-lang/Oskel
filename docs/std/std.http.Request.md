# std.http.Request

`std.http.Request` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.http.Request;` bind the class
itself instead of the module table (docs/language.md §18.6).

An HTTP/1.1 request message. The URL is classified once, so `host`, `port`
and `target` are ready for the request line and the `Host` field:

  let r = Request("GET", "https://api.example.com/v1/items?limit=2");
  r.setHeader("Accept", "application/json");
  r.text()

`text()` is the wire form: the request line, the header block with `Host` and
`Content-Length` (from the body's byte length) added when the message has no
explicit one, and the body. It never rewrites a field the caller set -- an
explicit `Host` or `Content-Length` is left exactly as it is. A body set with
`setBodyBytes` has no text form; `bytes()` is the wire form that carries it.

## Classes

### `Request`

An HTTP/1.1 request: method, target, authority and fields.

**Fields**

- `method: string` — The request method.
- `scheme: string?` — The URL scheme, when the target is absolute.
- `host: string?` — The authority host, when the request carries one.
- `port: int?` — The authority port, when the request carries one.
- `target: string` — The request target.
- `version: string` — The HTTP version (`HTTP/1.1`).
- `headers: array` — The header fields, in order.
- `body: string` — The message body, as text when it is valid UTF-8.
- `bodyBytes: array` — The message body, as raw bytes when it is not text.
- `hasBinaryBody: bool` — True when the body was set with `setBodyBytes` and is not text.

**Methods**

#### `init(method: string, url: any): void`

Builds a request for `method` and `url`.

#### `setMethod(method: string): void`

Replaces the method.

#### `hasAuthority(): bool`

True when the request target carries an authority.

#### `authority(): string?`

Returns the authority of the target, or `nil`.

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

Renders the request line and fields, without the body.

#### `text(): string`

Renders the request as HTTP/1.1 text.

#### `bytes(): array`

Renders the request as HTTP/1.1 bytes.

