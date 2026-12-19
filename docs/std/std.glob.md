# std.glob

Standard library: glob patterns.

Imported as `import std.glob;` (qualified: `std.glob.matches`),
`import std.glob.*;` (unqualified: `matches`), `import std.glob as g;` or
`import { matches, filter } from std.glob;`.

A pattern is compiled to an ordinary map, so the engine needs no runtime
type, opcode or builtin and the VM, `oskel build` and WebAssembly agree by
construction. `compile` builds it once; `matches`, `filter` and `hasMatch`
accept either a compiled glob or a pattern string, so a loop that tests many
paths compiles once. `tryCompile` and `isValid` report a malformed pattern as
a value instead of aborting.

The syntax is the shell's, with one rule that belongs to paths: a pattern is
matched against the whole path, segment by segment.

  literal   a  é  \*  \\
  *         any run of characters inside one segment (never '/')
  ?         exactly one character inside one segment
  [abc]     a character class; [!abc] or [^abc] negates it, [a-z] ranges
  {a,b}     alternation, nestable, with empty alternatives
  **        as a whole segment: zero or more segments

`**` is a whole segment, never part of one: `a/**/b` matches `a/b` and
`a/x/y/b`, while `a**b` is the same pattern as `a*b`. A trailing slash
matters (`a/` requires the path to end with one) and a pattern that starts
with `/` matches only an absolute path.

The matcher is a text matcher, not a directory walker: it touches no file
system, so it is portable everywhere and `*` also matches a leading dot,
unlike a shell's hidden-file rule. `/` is the only separator and also the
one character a class cannot contain; normalize a Windows path with
`path.replace("\\", "/")` before matching it.

A malformed pattern raises `std.glob: <reason>`. The module is plain Oskel
over strings, arrays, maps and integer arithmetic.

## Functions

### `compile(pattern: any): map`

Compiles a shell glob (`*`, `?`, `[abc]`, `**`) into a matcher.

### `tryCompile(pattern: any): map`

Returns `{ok, value, error}` instead of raising on a malformed glob.

### `isValid(pattern: any): bool`

True when `pattern` is a well-formed glob.

### `matches(pattern: any, path: any): bool`

True when `path` matches `pattern`.

### `filter(pattern: any, paths: any): array`

Returns the paths that match `pattern`.

### `hasMatch(pattern: any, paths: any): bool`

True when at least one path matches `pattern`.

### `isPattern(text: any): bool`

True when `text` contains a glob metacharacter.

### `escape(text: any): string`

Escapes the glob metacharacters in `text`.

