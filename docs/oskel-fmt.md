# `oskel-fmt` — the Oskel formatter

`oskel-fmt` rewrites an Oskel source into one canonical layout. It is available
both as the standalone executable `oskel-fmt` (like `oskelc`, `oskelp` and
`bindgen`) and as `oskel fmt`; both hand their arguments to the same command
line, so they cannot drift. The formatter links no VM.

## Usage

```sh
oskel-fmt [--check] <file.oskl|dir>...
oskel fmt [--check] <file.oskl|dir>...
oskel-fmt -                 # read standard input, write standard output
oskel fmt -                 # the same, through the engine
oskel-fmt --check std/      # every .oskl below std/, recursively
```

A directory argument stands for every `.oskl` file below it, in sorted order.
The walk does not enter `.git`, `.oskel`, `build`, `node_modules` or `target`:
those hold generated or materialised trees, and rewriting a copy the next build
discards is never what a caller wants. A directory with no `.oskl` file is not
an error -- `--check` simply reports nothing -- while a path that does not exist
is one (exit `2`).

| Option | Meaning |
| --- | --- |
| `--check` | Print the files that would change and write nothing. Exit `1` when at least one would change. |
| `-h`, `--help` | Print the usage and stop. |
| `--version` | Print the version and stop. |
| `--` | Treat every following argument as a path. |

Exit codes: `0` success, `1` `--check` found a file that would change, `2`
usage or I/O error, `65` the source does not lex, `74` the rewrite failed.

## What it changes

- Indentation is two spaces per brace level. A `}` is placed at the level of
  its opening `{`.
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
  around it.

## What it preserves, and why

The formatter is **token based**: it uses the compiler's own lexer
(`lexWithTrivia`), re-emits every token from its raw source range, and only
changes the whitespace between tokens. Strings, escapes, `${...}`
interpolations, numeric spellings and comments therefore survive byte for byte.
The guarantee is testable and tested: `lex(input)` and `lex(output)` produce
the same token types, lexemes and string parts.

Three spellings are ambiguous without a parser, so the formatter keeps the
author's spacing instead of guessing:

- **`<` and `>`** are both comparisons and generic delimiters. `f<T>(x)` is a
  generic call; `f < T > (x)` is two comparisons. The formatter preserves the
  spacing around `<`, `>`, `<<` and `>>`, so a generic call stays tight.
- **`?` and `:`** are both the ternary operator and the optional-type suffix
  and its annotation colon. A `?` with a space before it, or followed by an
  expression, is treated as ternary (spaces around it and its `:`); `int?`
  stays tight and `x: int` keeps `x:` tight.
- **Inline `{` and `}`** distinguish a map literal (`{a: 1}`) from a block
  (`{ return 0; }`). The formatter preserves whether the author wrote a space
  just inside the braces.

This is deliberately conservative: a formatter that changes how a program
parses is worse than one that leaves a comparison unspaced.

## Idempotence

`oskel-fmt` is idempotent: formatting its own output changes nothing. The C++
test (`tests/format_test.cpp`) asserts it on the fixtures, and
`tests/run_fmt_case.cmake` asserts it through the executable.

The whole tree is not reformatted yet. Running `oskel-fmt --check` over
`std/`, `examples/`, `tests/*.oskl` and `tools/oskelp/src/` is the gate that
item 20 #17 of `docs/BACKLOG.md` describes; the core landed first so that gate
can be added without a second formatter.

## The formatting gate

The corpus a contributor edits stays formatted. CTest `oskel.fmt_corpus` runs
`oskel-fmt --check std examples tools/oskelp/src` from the source root, so it
runs in every job of `cmake-multi-platform.yml` -- Linux, Windows and macOS --
instead of in one workflow step, and a pull request that leaves a file
unformatted fails the suite.

When it fails, the output names the files; run `oskel fmt <file>` (or
`oskel fmt std examples tools/oskelp/src`) and commit the result. Do not
hand-edit whitespace to satisfy it.

`.gitattributes` pins `*.oskl` to `eol=lf`. `--check` compares bytes, and a
checkout that materialises CRLF would report every file as unformatted -- a
false failure on the Windows runner that says nothing about the source.

## Tests

- `tests/format_test.cpp` (CTest `format_test`): exact layout, indentation,
  idempotence, token preservation, comments, shebang, CRLF, generic calls,
  ternaries, optional types and the lexer error path.
- `tests/run_fmt_case.cmake` (CTest `oskel.fmt_cli`): `--check` exits `1` on a
  messy file, the rewrite matches `tests/fmt/expected.oskl`, `--check` then
  exits `0`, and a second run is a no-op. It also drives a fixture tree: a
  nested file is found, a `build/` directory is skipped, an empty directory
  exits `0` and a missing path exits `2` with a message instead of aborting.
- `oskel.fmt_corpus` is the gate described above.
