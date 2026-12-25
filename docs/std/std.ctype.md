# std.ctype

Standard library: ASCII character classification.

Imported as `import std.ctype;` (qualified: `std.ctype.isAsciiDigit`),
`import std.ctype.*;` (unqualified: `isAsciiDigit`), `import std.ctype as
ctype;` or `import { isAsciiDigit } from std.ctype;`.

This is the ASCII half of C's `<ctype.h>`, not a port of it. C classifies
according to the current locale; Oskel has none, so every predicate here
answers for the ASCII range only -- which the `Ascii` in the name states, so
a caller never has to guess whether `isAlpha` means "a letter" or "a byte in
`A-Z`/`a-z`". A code point outside ASCII is `false` from every predicate, and
a character is not "alpha" because some locale says so.

A character is a one-code-point `string`, the unit `s[i]` and `for c in s`
produce and `ord` reads. A string of any other length answers `false` (and
`-1` from `hexValue`) instead of comparing as text: the two comparisons the
callers used to write by hand (`c >= "0" && c <= "9"`) accept a two-character
string, because `"1x"` sorts between `"0"` and `"9"`.

Case mapping is deliberately absent. The `upper`/`lower` string methods apply
the Unicode simple mapping, and a free function folding case over `ord`/`chr`
would be ASCII-only and disagree with them (`std.strings` records the same
decision).

Whitespace is not one set, and this module does not pretend it is:

| Set | Characters | C counterpart |
| --- | --- | --- |
| `isAsciiSpace` | space, `\t`, `\n`, `\v`, `\f`, `\r` | `isspace` |
| `isAsciiBlank` | space, `\t` | `isblank` |
| `isTokenChar` | the RFC 9110 `tchar` set | none |

A format that defines its own set keeps it: JSON (RFC 8259) and XML accept
exactly space, `\t`, `\n` and `\r`, so a reader that called `isAsciiSpace`
would accept a `\v` or `\f` the grammar forbids. `std.json`, `std.xml` and
`std.io.text` therefore compare their four characters inline, and this module
owns the C-compatible predicates plus the RFC 9110 token set.

The module is plain Oskel over the portable primitive surface (`len`, `ord`,
integer arithmetic and `==`), so it behaves identically on the development
VM, under `oskel build` and on WebAssembly.

## Functions

### `isAsciiDigit(c: string): bool`

True when `c` is an ASCII decimal digit.

### `isAsciiUpper(c: string): bool`

True when `c` is an ASCII uppercase letter.

### `isAsciiLower(c: string): bool`

True when `c` is an ASCII lowercase letter.

### `isAsciiAlpha(c: string): bool`

True when `c` is an ASCII letter, in either case.

### `isAsciiAlphaNum(c: string): bool`

True when `c` is an ASCII letter or digit.

### `isAsciiHexDigit(c: string): bool`

True when `c` is an ASCII hexadecimal digit.

### `isAsciiSpace(c: string): bool`

True when `c` is an ASCII whitespace character, the C `isspace` set.

### `isAsciiBlank(c: string): bool`

True when `c` is an ASCII space or tab, the C `isblank` set.

### `isTokenChar(c: string): bool`

True when `c` may appear in an HTTP token (RFC 9110 `tchar`).

### `hexValueOf(code: int): int`

Returns the value of hexadecimal digit `code`, an `ord` value, or `-1`.

### `hexValue(c: string): int`

Returns the value of hexadecimal digit `c`, or `-1` when it is not one.

