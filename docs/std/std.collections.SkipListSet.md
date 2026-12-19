# std.collections.SkipListSet

`std.collections.SkipListSet` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.SkipListSet;`
bind the class itself instead of the module table (docs/language.md §18.6).

A set kept in the order of a caller-supplied comparator, stored in a skip
list.

  import std.collections.SkipListSet;

  let s = SkipListSet((a: any, b: any) => a < b);
  s.add(3).add(1).add(2);
  s.toArray()    // [1, 2, 3]

The comparator defines both the order and equality: two values are the same
member when `less(a, b)` and `less(b, a)` are both false. It must accept
every value the set can hold.

A node carries a geometric number of forward links, so search, insertion
and removal are O(log n) on average. The level is derived from a counter
rather than a random source, which keeps the structure reproducible and
avoids a dependency on `random`; the distribution is still one level in two.

## Classes

### `SkipListSet`

A set kept in comparator order by a skip list.

**Methods**

#### `init(less: function): void`

Creates an empty set ordered by `less(a, b)`.

#### `add(value: any): SkipListSet`

Adds `value` when it is not already present and returns the set.

#### `addAll(values: array): SkipListSet`

Adds every element of `values` and returns the set.

#### `contains(value: any): bool`

True when a comparator-equal value is present.

#### `less(a: any, b: any): bool`

True when `a` comes before `b` in this set's order.

#### `remove(value: any): bool`

Removes `value`; returns whether it was present.

#### `first(): any`

Returns the first value; panics when empty.

#### `firstOr(fallback: any): any`

Returns the first value, or `fallback` when empty.

#### `last(): any`

Returns the last value; panics when empty.

#### `lastOr(fallback: any): any`

Returns the last value, or `fallback` when empty.

#### `between(low: any, high: any): array`

Returns the members in `[low, high)` comparator order.

#### `union(other: SkipListSet): SkipListSet`

Returns a new set with the members of both sets.

#### `intersection(other: SkipListSet): SkipListSet`

Returns a new set with the members present in both sets.

#### `difference(other: SkipListSet): SkipListSet`

Returns a new set with the members of this set that `other` lacks.

#### `isSubsetOf(other: SkipListSet): bool`

True when every member of this set is in `other`.

#### `equals(other: SkipListSet): bool`

True when both sets hold the same members.

#### `size(): int`

Returns how many members the set holds.

#### `isEmpty(): bool`

True when the set holds no members.

#### `height(): int`

Returns the highest forward-link count in use.

#### `clear(): SkipListSet`

Empties the set and returns it.

#### `toArray(): array`

Returns a copy of the members in comparator order.

#### `each(f: function): SkipListSet`

Calls `f(value)` for every member in comparator order.

#### `ceiling(value: any): any`

#### `floor(value: any): any`

#### `higher(value: any): any`

#### `lower(value: any): any`

#### `pollFirst(): any`

#### `pollLast(): any`

#### `range(low: any, lowInclusive: bool, high: any, highInclusive: bool): array`

