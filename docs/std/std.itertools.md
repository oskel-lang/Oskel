# std.itertools

Standard library: iterator-building blocks over arrays.

Imported as `import std.itertools;` (qualified: `std.itertools.product`),
`import std.itertools.*;` (unqualified: `product`), `import std.itertools as it;`
or `import { chain, accumulate } from std.itertools;`.

Oskel has no lazy generators: each function answers a materialised array (or
an array of arrays for grouped/combinatorial results), so the functions can
be used identically on the VM, the AOT binary and WebAssembly. For a lazy
pull-based cursor see `std.iter`.

  import std.itertools as it;
  it.chain([1, 2], [3])            // [1, 2, 3]
  it.pairwise([1, 2, 3])           // [[1, 2], [2, 3]]
  it.accumulate([1, 2, 3], (a, b) => a * b)  // [1, 2, 6]
  it.combinations([1, 2, 3], 2)    // [[1, 2], [1, 3], [2, 3]]
  it.groupby(["a", "a", "b"])      // [["a", ["a", "a"]], ["b", ["b"]]]

The functions are pure Oskel over indexing, `for ... in`, `len` and slices,
so all three engines agree by construction.

## Functions

### `chain(first: array, rest...: array): array`

Concatenate one or more arrays into a new array.

### `chainFromIterables(xs: array): array`

Concatenate an array of arrays into a new array.

### `product(a: array, b: array): array`

Cartesian product of two arrays, in row-major order.

### `productAll(sets: array): array`

Cartesian product of an array of arrays; empty answers `[[]]`, like Python.

### `permutations(xs: array, r: int): array`

`r`-length ordered selections from `xs` (subscripts, like Python's permutations).

### `combinations(xs: array, r: int): array`

`r`-length unordered selections from `xs`, in input order.

### `combinationsWithReplacement(xs: array, r: int): array`

`r`-length selections from `xs` allowing repeated positions.

### `accumulate(xs: array, rest...: any): array`

Prefix reductions: `[f(acc, x), ...]`, starting with `xs[0]` unless `initial` is given.

### `pairwise(xs: array): array`

Consecutive overlapping pairs of `xs`.

### `slidingWindow(xs: array, size: int): array`

Fixed-size consecutive windows; the last window is dropped when incomplete.

### `batched(xs: array, size: int, rest...: any): array`

Fixed-size batches; a final short batch is padded with `fill` when given.

### `compress(data: array, selectors: array): array`

Keep items of `data` whose matching `selectors` entry is truthy.

### `filterfalse(pred: function, xs: array): array`

Keep items of `xs` for which `pred` is false.

### `islice(xs: array, start: int, rest...: any): array`

Slice `xs` by index with `start`, optional `stop` and `step`, like `islice`.

### `starmap(xs: array, f: function): array`

Apply `f` to each element pair/array of `xs`, like `starmap` for 1..3 fields.

### `repeat(value: any, n: int): array`

Repeat `value` exactly `n` times.

### `cycleN(xs: array, n: int): array`

Repeat `xs` enough times to produce at least `n` items, then truncate to `n`.

### `groupby(xs: array, rest...: any): array`

Group consecutive items of `xs` by `key(item)`; answers `[[key, group], ...]`.

