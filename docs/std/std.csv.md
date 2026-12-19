# std.csv

Standard library: CSV (RFC 4180) parsing and serialization.

Imported as `import std.csv;` (qualified: `std.csv.parse`),
`import std.csv.*;` (unqualified: `parse`), `import std.csv as c;` or
`import { parse, stringify } from std.csv;`.

A record is an array of field strings, so `parse` returns an array of arrays
and `stringify` accepts the same shape. No new runtime type is added, and
the module composes with `std.collections` (`map`, `filter`, ...) and
`std.bytes`.

The reader accepts the quoting rules of RFC 4180:

  - a record is separated by `\r\n`, `\n` or a lone `\r`;
  - a field is separated by `,` (or the delimiter passed to `parseWith`);
  - a field may be quoted with `"`, in which case it may contain the
    delimiter, a newline and a doubled quote (`""` for one `"`);
  - a `"` inside an unquoted field is an ordinary character.

After a closing quote only a delimiter, a newline or the end of the input is
accepted. That strictness is deliberate: `"a"b` is a malformed record, not
a field named `ab`, so a typo is reported instead of silently swallowed.

The writer quotes a field when it is empty or contains the delimiter, a
quote, a carriage return or a line feed, so every value round-trips through
`parse`. An empty field is always written as `""` because an unquoted empty
field in a one-field record would be indistinguishable from no record at
all. A record must have at least one field: CSV has no spelling for a
zero-field record, so writing one is a runtime error instead of a silent
loss.

The module is written in plain Oskel over the portable primitive surface
(indexing, slicing, `len`, `type`, `str`, `panic`, `for ... in`, closures),
so it behaves identically on the development VM, under `oskel build` and on
WebAssembly. `stringify` assembles its output with `std.io.StringWriter`, a
pure-Oskel class whose balanced tree keeps a large table linear instead of
copying the prefix once per field.

## Classes

### `CsvReader`

An incremental CSV reader fed with text chunks.

**Fields**

- `buffer: string` — The text not yet parsed.
- `delimiter: string` — The field delimiter.
- `closed: bool` — True once `close()` was called.

**Methods**

#### `init(delimiter: string): void`

Creates a reader with `delimiter`.

#### `feed(text: string): void`

Appends `text` to the buffer.

#### `close(): void`

Closes the reader.

#### `hasNext(): bool`

True when a complete record is buffered.

#### `next(): array`

Returns the next record.

## Functions

### `parseWith(text: string, delimiter: string): array`

Parses CSV text that uses `delimiter`.

### `parse(text: string): array`

Parses comma-separated text into rows of fields.

### `tryParseWith(text: string, delimiter: string): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `tryParse(text: string): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `isValid(text: string): bool`

True when `text` is well-formed CSV.

### `stringifyWith(rows: array, delimiter: string, eol: string): string`

Renders rows with `delimiter` and `eol`, quoting when needed.

### `stringify(rows: array): string`

Renders rows as comma-separated text with `\n` line endings.

### `toMaps(rows: array): array`

Treats the first row as a header and returns one map per data row.

### `fromMaps(records: array, columns: array): array`

Renders records as rows using `columns` as the header.

