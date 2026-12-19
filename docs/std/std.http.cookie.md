# std.http.cookie

Standard library: HTTP cookies (RFC 6265).

Imported as `import std.http.cookie;` (qualified:
`std.http.cookie.parseHeader`), `import std.http.cookie.*;` or with an
alias.

`parseHeader` reads the `Cookie` request field, `formatCookie` writes one
pair, `parseSetCookie` reads a `Set-Cookie` response field with its
attributes and `formatSetCookie` writes it back. A cookie is a plain map,
so the engine needs no runtime type:

  {
    name, value, path, domain, expires, expiresAt, maxAge,
    secure, httpOnly, sameSite, extensions
  }

`expiresAt` is Unix epoch seconds when the `Expires` attribute parsed;
`maxAge` is the raw seconds from `Max-Age`. `CookieJar` (the class module
`std.http.CookieJar`) stores the parsed cookies and builds the request
header.

Values are validated as RFC 6265 `cookie-octet` text. A value that needs
other bytes must be percent-encoded by the caller, which keeps the wire
form unambiguous. The module is plain Oskel over strings, arrays, maps and
`std.datetime`, so the VM, `oskel build` and WebAssembly agree.

## Functions

### `isExpired(cookie: any, now: int): bool`

True when `cookie` has an `expiresAt` at or before `now`.

### `defaultPath(requestPath: string): string`

Returns the default cookie path for a request target.

### `domainMatches(host: string, domain: string, hostOnly: bool): bool`

True when `host` domain-matches `domain`.

### `pathMatches(requestPath: string, cookiePath: string): bool`

True when `requestPath` path-matches `cookiePath`.

### `tryParseHeader(text: string): map`

Returns `{ok, value, error}` instead of raising on a malformed header.

### `parseHeader(text: string): array`

Parses a `Cookie` request field; a malformed one raises.

### `formatCookie(name: string, value: string): string`

Returns the `name=value` text of one cookie pair.

### `tryParseSetCookie(text: string): map`

Returns `{ok, value, error}` instead of raising on a malformed `Set-Cookie`.

### `parseSetCookie(text: string): map`

Parses a `Set-Cookie` response field; a malformed one raises.

### `formatSetCookie(cookie: any): string`

Returns the `Set-Cookie` text of a cookie map.

