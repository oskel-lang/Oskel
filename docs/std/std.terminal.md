# std.terminal

Standard library: ANSI terminal styling.

Imported as `import std.terminal;` (qualified: `std.terminal.style`),
`import std.terminal.*;` (unqualified: `style`), `import std.terminal as t;`
or `import { style, red } from std.terminal;`.

  print(style("ok", "green", "bold"));
  print(red("error") + " " + underline("detail"));
  print(hyperlink("docs", "https://example.com"));

The module emits SGR (Select Graphic Rendition) and OSC 8 sequences; it does
not decide whether the output is a terminal, because the engine has no
`isatty`. The caller can disable styling by not calling it, or strip the
sequences with `strip` before writing to a file. `visibleLength` measures
the text without the sequences.

Color names are `black`, `red`, `green`, `yellow`, `blue`, `magenta`,
`cyan`, `white`, `gray`, the `bright*` forms, and `bg*`/`bgBright*` for the
background. Style names are `bold`, `dim`, `italic`, `underline`, `blink`,
`reverse`, `hidden` and `strike`. `rgb`/`bgRgb` take three 0..255 channels.

The module is plain Oskel over strings and integer arithmetic, so it behaves
identically on the development VM, under `oskel build` and on WebAssembly.

## Functions

### `code(name: any): string`

Returns the ANSI escape for a named style or colour.

### `fg(name: any): string`

Returns the ANSI foreground colour escape for `name`.

### `bg(name: any): string`

Returns the ANSI background colour escape for `name`.

### `rgb(red: int, green: int, blue: int): string`

Returns a 24-bit foreground colour escape.

### `bgRgb(red: int, green: int, blue: int): string`

Returns a 24-bit background colour escape.

### `reset(): string`

Returns the escape that resets every attribute.

### `style(text: any, rest...: any): string`

Wraps `text` in the given ANSI styles and a reset.

### `red(text: any): string`

Wraps `text` in red.

### `green(text: any): string`

Wraps `text` in green.

### `yellow(text: any): string`

Wraps `text` in yellow.

### `blue(text: any): string`

Wraps `text` in blue.

### `bold(text: any): string`

Wraps `text` in bold.

### `underline(text: any): string`

Wraps `text` in underline.

### `hyperlink(text: any, url: any): string`

Wraps `text` in an OSC 8 hyperlink to `url`.

### `strip(text: any): string`

Removes every ANSI escape from `text`.

### `visibleLength(text: any): int`

Returns the length of `text` after removing ANSI escapes.

