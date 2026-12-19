# std.http.status

Standard library: HTTP status codes (RFC 9110 §15).

Imported as `import std.http.status;` (qualified: `std.http.status.isSuccess`),
`import std.http.status.*;` (unqualified: `isSuccess`) or with an alias.

`statusText` is the registered reason phrase, so a response can be built
without repeating it, and the five predicates classify a code by its hundred.
A code this module does not know returns `""`; the code itself is still valid
and a caller may supply its own text.

This is plain Oskel over `int` comparisons, so the VM, `oskel build` and
WebAssembly agree.

## Functions

### `statusText(code: int): string`

Returns the reason phrase for `code`, or `"Unknown"`.

### `isValid(code: int): bool`

True when `code` is a known status code.

### `isInformational(code: int): bool`

True for a `1xx` status code.

### `isSuccess(code: int): bool`

True for a `2xx` status code.

### `isRedirect(code: int): bool`

True for a `3xx` status code.

### `isClientError(code: int): bool`

True for a `4xx` status code.

### `isServerError(code: int): bool`

True for a `5xx` status code.

