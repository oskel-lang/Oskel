# std.collections

Standard library: array helpers and collection classes.

Imported as `import std.collections;` (qualified: `std.collections.map`),
`import std.collections.*;` (unqualified: `map`), `import std.collections as c;`
or `import { map, filter } from std.collections;`.

The **functional helpers** (`map`, `filter`, `sort`, ...) are the same
operations as the array methods, provided as ordinary functions over the
portable primitive surface, so they compose with the other free functions
and work on every backend.

The **collection classes** live in their own PascalCase modules, so each is
imported directly and binds the class itself (docs/language.md §18.6):

  import std.collections.Stack;
  import std.collections.LinkedStack;
  import std.collections.Queue;
  import std.collections.LinkedQueue;
  import std.collections.Deque;
  import std.collections.ArrayDeque;
  import std.collections.ArrayList;
  import std.collections.Set;
  import std.collections.HashSet;
  import std.collections.LinkedHashSet;
  import std.collections.Bag;
  import std.collections.Multiset;
  import std.collections.PriorityQueue;
  import std.collections.LruCache;
  import std.collections.RingBuffer;
  import std.collections.LinkedList;
  import std.collections.SortedSet;
  import std.collections.TreeSet;
  import std.collections.SkipListSet;
  import std.collections.HashMap;
  import std.collections.LinkedHashMap;
  import std.collections.SortedMap;
  import std.collections.TreeMap;
  import std.collections.SkipListMap;
  import std.collections.SortedBag;
  import std.collections.TreeBag;
  import std.collections.TreeMultiSet;
  import std.collections.SortedMultiSet;
  import std.collections.MultiMap;
  import std.collections.TreeMultiMap;
  import std.collections.Bimap;
  import std.collections.Table;
  import std.collections.Trie;
  import std.collections.TrieSet;
  import std.collections.TrieMap;
  import std.collections.UnionFind;
  import std.collections.BitSet;
  import std.collections.Graph;
  import std.collections.Digraph;

The ordered classes implement the compile-time contracts in
`std.collections.contracts` (`NavigableSet` and `NavigableMap`). Import that
module to name a contract in an annotation; the contracts have no runtime
table entry and add no bytecode.

The thread-safe classes live in `std.collections.concurrent` instead,
because importing them pulls in `std.thread` and therefore a hosted engine.

The facade re-exports them, so `import std.collections;` also exposes
`std.collections.Stack(...)` and `import std.collections.*;` exposes
`Stack(...)`. The facade binding is the constructor value; only the direct
class-module import makes the class name a valid type annotation
(`let s: Stack = Stack();`).

The functional helpers are pure Oskel over the portable primitive surface
(indexing, slicing, `len`, `str`, `for ... in`, closures, `@MustUse`) and
deliberately avoid the methods and `pcall`/`error`, so they stay portable to
every backend. The classes add `panic` for a read from an empty collection,
which every backend seeds.

Every helper returns a **new** array or map and never mutates its input, so
a caller can keep the original and chain freely. The classes are stateful by
design: a mutating method changes the instance and returns it for chaining,
and `toArray()` always returns a copy.

A `groupBy`/`countBy`/`uniqueBy`/`*By` key is compared and grouped through
`str`, because map keys must be strings (`docs/language.md` §10); `2` and
`"2"` therefore land in the same bucket, which is the useful default for a
grouping key. The stateful `Set`, `Bag` and `LruCache` are different: they
index with a private type-tagged key, so `1` and `"1"` are distinct. Only
scalar keys are accepted there; a container or class instance raises a
runtime error.

## Functions

### `map(xs: array, f: function): array`

Returns a new array with `f` applied to each element.

### `flatMap(xs: array, f: function): array`

Applies `f` to each element and concatenates the arrays it returns.

### `filter(xs: array, f: function): array`

Returns the elements for which `f` is true.

### `each(xs: array, f: function): array`

Runs `f` on each element and returns `xs` (for side effects).

### `reject(xs: array, f: function): array`

Returns the elements for which `f` is false.

### `fold(xs: array, f: function, init: any): any`

Folds `xs` left to right, starting from `init`.

### `scan(xs: array, f: function, init: any): array`

Like `fold`, but returns every intermediate accumulator (including `init`).

### `sum(xs: array): any`

