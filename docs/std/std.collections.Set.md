# std.collections.Set

`std.collections.Set` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Set;` bind the
class itself instead of the module table (docs/language.md §18.6).

An insertion-ordered set of unique values.

  import std.collections.Set;

  let s = Set();
  s.add("a").add("b").add("a");
  s.size()       // 2
  s.contains("a") // true
  s.toArray()    // ["a", "b"]

Membership is decided by a private type-tagged key: `1` and `"1"` are
different elements, as are `true` and `"true"` and `nil` and `"nil"`. The set keeps the original values in
first-seen order, so `toArray()` returns them unchanged. Only scalar keys
are accepted; a container or class instance raises a runtime error.

## Classes

### `Set`

An insertion-ordered set of unique values.

**Methods**

#### `init(): void`

Creates an empty set.

#### `add(value: any): Set`

Adds `value` when it is not present and returns the set.

#### `addAll(values: array): Set`

Adds every element of `values` and returns the set.

#### `remove(value: any): bool`

Removes `value`; returns whether it was present.

#### `contains(value: any): bool`

True when `value` is in the set.

#### `size(): int`

Returns how many elements the set holds.

#### `isEmpty(): bool`

True when the set holds no elements.

#### `clear(): Set`

Empties the set and returns it.

#### `toArray(): array`

Returns a copy of the elements, first-seen order.

#### `each(f: function): Set`

Calls `f(element)` for every element, first-seen order.

#### `union(other: Set): Set`

Returns a new set with the elements of both sets.

#### `intersection(other: Set): Set`

Returns a new set with the elements present in both sets.

#### `difference(other: Set): Set`

Returns a new set with the elements of this set that `other` lacks.

#### `isSubsetOf(other: Set): bool`

True when every element of this set is in `other`.

#### `equals(other: Set): bool`

True when both sets hold the same elements.

