# std.io

In-memory text streams.

`std.io` is the facade over the focused submodules: `reader`, `writer` and
`text`. The classes live in their PascalCase modules, so
`import std.io.StringReader;` binds the class itself; this file keeps the
grouped `import std.io.*` surface working.

File access lives in `std.fs`; this module is in-memory only. Everything
here is plain Oskel over strings, so it runs on the VM, in a native binary
and on WebAssembly.

## Functions

### `splitLines(s: string): array`

Splits `s` into lines on `\n`, dropping a trailing `\r` from each.

### `joinLines(lines: array): string`

Joins `lines` with `\n`, appending one final newline.

### `splitOnce(s: string, separator: string): map`

Splits `s` at the first `separator` into `{head, tail}`; `tail` is empty when the separator is absent.

### `indent(s: string, prefix: string): string`

Prefixes every non-empty line of `s` with `prefix`.

### `dedent(s: string): string`

Removes the longest common leading whitespace from every line of `s`.

### `copy(reader: any, writer: any): int`

Copies every character from `reader` to `writer` and returns the count.

## Constants and variables

### `StringReader`

let

### `StringWriter`

let

