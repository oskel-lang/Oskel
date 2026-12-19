# std.xml

Standard library: XML.

Imported as `import std.xml;` (qualified: `std.xml.parse`),
`import std.xml.*;` or `import { parse, findAll } from std.xml;`.

A document is a map -- `{ name, attrs, children, text }` -- so the module
needs no new type: `parse` reads a document, `child`/`findAll` walk it,
`attr`/`text` read it and `toText` writes it back. The parser accepts the
XML declaration, comments, processing instructions, a `DOCTYPE` (with or
without an internal subset) and `CDATA` sections, decodes the five named
entities and the numeric forms, and reports a mismatch with its line and
column (`std.xml: 3:14: mismatched closing tag 'b' for 'a'`).

It is pure Oskel over strings and arrays, so the VM, a native binary and
WebAssembly agree byte for byte.

## Functions

### `unescape(text: string): string`

The text an entity reference stands for; `&amp;` -> `&`.

### `escape(text: string): string`

The text with `&`, `<`, `>`, `"` and `'` escaped.

### `parse(text: string): map`

The document's root element.

### `tryParse(text: string): map`

`parse`, with a failure answered as an `error` value.

### `name(node: map): string`

The element's name.

### `attr(node: map, key: string): string?`

The attribute's value, or `nil` when the element does not carry it.

### `children(node: map): array`

The element's child elements, in document order.

### `child(node: map, wanted: string): map?`

The first child element called `wanted`, or `nil`.

### `findAll(node: map, wanted: string): array`

Every descendant (and the element itself) called `wanted`.

### `text(node: map): string`

The character data directly inside the element.

### `allText(node: map): string`

The character data of the element and of every descendant, joined.

### `toText(node: map): string`

The element as XML text; an empty element is written `<name/>`.

