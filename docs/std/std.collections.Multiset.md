# std.collections.Multiset

`std.collections.Multiset` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.Multiset;`
bind the class itself instead of the module table (docs/language.md §18.6).

A multiset: a set that remembers how many times each value was added. It is
the conventional spelling of `Bag` and delegates to one.

  import std.collections.Multiset;

  let m = Multiset();
  m.add("a").add("a").add("b");
  m.count("a")     // 2
  m.size()         // 3
  m.uniqueSize()   // 2

Membership is type-tagged, so `1` and `"1"` are different values. Only
scalar values are accepted; a container or class instance raises a runtime
error.

## Classes

### `Multiset`

A multiset that counts each distinct value.

**Methods**

#### `init(): void`

Creates an empty multiset.

#### `add(value: any): Multiset`

Adds one `value` and returns the multiset.

#### `addN(value: any, n: int): Multiset`

Adds `n` copies of `value` and returns the multiset.

#### `count(value: any): int`

How many copies of `value` the multiset holds.

#### `contains(value: any): bool`

True when the multiset holds at least one `value`.

#### `remove(value: any): bool`

Removes one copy of `value`; returns whether it was present.

#### `removeAll(value: any): bool`

Removes every copy of `value`; returns whether it was present.

#### `size(): int`

The total number of additions still live.

#### `uniqueSize(): int`

How many distinct values the multiset holds.

#### `isEmpty(): bool`

True when the multiset holds nothing.

#### `clear(): Multiset`

Empties the multiset and returns it.

#### `toArray(): array`

Every occurrence, first-seen order.

#### `unique(): array`

One copy of each distinct value, first-seen order.

#### `toMap(): map`

A map from the multiset's type-tagged key to how many copies it holds.

#### `each(f: function): Multiset`

Calls `f(element)` once per occurrence, first-seen order.

