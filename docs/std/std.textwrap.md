# std.textwrap

Standard library: wrapping and indenting blocks of text.

Imported as `import std.textwrap;` (qualified: `std.textwrap.wrap`),
`import std.textwrap.*;` (unqualified: `wrap`), `import std.textwrap as tw;`
or `import { wrap, fill, dedent } from std.textwrap;`.

  import std.textwrap as tw;
  tw.fill("hello world from oskel", 12)   // "hello world\nfrom oskel"
  tw.wrap("one two three", 7)             // ["one two", "three"]
  tw.indent("a\nb", "> ")                 // "> a\n> b"
  tw.dedent("    a\n      b")             // "a\n  b"

`wrap(text, width, options?)` answers an array of lines; `fill` joins them
with `"\n"`. The optional `options` map accepts `initialIndent`,
`subsequentIndent`, `expandTabs` (default true), `tabsize` (default 8),
`replaceWhitespace` (default true), `dropWhitespace` (default true),
`breakLongWords` (default true) and `breakOnHyphens` (default true).
Widths are counted in Unicode code points (`len` on a string).

The module is pure Oskel over string indexing, `split`, `lines` and maps, so
the VM, the AOT binary and WebAssembly agree by construction.

## Functions

### `wrap(text: string, width: int, rest...: any): array`

Wrap `text` to at most `width` code points per line.
Answers an array of lines without trailing newlines.

### `fill(text: string, width: int, rest...: any): string`

Wrap `text` and join the resulting lines with `"\n"`.
Accepts the same optional `options` map as `wrap`.

### `dedent(text: string): string`

Remove the common leading whitespace of every non-blank line of `text`.

### `indent(text: string, prefix: string, rest...: any): string`

Prefix every line of `text` for which `predicate(line)` is true (optional).

### `shorten(text: string, width: int, placeholder: string): string`

Shorten `text` to `width` code points, ending with `placeholder` if trimmed.