Sums the elements (numbers, or strings and arrays through `+`).

### `sumBy(xs: array, f: function): any`

Sums `f(x)` for every element.

### `minimum(xs: array): any`

Returns the smallest element, or `nil` for an empty array.

### `maximum(xs: array): any`

Returns the largest element, or `nil` for an empty array.

### `minBy(xs: array, key: function): any`

Returns the element with the smallest `key(x)`.

### `maxBy(xs: array, key: function): any`

Returns the element with the largest `key(x)`.

### `count(xs: array, f: function): int`

Returns how many elements satisfy `f`.

### `find(xs: array, f: function): any`

Returns the first element satisfying `f`, or `nil`.

### `findIndex(xs: array, f: function): int`

Returns the index of the first element satisfying `f`, or `-1`.

### `findLast(xs: array, f: function): any`

Returns the last element satisfying `f`, or `nil`.

### `findLastIndex(xs: array, f: function): int`

Returns the index of the last element satisfying `f`, or `-1`.

### `any(xs: array, f: function): bool`

True when some element satisfies `f`.

### `all(xs: array, f: function): bool`

True when every element satisfies `f`.

### `none(xs: array, f: function): bool`

True when no element satisfies `f`.

### `take(xs: array, n: int): array`

Returns the first `n` elements (all of them when `n` is larger).

### `drop(xs: array, n: int): array`

Returns everything after the first `n` elements.

### `takeWhile(xs: array, f: function): array`

Returns the leading elements that satisfy `f`.

### `dropWhile(xs: array, f: function): array`

Drops the leading elements that satisfy `f`.

### `partition(xs: array, f: function): array`

Returns `[matching, rest]`, split by `f`.

### `chunk(xs: array, size: int): array`

Splits `xs` into arrays of at most `size` elements.

### `sliding(xs: array, size: int): array`

Returns every window of `size` consecutive elements.

### `zip(a: array, b: array): array`

Pairs `a[i]` with `b[i]`, stopping at the shorter one.

### `unzip(pairs: array): array`

Splits an array of pairs into `[firsts, seconds]`.

### `zipWith(a: array, b: array, f: function): array`

Combines `a[i]` and `b[i]` with `f`, stopping at the shorter one.

### `flatten(xs: array): array`

Concatenates one level of nested arrays.

### `intersperse(xs: array, separator: any): array`

Inserts `separator` between consecutive elements.

### `reverse(xs: array): array`

Returns a reversed copy.

### `unique(xs: array): array`

Drops duplicates, keeping the first occurrence.

### `uniqueBy(xs: array, key: function): array`

Drops duplicates by `key(x)`, keeping the first.

### `groupBy(xs: array, key: function): map`

Groups elements into a map keyed by `key(x)`.

### `indexBy(xs: array, key: function): map`

Builds a map from `key(x)` to the element (the last wins).

### `countBy(xs: array, key: function): map`

Counts elements by `key(x)`.

### `sortBy(xs: array, less: function): array`

Sorts a copy with the comparator `less`.

### `sortByKey(xs: array, key: function): array`

Sorts a copy by `key(x)` in ascending order.

### `sort(xs: array): array`

Sorts a copy in ascending order.

## Constants and variables

### `Stack`

let

### `LinkedStack`

let

### `Queue`

let

### `LinkedQueue`

let

### `Deque`

let

### `ArrayDeque`

let

### `ArrayList`

let

### `Set`

let

### `HashSet`

let

### `LinkedHashSet`

let

### `Bag`

let

### `Multiset`

let

### `PriorityQueue`

let

### `LruCache`

let

### `RingBuffer`

let

### `LinkedList`

let

### `SortedSet`

let

### `TreeSet`

let

### `SkipListSet`

let

### `HashMap`

let

### `LinkedHashMap`

let

### `SortedMap`

let

### `TreeMap`

let

### `SkipListMap`

let

### `SortedBag`

let

### `TreeBag`

let

### `TreeMultiSet`

let

### `SortedMultiSet`

let

### `MultiMap`

let

### `TreeMultiMap`

let

### `Bimap`

let

### `Table`

let

### `Trie`

let

### `TrieSet`

let

### `TrieMap`

let

### `UnionFind`

let

### `BitSet`

let

### `Graph`

let

### `Digraph`

let

