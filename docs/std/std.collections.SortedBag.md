# std.collections.SortedBag

`std.collections.SortedBag` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.SortedBag;`
bind the class itself instead of the module table (docs/language.md §18.6).

A multiset kept in the order of a caller-supplied comparator.

  import std.collections.SortedBag;

  let b = SortedBag((a: any, b: any) => a < b);
  b.add(3).add(1).add(3);
  b.toArray()     // [1, 3, 3]
  b.count(3)      // 2

The comparator defines both order and equality, exactly as in `SortedSet`.
The counts live in a `SortedMap`, so every update is O(log n).

## Classes

### `SortedBag`

A multiset kept in comparator order.

**Methods**

#### `init(less: function): void`

Creates an empty bag ordered by `less(a, b)`.

#### `add(value: any): SortedBag`

Adds one occurrence and returns the bag, for chaining.

#### `addN(value: any, n: int): SortedBag`

Adds `n` occurrences and returns the bag, for chaining.

#### `count(value: any): int`

How many occurrences of `value` the bag holds.

#### `contains(value: any): bool`

True when the bag holds at least one `value`.

#### `remove(value: any): bool`

Removes one occurrence; returns whether it was present.

#### `removeAll(value: any): bool`

Removes every occurrence; returns whether any was present.

#### `size(): int`

The total number of occurrences.

#### `uniqueSize(): int`

How many distinct values the bag holds.

#### `isEmpty(): bool`

True when the bag holds nothing.

#### `first(): any`

The first distinct value; panics when empty.

#### `firstOr(fallback: any): any`

The first distinct value, or `fallback` when empty.

#### `last(): any`

The last distinct value; panics when empty.

#### `lastOr(fallback: any): any`

The last distinct value, or `fallback` when empty.

#### `clear(): SortedBag`

Empties the bag and returns it.

#### `toArray(): array`

Every occurrence, in comparator order.

#### `unique(): array`

One copy of each distinct value, in comparator order.

#### `toMap(): map`

A map from the bag's type-tagged key to how many copies it holds.

#### `each(f: function): SortedBag`

Calls `f(element)` once per occurrence, in comparator order.

