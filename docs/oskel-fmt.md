# `oskel-fmt` — the Oskel formatter

`oskel-fmt` rewrites an Oskel source into one canonical layout. It is available
both as the standalone executable `oskel-fmt` (like `oskelc`, `oskelp` and
`bindgen`) and as `oskel fmt`; both hand their arguments to the same command
line, so they cannot drift. The formatter links no VM.

## Usage

```sh
oskel-fmt -w <file.oskl|dir>...   # rewrite in place
oskel fmt -w <file.oskl|dir>...
oskel-fmt <file.oskl>             # format to standard output, write nothing
oskel fmt <file.oskl>             # the same, through the engine
oskel-fmt -                       # read standard input, write standard output
oskel-fmt --check std/            # every .oskl below std/, recursively
```

**Writing in place is the one mode that needs a flag.** Without `-w` or
`--check` the command is a filter: one file in, the formatted text on standard
output, the file untouched. `oskel-fmt f.oskl > g.oskl`, `oskel-fmt f.oskl |
diff f.oskl -` and `oskel-fmt f.oskl | clang-format`-style pipelines are what a
caller writes by reflex, and the earlier default silently rewrote `f.oskl`
under all three. A directory -- and a list of several files -- needs `-w` or
`--check`, because concatenating a tree onto one stream is never what the
caller meant; both are usage errors (exit `2`) rather than a guess.

A directory argument stands for every `.oskl` file below it, in sorted order.
The walk does not enter `.git`, `.oskel`, `build`, `node_modules` or `target`:
those hold generated or materialised trees, and rewriting a copy the next build
discards is never what a caller wants. A directory with no `.oskl` file is not
an error -- `--check` simply reports nothing -- while a path that does not exist
is one (exit `2`).

| Option | Meaning |
| --- | --- |
| `-w`, `--write` | Rewrite the files in place, and only the ones that change. Mutually exclusive with `--check`. |
| `--check` | Print the files that would change and write nothing. Exit `1` when at least one would change. |
| `-h`, `--help` | Print the usage and stop. |
| `--version` | Print the version and stop. |
| `--` | Treat every following argument as a path. |

Exit codes: `0` success, `1` `--check` found a file that would change, `2`
usage or I/O error, `65` the source does not lex, `74` the rewrite failed.

## What it changes

- Indentation is four spaces per brace level. A `}` is placed at the level of
  its opening `{`.
- A block's braces are deployed: its body never shares the line with the `{`
  and its `}` starts a line of its own, so an empty body is two lines.

  ```oskel
  fn init() {
  }

  fn body(flag: bool): int {
      if (flag) {
          return 1;
      } else {
          return 2;
      }
  }
  ```

  A map literal is an expression, not a body, and keeps the line the author
  wrote: `let empty = {};`, `let one = {a: 1};` and `{k: {}}` stay where they
  are, however they are nested.

  The body of an `enum`, `struct`, `interface` or `trait` is a declaration list
  rather than a statement body: its `,` and `;` end a member, so each member
  starts a line of its own.

  ```oskel
  enum Color {
      RED,
      GREEN
  }

  struct Pair {
      first;
      second;
  }
  ```
- One space around the unambiguous binary operators (`=`, `+`, `-`, `*`, `/`,
  `%`, `==`, `!=`, `<=`, `>=`, `&&`, `||`, `&`, `|`, `^`, `<<`, `>>`, `**`,
  `??`, `=>` and the compound assignments).
- One space after `,` and `;`; none before them.
- No space after `(`, `[`, `.`, `?.`, `@` or a prefix operator; none before
  `)`, `]`, `.`, `?.` or a postfix operator.
- One space after a type/map/`case` colon; none before it.
- Runs of spaces and tabs collapse to one; blank lines collapse to at most one.
- CRLF and lone CR become LF, and the file ends with exactly one newline.
- Comments keep their text. A line comment that shares a line with code keeps
  one space before it; a comment on its own line is indented with the code
  around it. A block comment that starts its own line takes its continuation
  lines with it: they keep their offset from the `/*`, so the `*` gutter stays
  aligned under the new indentation (see below).

## What it preserves, and why

The formatter is **token based**: it uses the compiler's own lexer
(`lexWithTrivia`), re-emits every token from its raw source range, and only
changes the whitespace between tokens. Strings, escapes, `${...}`
interpolations, numeric spellings and the text of a comment therefore survive
byte for byte. The guarantee is testable and tested: `lex(input)` and
`lex(output)` produce the same token types, lexemes and string parts.

