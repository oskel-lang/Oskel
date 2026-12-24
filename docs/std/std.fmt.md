# std.fmt

Standard library: text formatting.

Imported as `import std.fmt;` (qualified: `std.fmt.format`),
`import std.fmt.*;` (unqualified: `format`), `import std.fmt as f;` or
`import { format, fmt } from std.fmt;`.

A template is ordinary text with placeholders. A placeholder is `{}` (the
next positional argument), `{0}` (an explicit index) or `{name}` (a key of
the map `formatNamed` receives). Doubling a brace writes it literally:
`{{` is `{` and `}}` is `}`.

  format("{} + {} = {}", [2, 3, 5])      // "2 + 3 = 5"
  fmt("{} + {} = {}", 2, 3, 5)           // the same, variadic
  formatNamed("Hello, {name}!", {name: "Ada"})

A placeholder may carry a format specification after a colon:

  {[fill]align[width][.precision][type]}

`align` is `<` (left), `>` (right) or `^` (centre); `fill` is the character
written around the value (default a space) and `width` the minimum number of
code points. A leading `0` before the width pads numbers with zeros. The
`type` is one of:

  s   the value as text (the default for any value)
  d   a decimal integer
  b   a binary integer        o   an octal integer
  x   a lower-case hexadecimal integer   X   upper-case
  f   a fixed-point number (default 6 fraction digits)
  e   scientific notation (default 6 fraction digits)   E   upper-case
  %   a percentage: the value times 100, then `f` and a `%`

Without a type the value is rendered with `str`, and a string honours
`.precision` as a truncation. The default alignment is right for a number
and left for everything else.

  format("{:>6}|{:<6}|{:^6}", ["ab", "ab", "ab"])   // "    ab|ab    |  ab  "
  format("{:08.3f}", [3.14159])                     // "0003.142"
  format("{:x}", [255])                             // "ff"
  format("{:.2}", ["abcdef"])                       // "ab"

A malformed template, a missing argument or a value that does not fit its
type is a runtime error whose message starts with `std.fmt:`. `tryFormat`
and `tryFormatNamed` answer `{ok, value, error}` instead of raising, the
same shape `std.json.tryParse` uses.

The module is plain Oskel over the portable primitive surface (arrays, maps,
strings, `len`, `ord`/`chr`, `str`/`int`/`double`/`type`, `floor`, `panic`,
`for ... in` and the bound methods every engine shares), so it behaves
identically on the development VM, under `oskel build` and on WebAssembly.

## Functions

### `format(template: string, arguments: array): string`

Formats a template with positional arguments; an invalid template raises.

### `fmt(template: string, rest...: any): string`

Formats a template with variadic positional arguments.

### `formatNamed(template: string, values: map): string`

Formats a template with named arguments; an invalid template raises.

### `tryFormat(template: string, arguments: array): map`

Returns `{ok, value, error}` instead of raising on a bad template.

### `tryFormatNamed(template: string, values: map): map`

Returns `{ok, value, error}` for a named template.

