# std.collections.LinkedHashSet

`std.collections.LinkedHashSet` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.LinkedHashSet;` bind the class itself instead of
the module table (docs/language.md §18.6).

An insertion-ordered set of unique values.

  import std.collections.LinkedHashSet;

  let s = LinkedHashSet();
  s.add("b").add("a").add("b");
  s.toArray()    // ["b", "a"]

It is the explicit insertion-ordered spelling of `HashSet`; the underlying
`Set` engine already preserves first-seen order.

## Classes

### `LinkedHashSet`

An insertion-ordered set; the explicit `LinkedHashSet` spelling.

**Methods**

#### `init(): void`

Creates an empty set.

#### `add(value: any): LinkedHashSet`

Adds `value` when it is not present and returns the set.

#### `addAll(values: array): LinkedHashSet`

Adds every element of `values` and returns the set.

#### `remove(value: any): bool`

Removes `value`; returns whether it was present.

#### `contains(value: any): bool`

True when `value` is in the set.

#### `size(): int`

Returns how many elements the set holds.

#### `isEmpty(): bool`

True when the set holds no elements.

#### `clear(): LinkedHashSet`

Empties the set and returns it.

#### `toArray(): array`

Returns a copy of the elements, first-seen order.

#### `each(f: function): LinkedHashSet`

Calls `f(element)` for every element, first-seen order.

#### `union(other: LinkedHashSet): LinkedHashSet`

Returns a new set with the elements of both sets.

#### `intersection(other: LinkedHashSet): LinkedHashSet`

Returns a new set with the elements present in both sets.

#### `difference(other: LinkedHashSet): LinkedHashSet`

Returns a new set with the elements of this set that `other` lacks.

#### `isSubsetOf(other: LinkedHashSet): bool`

True when every element of this set is in `other`.

#### `equals(other: LinkedHashSet): bool`

True when both sets hold the same elements.

