# std.collections.HashSet

`std.collections.HashSet` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.HashSet;`
bind the class itself instead of the module table (docs/language.md §18.6).

A set of unique scalar values.

  import std.collections.HashSet;

  let s = HashSet();
  s.add("a").add("b").add("a");
  s.toArray()    // ["a", "b"]

`Set` already keeps insertion order and type-tagged keys, so `HashSet` is
the conventional spelling of that same engine. `LinkedHashSet` is the
explicit insertion-ordered name. Set algebra (`union`, `intersection`,
`difference`) returns a `HashSet`.

## Classes

### `HashSet`

A set of unique values; the conventional `HashSet` spelling of `Set`.

**Methods**

#### `init(): void`

Creates an empty set.

#### `add(value: any): HashSet`

Adds `value` when it is not present and returns the set.

#### `addAll(values: array): HashSet`

Adds every element of `values` and returns the set.

#### `remove(value: any): bool`

Removes `value`; returns whether it was present.

#### `contains(value: any): bool`

True when `value` is in the set.

#### `size(): int`

Returns how many elements the set holds.

#### `isEmpty(): bool`

True when the set holds no elements.

#### `clear(): HashSet`

Empties the set and returns it.

#### `toArray(): array`

Returns a copy of the elements, first-seen order.

#### `each(f: function): HashSet`

Calls `f(element)` for every element, first-seen order.

#### `union(other: HashSet): HashSet`

Returns a new set with the elements of both sets.

#### `intersection(other: HashSet): HashSet`

Returns a new set with the elements present in both sets.

#### `difference(other: HashSet): HashSet`

Returns a new set with the elements of this set that `other` lacks.

#### `isSubsetOf(other: HashSet): bool`

True when every element of this set is in `other`.

#### `equals(other: HashSet): bool`

True when both sets hold the same elements.

