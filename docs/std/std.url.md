# std.url

Standard library: URLs (RFC 3986).

Imported as `import std.url;` (qualified: `std.url.parse`),
`import std.url.*;` (unqualified: `parse`), `import std.url as u;` or
`import { parse, resolve } from std.url;`.

A parsed URL is an ordinary map:

  {
    scheme: "https" or nil,
    user: "ada" or nil,
    password: "secret" or nil,
    host: "example.com" or nil,
    port: 8443, "" for an empty port, or nil,
    path: "/a/b",
    query: "q=1&x=2" or nil,
    fragment: "top" or nil,
  }

`parse` keeps the components percent-encoded, so `format(parse(text))` is
the input again; the `decode*` helpers turn a component into text. The
module covers the generic syntax, relative resolution (RFC 3986 §5.2) and
the `application/x-www-form-urlencoded` query form (`+` is a space).

`hostPort`/`defaultPort` complete the authority with the scheme's default
port, taking the default table and the IPv6 bracketing from `std.net`.

It is plain Oskel over indexing, slicing, `len`, `ord`/`chr`, `str`, `type`,
`panic`, `split`/`join`, closures and `std.net`, so it behaves identically on
the development VM, under `oskel build` and on WebAssembly.

## Functions

### `tryParse(text: any): map`

Returns `{ok, value, error}` instead of raising on a malformed URL.

### `parse(text: any): map`

Parses `text` into a URL map (scheme, userinfo, host, port, path, query, fragment).

### `isValid(text: any): bool`

True when `text` is an absolute URL this module accepts.

### `format(url: any): string`

Renders a URL map back to text.

### `encodeComponent(s: any): string`

Percent-encodes everything but the unreserved characters.

### `encodePath(s: any): string`

Percent-encodes a path, keeping `/` and the path punctuation.

### `encodeQueryComponent(s: any): string`

Percent-encodes a query key or value (a space becomes `+`).

### `decodeComponent(s: any): string`

Decodes `%XX` escapes; a malformed escape raises.

### `decodeQueryComponent(s: any): string`

Decodes a query key or value, turning `+` into a space.

### `encodeForm(s: any): string`

Encodes `s` as `application/x-www-form-urlencoded`.

### `decodeForm(s: any): string`

Decodes `application/x-www-form-urlencoded` text.

### `parseQuery(query: any): array`

Parses a query string into `{name, value}` pairs.

### `parseQueryMap(query: any): map`

Parses a query string into a map (the last value wins).

### `parseQueryAll(query: any): map`

Parses a query string into a map of arrays (every value kept).

### `queryGet(query: any, name: string): any`

Returns the first value of `name` in `query`, or `nil`.

### `queryGetAll(query: any, name: string): array`

Returns every value of `name` in `query`.

### `buildQuery(pairs: any): string`

Renders `{name, value}` pairs as a query string.

### `withQuery(url: any, pairs: any): map`

Returns a copy of `url` with its query replaced by `pairs`.

### `removeDotSegments(path: any): string`

Resolves `.` and `..` segments in a path (RFC 3986 §5.2.4).

### `resolve(base: any, reference: any): string`

Resolves `reference` against the absolute `base` (RFC 3986 §5.2).

### `origin(url: any): any`

Returns the `scheme://host[:port]` origin of `url`.

### `isAbsolute(text: any): bool`

True when `text` starts with a scheme.

### `defaultPort(url: any): any`

Returns the default port of the URL scheme, or `nil`.

### `hostPort(url: any): any`

Returns `host:port` with the port omitted when it is the scheme default.

