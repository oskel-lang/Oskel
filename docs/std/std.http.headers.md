# std.http.headers

Standard library: HTTP field lines (RFC 9110 §5).

Imported as `import std.http.headers;` (qualified: `std.http.headers.get`),
`import std.http.headers.*;` or with an alias.

A header list is an array of `{name, value}` maps in wire order, duplicates
allowed (`Set-Cookie` repeats, and order is meaningful for it). Names compare
case-insensitively -- `get(headers, "host")` finds `Host` -- and values keep
their text, trailing/leading spaces and tabs trimmed.

The list is the storage `std.http.Request` and `std.http.Response` use, and
the functions are the ones their methods call. `parseLines` and `text` own
the wire form, so a message header block has one reader and one writer.

This is plain Oskel over arrays, strings and `len`, so the VM, `oskel build`
and WebAssembly agree.

## Functions

### `isValidName(name: any): bool`

True when `name` is a valid field name (an RFC 9110 token).

### `indexOf(headers: array, name: string): int`

Returns the position of the first `name` field, or `-1`.

### `get(headers: array, name: string): string?`

Returns the first value of `name`, or `nil`.

### `getAll(headers: array, name: string): array`

Returns every value of `name` in order.

### `has(headers: array, name: string): bool`

True when a `name` field is present.

### `names(headers: array): array`

Returns the field names in order, duplicates included.

### `set(headers: array, name: string, value: string): array`

Returns a copy of `headers` with `name` replaced by `value`.

### `append(headers: array, name: string, value: string): array`

Returns a copy of `headers` with `name: value` appended.

### `remove(headers: array, name: string): int`

Returns a copy of `headers` without the `name` fields.

### `tryParseLines(lines: array, who: string): map`

Parses `name: value` lines into `{ok, value, error}`.

### `parseLines(lines: array, who: string): array`

Parses `name: value` lines, raising on an invalid one.

### `text(headers: array): string`

Renders the fields as `name: value` lines.

