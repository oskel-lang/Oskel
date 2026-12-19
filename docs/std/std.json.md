# std.json

Standard library: JSON.

Imported as `import std.json;` (qualified: `std.json.parse`),
`import std.json.*;` (unqualified: `parse`), or
`import { parse, stringify } from std.json;` (selective).

JSON maps onto Oskel's own values, so no new runtime type is added:

  JSON null    -> nil          Oskel nil     -> null
  JSON boolean -> bool         Oskel bool    -> boolean
  JSON number  -> int|double   Oskel int     -> integer
  JSON string  -> string       Oskel double  -> number
  JSON array   -> array        Oskel array   -> array
  JSON object  -> map          Oskel map     -> object

A JSON number becomes an `int` when it is an integer literal that fits the
64-bit range, and a `double` otherwise (a fraction, an exponent, or a value
outside the range). `stringify` refuses the values JSON cannot spell: a
non-finite number (inf/nan) and a value that is not one of the six above (a
function, a range, an error).

The module is written in plain Oskel over the portable primitive surface
(indexing, slicing, `len`, `ord`/`chr`, `int`/`double`/`str`/`type`, `panic`,
`for ... in`, closures), so it behaves identically on the development VM and
under `oskel build` (the AOT backend). It deliberately avoids the collection
and string methods (`.split`, `.map`, `.join`, ...) and the `pcall`
builtin, which the AOT backend does not implement yet (DEVELOPMENT.md PHASE
7f and the backlog), so importing it never breaks a native build.

## Classes

### `JsonReader`

Reads a sequence of JSON values from one string -- JSON Lines, or any text
with several whitespace-separated values. `next()` parses one value and
advances; `eof()` tells the end of the input apart from a `null` value.

let r = JsonReader("1 2 {\"a\": 3}");
r.next()   // 1
r.next()   // 2
r.next().a // 3
r.eof()    // true

**Fields**

- `state: map` — The parser state shared by the reader methods.

**Methods**

#### `init(text: string): void`

Creates a reader over `text`, which may hold several JSON documents.

#### `eof(): bool`

True when no document is left.

#### `next(): any`

Parses and returns the next document.

#### `position(): int`

Returns the current byte offset.

### `JsonLines`

Reads newline-framed JSON (JSON Lines): `feed` appends a chunk, `hasNext`
says whether a complete line is buffered, and `next` parses it. A chunk may
split a line anywhere; blank lines are skipped.

let lines = JsonLines();
lines.feed("{\"a\": 1}\n");
lines.next().a // 1

**Fields**

- `buffer: string` — The partial line left by the previous `next()`.
- `closed: bool` — True once `close()` was called.

**Methods**

#### `init(): void`

Creates an empty newline-delimited JSON reader.

#### `feed(text: string): void`

Adds a chunk; a chunk may split a line anywhere.

#### `close(): void`

Marks the stream closed after the last chunk.

#### `hasNext(): bool`

True when a complete line is buffered.

#### `next(): any`

Parses and returns the next value.

#### `eof(): bool`

True when the stream is closed and no line is buffered.

## Functions

### `parse(text: any): any`

Parses `text` as JSON and returns the value; an invalid document raises.

### `isValid(text: any): bool`

True when `text` is a valid JSON document.

### `tryParse(text: any): map`

Returns `{ok, value, error}` instead of raising on invalid input.

### `pointer(document: any, path: string): any`

Reads the RFC 6901 JSON Pointer `path` from `document`; a missing path raises.

### `tryPointer(document: any, path: string): map`

Returns `{ok, value, error}` for a pointer read.

### `hasPointer(document: any, path: string): bool`

True when `path` resolves in `document`.

### `setPointer(document: any, path: string, value: any): any`

Sets `value` at `path`, creating intermediate containers.

### `addPointer(document: any, path: string, value: any): any`

Adds `value` at `path` (an array insert, or a new map entry).

### `removePointer(document: any, path: string): any`

Removes the value at `path`.

### `applyPatch(document: any, patch: array): any`

Applies an RFC 6902 JSON Patch array to `document`.

### `tryApplyPatch(document: any, patch: array): map`

Returns `{ok, value, error}` for a patch.

### `stringify(value: any, rest...: int): string`

Renders `value` as JSON; the first extra argument is the indent (0 is compact).

