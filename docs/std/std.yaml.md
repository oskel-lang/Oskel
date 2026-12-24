# std.yaml

Standard library: YAML (YAML 1.2 core schema subset).

Imported as `import std.yaml;` (qualified: `std.yaml.parse`),
`import std.yaml.*;` (unqualified: `parse`), `import std.yaml as yaml;` or
`import { parse, render } from std.yaml;`.

A document maps onto the language's own values, exactly like `std.json`:

  YAML null    -> nil          Oskel nil     -> null
  YAML boolean -> bool         Oskel bool    -> true/false
  YAML integer -> int          Oskel int     -> a decimal integer
  YAML float   -> double       Oskel double  -> a float
  YAML string  -> string       Oskel string  -> a string
  YAML sequence-> array        Oskel array   -> a block sequence
  YAML mapping -> map          Oskel map     -> a block mapping

A map key is always a string: the language's maps take string keys, so a
plain `1:` key becomes the string `"1"` and a quoted key keeps its text.

Supported surface: block mappings and sequences indented by spaces, flow
collections (`[a, b]`, `{k: v}`, nested), plain and quoted scalars
(`'single'` with `''`, `"double"` with the YAML escapes), comments, block
scalars (`|` and `>` with the `-`/`+` chomping indicators and an explicit
indentation digit), anchors (`&name`) and aliases (`*name`), the core tags
`!!str`, `!!int`, `!!float`, `!!bool`, `!!null`, `!!map` and `!!seq`, the
`---`/`...` document markers, `%` directives (skipped) and multi-document
streams through `parseAll`/`renderAll`.

Scalar resolution follows the YAML 1.2 core schema: `~`, `null`, `Null` and
`NULL` are nil; `true`/`True`/`TRUE` and `false`/`False`/`FALSE` are bools;
a decimal, `0x`, `0o` or `0b` integer is an `int`; a number with a fraction
or an exponent, `.inf`/`-.inf` and `.nan` are doubles. `yes`/`no`/`on`/`off`
stay strings, because the 1.2 core schema does not give them a boolean type.

An alias answers a **deep copy** of the anchored value, not a shared
reference: the language's arrays and maps are mutable, and two names that
aliased one object would surprise a program that edits one of them.

Not supported: complex keys (`?`), merge keys (`<<`), tags other than the
core set, directives beyond being skipped, and a plain scalar continued on
a following line. A flow collection may span lines.

A malformed document is a runtime error whose message is
`std.yaml: line N, column M: reason`; `tryParse`/`tryParseAll` report the
same text without aborting. `render` writes a document `parse` reads back to
the same value; a string that would be read as another type is quoted.

The module is plain Oskel over arrays, maps, strings and integer arithmetic,
so it behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Functions

### `parse(text: any): any`

Parses the first YAML document; an invalid document raises.

### `parseAll(text: any): array`

Parses every document of a YAML stream; an invalid stream raises.

### `tryParse(text: any): map`

Returns `{ok, value, error}` instead of raising on a bad document.

### `tryParseAll(text: any): map`

Returns `{ok, values, error}` for a whole YAML stream.

### `isValid(text: any): bool`

True when `text` is a valid YAML stream.

### `render(value: any): string`

Renders a value as a YAML document.

### `renderAll(values: array): string`

Renders several values as a multi-document YAML stream.

