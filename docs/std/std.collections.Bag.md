# std.collections.Bag

`std.collections.Bag` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Bag;` bind the
class itself instead of the module table (docs/language.md §18.6).

A multiset: a set that remembers how many times each value was added.

  import std.collections.Bag;

  let b = Bag();
  b.add("a").add("a").add("b");
  b.count("a")     // 2
  b.size()         // 3
  b.uniqueSize()   // 2
  b.toArray()      // ["a", "a", "b"]

Membership is decided by a private type-tagged key, like
`std.collections.Set`: `1` and `"1"` are different entries, as are `true` and
`"true"` and `nil` and `"nil"`. The original values are kept in first-seen
order. Only scalar keys are accepted; a container or class instance raises a
runtime error.

## Classes

### `Bag`

A multiset that counts each distinct value.

**Methods**

#### `add(value: any): Bag`

Adds one `value` and returns the bag.

#### `addN(value: any, n: int): Bag`

Adds `n` copies of `value` and returns the bag (a non-positive `n` is a no-op).

#### `count(value: any): int`

How many copies of `value` the bag holds.

#### `contains(value: any): bool`

True when the bag holds at least one `value`.

#### `remove(value: any): bool`

Removes one copy of `value`; returns whether it was present.

#### `removeAll(value: any): bool`

Removes every copy of `value`; returns whether it was present.

#### `size(): int`

The total number of additions still live.

#### `uniqueSize(): int`

How many distinct values the bag holds.

#### `isEmpty(): bool`

True when the bag holds nothing.

#### `clear(): Bag`

Empties the bag and returns it.

#### `toArray(): array`

Every occurrence, first-seen order.

#### `unique(): array`

One copy of each distinct value, first-seen order.

#### `toMap(): map`

A map from the bag's type-tagged key to how many copies it holds.

#### `each(f: function): Bag`

Calls `f(element)` once per occurrence, first-seen order.

