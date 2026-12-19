# std.http.mime

Standard library: MIME media types.

Imported as `import std.http.mime;` (qualified: `std.http.mime.typeFor`),
`import std.http.mime.*;` or with an alias.

`typeFor` maps a file name or URL path to a media type, and `extensionFor`
does the reverse for the common types. `parseType` splits a
`type/subtype; parameter=value` string into the media type and its
parameters, `formatType` writes it back and `charsetOf` reads the `charset`
parameter. `isTextual` says whether a type carries text, which is what a
caller needs before decoding a body as UTF-8.

The extension table is deliberately small and explicit: an unknown
extension answers `application/octet-stream`, never a guess. The module is
plain Oskel over strings, arrays and maps, so the VM, `oskel build` and
WebAssembly agree byte for byte.

## Functions

### `typeFor(path: string): string`

Returns the media type of `path`, or `application/octet-stream`.

### `extensionFor(type: string): string`

Returns the canonical extension of `type`, or `""` when unknown.

### `tryParseType(text: string): map`

Returns `{ok, value, error}` instead of raising on a malformed media type.

### `parseType(text: string): map`

Parses a media type; a malformed one raises.

### `formatType(mediaType: string, params: map): string`

Returns the media type text of `mediaType` with `params` appended.

### `charsetOf(type: string): string?`

Returns the `charset` parameter of `type`, or `nil`.

### `isTextual(type: string): bool`

True when `type` names a textual representation.

