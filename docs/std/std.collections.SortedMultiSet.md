# std.collections.SortedMultiSet

`std.collections.SortedMultiSet` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.SortedMultiSet;` bind the class itself instead of
the module table (docs/language.md §18.6).

A comparator-ordered multiset. It is the conventional spelling of
`TreeBag` and delegates to one.

  import std.collections.SortedMultiSet;

  let m = SortedMultiSet((a: any, b: any) => a < b);
  m.add(3).add(1).add(3);
  m.toArray()     // [1, 3, 3]
  m.count(3)      // 2

The comparator defines both order and equality, exactly as in `TreeBag`.

## Classes

### `SortedMultiSet`

A comparator-ordered multiset.

**Methods**

#### `init(less: function): void`

Creates an empty multiset ordered by `less(a, b)`.

#### `add(value: any): SortedMultiSet`

Adds one occurrence and returns the multiset.

#### `addN(value: any, n: int): SortedMultiSet`

Adds `n` occurrences and returns the multiset.

#### `count(value: any): int`

How many occurrences of `value` the multiset holds.

#### `contains(value: any): bool`

True when the multiset holds at least one `value`.

#### `remove(value: any): bool`

Removes one occurrence; returns whether it was present.

#### `removeAll(value: any): bool`

Removes every occurrence; returns whether any was present.

#### `size(): int`

The total number of occurrences.

#### `uniqueSize(): int`

How many distinct values the multiset holds.

#### `isEmpty(): bool`

True when the multiset holds nothing.

#### `first(): any`

The first distinct value; panics when empty.

#### `firstOr(fallback: any): any`

The first distinct value, or `fallback` when empty.

#### `last(): any`

The last distinct value; panics when empty.

#### `lastOr(fallback: any): any`

The last distinct value, or `fallback` when empty.

#### `clear(): SortedMultiSet`

Empties the multiset and returns it.

#### `toArray(): array`

Every occurrence, in comparator order.

#### `unique(): array`

One copy of each distinct value, in comparator order.

#### `toMap(): map`

A map from the multiset's type-tagged key to how many copies it holds.

#### `each(f: function): SortedMultiSet`

Calls `f(element)` once per occurrence, in comparator order.

