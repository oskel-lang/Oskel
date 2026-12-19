# std.ini

Standard library: INI configuration files.

Imported as `import std.ini;` (qualified: `std.ini.parse`),
`import std.ini.*;` (unqualified: `parse`), `import std.ini as ini;` or
`import { parse, render } from std.ini;`.

A document is the language's own types: a `map` of section name to a `map` of
key to `string`, with the keys written before the first `[section]` header
living in `GLOBAL_SECTION`. The format carries no types, so every value is
read back as the text it was written as; `getInt`, `getBool` and `getDouble`
convert on demand, `getOr`/`getIntOr`/`getBoolOr`/`getDoubleOr` fall back
instead of raising, and `render` writes a scalar with `str`.

Supported: `[section]` headers (a repeated header merges into the section),
`key = value` and `key: value`, `;` and `#` comments (a whole line, or a
trailing one after whitespace), unquoted values (a Windows path needs no
escaping), and quoted values with either `"` or `'` where a doubled quote is
the quote itself. A quoted value is literal: a backslash is not an escape, so
`path = "C:\new\table"` keeps both separators.

Not supported: multi-line values, interpolation, nested sections and
includes. An INI file has none of them, and the desktop read functions
(`GetPrivateProfileString`, `configparser`) do not either.

A malformed document is a runtime error whose message is
`std.ini: line:column: reason`; `tryParse` reports the same text without
aborting. A leading UTF-8 BOM is skipped, because the Windows editors that
write these files add one.

`setValue` and `removeKey` edit the *text*, never a re-rendered document, so
comments, blank lines and the file's line endings survive an edit. An edited
line is rewritten with `=`, whichever separator the author first used.

The module is plain Oskel over arrays, maps, strings and integer arithmetic,
so it behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Functions

### `tryParse(text: string): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `parse(text: string): map`

Parses INI text into a map of sections.

### `get(document: any, section: string, key: string): any`

Returns the raw value, or `nil` when the key is absent.

### `getOr(document: any, section: string, key: string, fallback: string): string`

Returns the value, or `fallback` when the key is absent.

### `getInt(document: any, section: string, key: string): int`

Returns the value as an `int`; a missing or invalid value raises.

### `getIntOr(document: any, section: string, key: string, fallback: int): int`

Returns the value as an `int`, or `fallback`.

### `getDouble(document: any, section: string, key: string): double`

Returns the value as a `double`; a missing or invalid value raises.

### `getDoubleOr(document: any, section: string, key: string, fallback: double): double`

Returns the value as a `double`, or `fallback`.

### `getBool(document: any, section: string, key: string): bool`

Returns the value as a `bool`; a missing or invalid value raises.

### `getBoolOr(document: any, section: string, key: string, fallback: bool): bool`

Returns the value as a `bool`, or `fallback`.

### `render(document: map): string`

Renders a document as INI text.

### `setValue(text: string, section: string, key: string, value: any): string`

Sets a key in the **text**, preserving comments and layout.

### `removeKey(text: string, section: string, key: string): map`

Removes a key from the **text**, returning `{ok, value, error}`.

## Constants and variables

### `GLOBAL_SECTION`

const

The section name for keys that appear before any `[section]`.

