# std.toml

Standard library: TOML, the format `oskel.toml` and `oskel.lock` are written
in.

Imported as `import std.toml;` (qualified: `std.toml.parse`),
`import std.toml.*;` (unqualified: `parse`), `import std.toml as toml;` or
`import { parse, render } from std.toml;`.

A document is the language's own model: a table is a `map`, an array is an
`array`, a table array is an array of maps, and a scalar is a `string`,
`int`, `double` or `bool`. `render` sorts keys so the output is stable, and
`parse(render(d))` gives back the same document.

Supported: `[table]`, `[a.b]`, `[[array.of.tables]]`, bare and quoted keys,
dotted keys, basic strings with the `\b \t \n \f \r \" \\ \uXXXX \UXXXXXXXX`
escapes, literal strings, decimal/hex/octal/binary integers with `_`
separators, floats including `inf` and `nan`, booleans, arrays (multiline,
trailing comma, nested), inline tables, comments and CRLF.

Not supported: multi-line strings (`"""` and `'''`) and the date/time types,
which are kept as the text they were written as. A manifest does not use
them, and guessing a type for `1979-05-27` would lose the only thing the
program can do with it.

A malformed document is a runtime error whose message is
`std.toml: line:column: reason`; `tryParse` reports the same text without
aborting.

`setValue` and `removeKey` edit the *text*, never a re-rendered document, so
comments, blank lines and the file's line endings survive an edit. That is
what `oskelp add` and `oskelp remove` need: rewriting the manifest would drop
every comment the author wrote.

The module is plain Oskel over arrays, maps, strings and integer arithmetic,
so it behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Classes

### `TomlReader`

An incremental TOML reader fed with text chunks.

**Fields**

- `buffer: string` — The text not yet parsed.
- `closed: bool` — True once `close()` was called.

**Methods**

#### `init(): void`

Creates a reader.

#### `feed(text: string): void`

Appends `text` to the buffer.

#### `close(): void`

Closes the reader.

#### `hasNext(): bool`

True when a complete document is buffered.

#### `next(): map`

Returns the next document.

## Functions

### `tryParse(text: string): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `parse(text: string): map`

Parses TOML text into a map (tables are maps, table arrays are arrays).

### `get(document: any, path: array): any`

Reads the value at a key path, or `nil` when it is absent.

### `render(document: map): string`

Renders a document as TOML text (keys sorted, scalars before sub-tables).

### `setValue(text: string, path: array, value: any): string`

Sets a value in the **text**, preserving comments, blank lines and CRLF.

### `removeKey(text: string, path: array): map`

Removes a key from the **text**, returning `{ok, value, error}`.

