# std.shlex

Standard library: shell-like lexical splitting and quoting.

Imported as `import std.shlex;` (qualified: `std.shlex.split`),
`import std.shlex.*;` (unqualified: `split`), `import std.shlex as sh;`
or `import { split, quote, join } from std.shlex;`.

  import std.shlex as sh;
  sh.split("cp 'my file.txt' \"out dir\"")  // ["cp", "my file.txt", "out dir"]
  sh.quote("it's fine")                    // "'it'\\''s fine'"
  sh.join(["a b", "c"])                    // "'a b' c"

`split(text, comments?, posix?)` understands whitespace, single and double
quotes, backslash escapes and optional `#` comments to end of line (when
`comments` is true). Unmatched quotes raise a panic naming the problem.
`quote` uses POSIX single-quote escaping, `quoteIfNeeded` quotes only when
the word contains a shell metacharacter and `join` quotes and joins a word
array with a single space.

The module is pure Oskel over string indexing, `len`, arrays and `replace`,
so the VM, the AOT binary and WebAssembly agree by construction.

## Functions

### `split(text: string, rest...: any): array`

Split `text` into shell words, honouring quotes and backslash escapes.
When `comments` is true a `#` at the start of a word begins a comment that
runs to the next newline. Returns an array of words.

### `quote(s: string): string`

Quote `s` for POSIX shells; safe words stay bare, others use single quotes.

### `quoteIfNeeded(s: string): string`

Alias of `quote`: quoting is already conditional on shell-safe characters.

### `join(words: array): string`

Quote every word with `quoteIfNeeded` and join them with a space.

