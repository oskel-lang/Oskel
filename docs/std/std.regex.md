# std.regex

Standard library: regular expressions.

Imported as `import std.regex;` (qualified: `std.regex.find`),
`import std.regex.*;` (unqualified: `find`), `import std.regex as re;` or
`import { compile, findAll } from std.regex;`.

A pattern is compiled to an ordinary map, so the engine needs no runtime
type, opcode or builtin. `compile`/`compileWith` build it once and the
operations accept either a compiled regex or a pattern string. `tryCompile`
and `isValid` report a malformed pattern as a value instead of aborting.

The syntax is the portable core of the common regular-expression dialects:

  literal       a  é  \.  \\  \n  \t  \r  \f  \v  \xHH  \uHHHH
  any           .
  class         [abc]  [^abc]  [a-z]  [\d_]  []-]
  escapes       \d \D \w \W \s \S
  anchors       ^  $  \A  \z  \Z
  boundaries    \b  \B
  groups        (abc)  (?:abc)  (?<name>abc)  (?P<name>abc)
  backreference \1  \k<name>
  alternation   a|b
  quantifiers   *  +  ?  {n}  {n,}  {n,m}  and a trailing ? for lazy

`.` matches one code point except `\n` and `\r`; the `s` flag makes it
match those too. `^`/`$` match the whole text, or a line boundary with the
`m` flag. `\w` is ASCII `[A-Za-z0-9_]`, `\s` is the ASCII whitespace set
and `\d` is `[0-9]`, like the rest of the string helpers. The `i` flag
compares literals and class ranges with the Unicode simple case mapping.

Lookaround (`(?=...)`, `(?!...)`, `(?<=...)`, `(?<!...)`) and inline flag
groups (`(?i)`) are not part of the syntax; pass the flags to `compileWith`.

A match is a map `{text, start, end, groups, named}`. `groups` holds one
entry per capturing group in opening-parenthesis order and `named` maps a
named group to its entry; an unmatched group is `nil`. A replacement
expands `$0` (the whole match), `$1`..`$9`, `${name}` and `$$`.

The module is plain Oskel over strings, arrays, maps, closures and integer
arithmetic, so the development VM, `oskel build` and WebAssembly agree.

## Functions

### `compileWith(pattern: any, flags: any): map`

Compiles `pattern` with the `flags` string (`i`, `m`, `s`, `x`).

### `compile(pattern: any): map`

Compiles `pattern` with no flags.

### `tryCompileWith(pattern: any, flags: any): map`

Returns `{ok, value, error}` instead of raising on a malformed pattern.

### `tryCompile(pattern: any): map`

Returns `{ok, value, error}` instead of raising on a malformed pattern.

### `isValidWith(pattern: any, flags: any): bool`

True when `pattern` compiles with `flags`.

### `isValid(pattern: any): bool`

True when `pattern` compiles.

### `test(pattern: any, text: any): bool`

True when the pattern matches anywhere in `text`.

### `search(pattern: any, text: any): any`

Returns the first match anywhere in `text`, or `nil`.

### `find(pattern: any, text: any): any`

Returns the first match anywhere in `text`, or `nil`.

### `matches(pattern: any, text: any): any`

Returns the first match at the start of `text`, or `nil`.

### `fullMatch(pattern: any, text: any): any`

Returns the match that covers all of `text`, or `nil`.

### `findAll(pattern: any, text: any): array`

Returns every non-overlapping match in `text`.

### `replace(pattern: any, text: any, replacement: any): string`

Replaces the first match anywhere in `text`.

### `replaceAll(pattern: any, text: any, replacement: any): string`

Replaces every non-overlapping match.

### `split(pattern: any, text: any): array`

Splits `text` on every match of the pattern.

### `escape(text: any): string`

Escapes the regular-expression metacharacters in `text`.

