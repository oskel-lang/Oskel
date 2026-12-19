# std.io.text

Shared text primitives for `std.io`.

A module cannot import a name that starts with `_` from another module, so
`isSpace` and `stripCR` are public here. `std.io` re-exports only the line
helpers; the class modules use the two primitives internally.

## Functions

### `isSpace(c: string): bool`

True when `c` is one of the ASCII whitespace characters.

### `stripCR(line: string): string`

Removes a trailing `\r` from `line`.

### `splitOnce(text: string, separator: string): map`

Splits `text` at the first `separator` into `{head, tail}`; `tail` is empty when the separator is absent.

### `splitLines(text: string): array`

Splits `text` into lines on `\n`, dropping a trailing `\r` from each.

### `indent(text: string, prefix: string): string`

Prefixes every non-empty line of `text` with `prefix`.

### `dedent(text: string): string`

Removes the longest common leading whitespace from every line of `text`.

### `joinLines(lines: array): string`

Joins `lines` with `\n`, appending one final newline.

