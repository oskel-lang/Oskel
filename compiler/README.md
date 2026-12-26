# oskelc, written in Oskel

The compiler's rewrite in Oskel (PHASE 17 of `docs/tooling-migration.md`), one
component at a time. It is a package of its own: `src/oskelc/` holds the modules
and `tests/` the suite `oskelp test` runs. `docs/selfhost.md` is the design
note -- the seam, the gate, the corpus and the cost.

Today it owns the **lexer** and the `--dump-tokens` query. The parser, the
checker and the bytecode compiler are still C++; `oskelc` keeps answering from
those until their replacement passes its own gate, and the C++ lexer stays where
it is until the parser stops being C++.

## Running it from the VM (development only)

```sh
OSKEL_MODULE_ROOT=compiler/src oskel compiler/src/oskelc/main.oskl \
    --dump-tokens tests/01_basics.oskl
```

`$OSKEL_MODULE_ROOT` names this package's `src/`, and it is set per command: an
exported variable leaks into every later module test and makes them fail with a
missing module. From inside the directory `oskelp` sets it, so the same run is
`oskelp run -- --dump-tokens ../tests/01_basics.oskl`.

There is no image yet. The tool is a native image only once it can compile
itself (17.5); until then it is a program the engine runs, which is also why the
corpus gate costs a few minutes of interpreted time.

## The gate

```sh
ctest -R 'selfhost_' --parallel 8
```

- `selfhost_lexer_parity.1..8` -- the token dump over every `.oskl` file in the
  tree, compared with `oskelc --dump-tokens` byte for byte.
- `selfhost_token_kinds` -- the kind and keyword vocabulary, read out of
  `src/frontend/lexer.h`/`lexer.cpp` and out of `src/oskelc/token.oskl`.
- `selfhost_lexer_unit` -- `tests/lexer.oskl`, one case per rule.

## The modules

| Module | Contents |
| --- | --- |
| `src/oskelc/main.oskl` | The entry point: the command line and the file loop. |
| `src/oskelc/token.oskl` | The token model, `kTokenKinds`, `kKeywords`, `tokenKind`. |
| `src/oskelc/source.oskl` | The source text and the cursor: `peek`, `advance`, `slice`, line and column, UTF-8 helpers, newline folding. |
| `src/oskelc/lexer.oskl` | The lexer: trivia and doc comments, numbers, strings and interpolation, identifiers, the operator table. |
| `src/oskelc/dump.oskl` | The canonical `--dump-tokens` text, escaped per byte. |