The one exception is the indentation a block comment carries: a multi-line
`/* ... */` or `/** ... */` that starts its own line moves with the code, and
its continuation lines shift by the same amount, so

```oskel
    /**
     * The gutter lines up with the opening `/**`.
     */
```

stays aligned when the surrounding block moves. Only that leading offset
moves -- the text after the `*` gutter is never touched, which is what keeps an
indented code sample inside a doc block byte for byte -- and a trailing block
comment, one that shares its first line with code, is left exactly as written.

Three spellings are ambiguous without a parser, so the formatter keeps what
the author wrote instead of guessing:

- **`<` and `>`** are both comparisons and generic delimiters. `f<T>(x)` is a
  generic call; `f < T > (x)` is two comparisons. The formatter preserves the
  spacing around `<`, `>`, `<<` and `>>`, so a generic call stays tight.
- **`?` and `:`** are both the ternary operator and the optional-type suffix
  and its annotation colon. A `?` with a space before it, or followed by an
  expression, is treated as ternary (spaces around it and its `:`); `int?`
  stays tight and `x: int` keeps `x:` tight.
- **A `{` opens a block or a map literal**, and there is no parser to ask. The
  rule reads the two tokens before the brace. A `)` (the header of a `fn`,
  `if`, `while`, `for`, `switch` or `catch`), `else`, `do`, `try`, `defer`,
  `=>`, a return type (`fn f(): int {`), the head of a `class`/`struct`/
  `interface`/`trait`/`enum`/`extends`/`match`, and the `:` of a `case` arm
  inside a `switch` open a block. `=`, `return`, `,`, `(`, `[`, a ternary's `?`
  and a map's own `:` open a literal. A brace neither rule places is left with
  the layout the author wrote, so an unusual construct is preserved instead of
  being reflowed by a guess.

This is deliberately conservative: a formatter that changes how a program
parses is worse than one that leaves a comparison unspaced.

## Idempotence

`oskel-fmt` is idempotent: formatting its own output changes nothing. The C++
test (`tests/format_test.cpp`) asserts it on the fixtures, and
`tests/run_fmt_case.cmake` asserts it through the executable.

The shipped corpus is formatted at the width this page documents, and the
gate below keeps it that way. The one thing the formatter can never fix on its
own is a multi-line string literal: its text is a token, so it is re-emitted
byte for byte and the author owns the indentation inside it.

## The formatting gate

The corpus a contributor edits stays formatted. CTest `oskel.fmt_corpus` runs
`oskel-fmt --check std examples tools benchmarks compiler` from the source root,
so it runs in every job of `cmake-multi-platform.yml` -- Linux, Windows and
macOS -- instead of in one workflow step, and a pull request that leaves a file
unformatted fails the suite. `tools` is the whole directory: every tool written
in Oskel (`oskelp`, `bindgen`, `oskeldoc` and the LSP) is under it,
`benchmarks` is a corpus of ordinary programs as well, and `compiler` is the
self-hosted front end -- a package of Oskel sources like any other.

When it fails, the output names the files; run `oskel fmt -w <file>` (or
`oskel fmt -w std examples tools benchmarks compiler`) and commit the result. Do
not hand-edit whitespace to satisfy it.

`.gitattributes` pins `*.oskl` to `eol=lf`. `--check` compares bytes, and a
checkout that materialises CRLF would report every file as unformatted -- a
false failure on the Windows runner that says nothing about the source.

## Tests

- `tests/format_test.cpp` (CTest `format_test`): exact layout, indentation
  (four spaces per level), idempotence, token preservation, comments (including
  a block comment's continuation lines moving with the code), shebang, CRLF,
  generic calls, ternaries, optional types and the lexer error path.
- `tests/run_fmt_case.cmake` (CTest `oskel.fmt_cli`): `--check` exits `1` on a
  messy file, the same file without `-w` prints the expected text and is left
  byte for byte alone, `-w` rewrites it to `tests/fmt/expected.oskl`,
  `--check` then exits `0`, and a second `-w` run is a no-op. The refusals are
  pinned too: `-w --check` and `-w -` are exit `2`, and a directory without a
  flag is exit `2` with the reason. It also drives a fixture tree: a nested
  file is found, a `build/` directory is skipped, an empty directory exits `0`
  and a missing path exits `2` with a message instead of aborting. `oskel fmt`
  runs the same contract, so the two entry points cannot drift.
- `oskel.fmt_corpus` is the gate described above.
