# std.difflib

Standard library: sequence comparison and unified diffs.

Imported as `import std.difflib;` (qualified: `std.difflib.ratio`),
`import std.difflib.*;` (unqualified: `ratio`), `import std.difflib as dl;`
or `import { ratio, unifiedDiff } from std.difflib;`.

Sequences are ordinary arrays; pass `text.split("")` to compare strings by
Unicode code point, or `text.split("\n")` to compare lines.

  import std.difflib as dl;
  dl.ratio("abcd".split(""), "abxd".split(""))  // 0.75
  dl.opCodes([1, 2, 3], [1, 4, 3])
  // [["equal", 0, 1, 0, 1], ["replace", 1, 2, 1, 2], ["equal", 2, 3, 2, 3]]
  dl.unifiedDiff(["a\n", "b\n"], ["a\n", "c\n"], "old", "new")

`matchingBlocks` uses the same recursive longest-contiguous-match strategy
as Python's `SequenceMatcher`, and `unifiedDiff` formats the resulting edit
opcodes with a configurable number of context lines. Every function is pure
Oskel over arrays, maps and `str`, so VM, AOT and WebAssembly agree.

## Functions

### `matchingBlocks(a: array, b: array): array`

Matching blocks of `a` and `b`, as `[i, j, size]` arrays ending with a sentinel.

### `realQuickRatio(a: array, b: array): double`

Upper bound on `ratio`, `2 * min(len(a), len(b)) / (len(a) + len(b))`.

### `quickRatio(a: array, b: array): double`

A faster ratio from multiset overlap of `str(item)` spellings.

### `ratio(a: array, b: array): double`

Similarity of two sequences, `2 * M / (len(a) + len(b))` in `[0.0, 1.0]`.

### `opCodes(a: array, b: array): array`

Edit opcodes `[tag, i1, i2, j1, j2]` with tags `equal`, `replace`, `delete`, `insert`.

### `unifiedDiff(a: array, b: array, rest...: any): array`

Unified diff lines for `a` and `b`; optional context `n` (default 3) and file labels.

### `getCloseMatches(word: string, possibilities: array, rest...: any): array`

The `n` closest entries of `possibilities` to `word` with `ratio >= cutoff`.

