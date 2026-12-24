# std.iter

Standard library: lazy iterators.

Imported as `import std.iter;` (qualified: `std.iter.iter`),
`import std.iter.*;` (unqualified: `iter`), `import std.iter as it;` or
`import { iter, Iterator } from std.iter;`.

An `Iterator` produces values one at a time. A stage (`map`, `filter`,
`take`, ...) builds a new iterator that pulls from its upstream on demand,
so a chain reads its source once and never materialises the intermediate
arrays:

  iter([1, 2, 3, 4]).map(x => x * x).filter(x => x % 2 == 0).toArray()
  // [4, 16]

`iter(source)` accepts an array, a string (its code points), a map (its
keys), an `int` (`n` is `0..n`) or a range. A range is materialised through
`toArray()` because the range value exposes no bounds, and a string is
materialised into code points once; every other source is walked in place.

`fromFn(nextFn)` wraps a function that answers `{done, value}` and is how an
infinite or generated sequence is written:

  let naturals = countFrom(0, 1);
  let squares = naturals.map(x => x * x).take(5).toArray();  // [0, 1, 4, 9, 16]

An iterator is **single-use**: the terminal methods (`toArray`, `fold`,
`count`, `sum`, `any`, `all`, `none`, `find`, `first`, `last`, `forEach`,
`join`, `reduce`, `min`, `max`, `toMap`) consume it, and a second pass over
the same object answers whatever the source has left. Build a fresh chain
for a second pass.

The module is plain Oskel over arrays, maps, strings, closures and the
portable primitive surface, so it behaves identically on the development
VM, under `oskel build` and on WebAssembly.

## Classes

### `Iterator`

A lazy sequence of values.

**Methods**

#### `init(nextFn: function): void`

Wraps a function that answers `{done, value}`.

#### `next(): map`

Returns the next `{done, value}` step.

#### `map(f: function): Iterator`

Returns an iterator that applies `f` to every value.

#### `filter(f: function): Iterator`

Returns an iterator over the values for which `f` is true.

#### `reject(f: function): Iterator`

Returns an iterator over the values for which `f` is false.

#### `take(n: int): Iterator`

Returns an iterator over at most the first `n` values.

#### `drop(n: int): Iterator`

Returns an iterator that skips the first `n` values.

#### `takeWhile(f: function): Iterator`

Returns an iterator over the leading values for which `f` is true.

#### `dropWhile(f: function): Iterator`

Returns an iterator that skips values while `f` is true.

#### `enumerate(): Iterator`

Returns an iterator of `{index, value}` maps.

#### `zip(other: Iterator): Iterator`

Returns an iterator of `[left, right]` pairs, ending with the shorter.

#### `chain(other: Iterator): Iterator`

Returns an iterator over this sequence and then `other`.

#### `flatMap(f: function): Iterator`

Returns an iterator over the arrays `f` answers for every value.

#### `chunk(size: int): Iterator`

Returns an iterator of arrays of at most `size` values.

#### `toArray(): array`

Consumes the iterator into an array.

#### `fold(init: any, f: function): any`

Folds every value with `f(accumulator, value)`, starting at `init`.

#### `reduce(f: function): any`

Folds with the first value as the initial accumulator; nil when empty.

#### `count(): int`

Returns the number of remaining values.

#### `sum(): any`

Returns the sum of the remaining values (`0` when empty).

#### `any(f: function): bool`

True when `f` is true for at least one remaining value.

#### `all(f: function): bool`

True when `f` is true for every remaining value.

#### `none(f: function): bool`

True when `f` is false for every remaining value.

#### `find(f: function): any`

Returns the first value for which `f` is true, or nil.

#### `first(): any`

Returns the first remaining value, or nil.

#### `firstOr(fallback: any): any`

Returns the first remaining value, or `fallback` when empty.

#### `last(): any`

Returns the last remaining value, or nil.

#### `forEach(f: function): void`

Calls `f` on every remaining value and returns nothing.

#### `join(separator: string): string`

Joins every remaining value with `separator`, rendering it with `str`.

#### `min(): any`

Returns the smallest remaining value, or nil when empty.

#### `max(): any`

Returns the largest remaining value, or nil when empty.

#### `toMap(): map`

Consumes `[key, value]` pairs into a map.

## Functions

### `iter(source: any): Iterator`

Returns a lazy iterator over `source`.

### `fromFn(nextFn: function): Iterator`

Returns an iterator driven by `nextFn`.

### `empty(): Iterator`

Returns an empty iterator.

### `repeat(value: any): Iterator`

Returns an iterator that repeats `value`.

### `countFrom(start: int, step: int): Iterator`

Returns `start`, `start + step`, ... forever.

### `cycle(xs: array): Iterator`

Returns the values of `xs` over and over.

### `between(start: int, end: int, step: int): Iterator`

Returns a lazy integer range.

