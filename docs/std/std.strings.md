# std.strings

Standard library: text helpers.

Imported as `import std.strings;` (qualified: `std.strings.truncate`),
`import std.strings.*;` (unqualified: `truncate`), `import std.strings as t;`
or `import { truncate, words } from std.strings;`.

The string methods (`s.upper()`, `s.split()`, `s.padStart()`, ...) cover the
common per-string operations; this module adds the free-function helpers they
do not express, so the operations compose with the collection helpers:

  map(lines, l => truncate(l, 40, "..."))

Case mapping stays with the `upper`/`lower` methods, which apply the Unicode
simple mapping; a free function that folded case over `ord`/`chr` would be
ASCII-only and would disagree with them.

A string is indexed by code point (`s[i]` is one character, `s[a:b]` is a
slice), and every length here is a code-point count, so a multi-byte
character counts as one. The module is written over the portable primitive
surface (indexing, slicing, `len`, `for ... in`, closures, `panic`), so it
behaves identically on the development VM, under `oskel build` and on
WebAssembly.

The whitespace family is the Unicode White_Space property, the one `trim()`
and the no-separator `split()` use: ASCII space, tab, newline, carriage
return, vertical tab and form feed, plus the no-break space, the ogham space
mark, the en quad through hair space run, the line and paragraph
separators, the narrow no-break space, the medium mathematical space and the
ideographic space.

## Functions

### `words(s: string): array`

Splits `s` on whitespace runs, dropping empty parts.

### `isBlank(s: string): bool`

True when `s` is empty or contains only whitespace.

### `countOf(s: string, needle: string): int`

Returns how many times `needle` occurs in `s` (non-overlapping).

### `indexOfAll(s: string, needle: string): array`

Returns every start index of `needle` in `s`, in order.

### `containsAll(s: string, needles: array): bool`

True when every string in `needles` occurs in `s`.

### `containsAny(s: string, needles: array): bool`

True when at least one string in `needles` occurs in `s`.

### `padBoth(s: string, width: int, fill: string): string`

Pads `s` on both sides with `fill` until it is `width` characters wide.

### `truncate(s: string, width: int, ellipsis: string): string`

Cuts `s` to `width` characters, appending `ellipsis` when it was longer.

### `stripPrefix(s: string, prefix: string): string`

Removes `prefix` from the start of `s` when present.

### `stripSuffix(s: string, suffix: string): string`

Removes `suffix` from the end of `s` when present.

### `capitalize(s: string): string`

Upper-cases the first character and leaves the rest alone.

### `title(s: string): string`

Upper-cases the first letter of every word.

### `commonPrefix(a: string, b: string): string`

Returns the longest common prefix of `a` and `b`.

### `commonSuffix(a: string, b: string): string`

Returns the longest common suffix of `a` and `b`.

### `trimChars(s: string, chars: string): string`

Trims any character of `chars` from both ends of `s`.

### `trimStartChars(s: string, chars: string): string`

Trims any character of `chars` from the start of `s`.

### `trimEndChars(s: string, chars: string): string`

Trims any character of `chars` from the end of `s`.

