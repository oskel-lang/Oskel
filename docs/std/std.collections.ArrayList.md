# std.collections.ArrayList

`std.collections.ArrayList` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.ArrayList;`
bind the class itself instead of the module table (docs/language.md §18.6).

A resizable array with O(1) indexed reads and writes.

  import std.collections.ArrayList;

  let xs = ArrayList();
  xs.add(3).add(1).add(2);
  xs.get(0)       // 3
  xs.sort((a: any, b: any) => a < b);
  xs.toArray()    // [1, 2, 3]

The storage is a native array, so indexing is O(1). Inserting or removing
in the middle is O(n), exactly like a dynamic array in the host language.
`toArray()` always returns a copy; mutating it never changes the list.

## Classes

### `ArrayList`

A resizable array with indexed access.

**Methods**

#### `add(value: any): ArrayList`

Appends `value` and returns the list.

#### `addAll(values: array): ArrayList`

Appends every element of `values` and returns the list.

#### `get(index: int): any`

Returns the element at `index`; panics when out of range.

#### `getOr(index: int, fallback: any): any`

Returns the element at `index`, or `fallback` when out of range.

#### `set(index: int, value: any): ArrayList`

Replaces the element at `index` and returns the list.

#### `insertAt(index: int, value: any): ArrayList`

Inserts `value` before `index` (0..size) and returns the list.

#### `insertAll(index: int, values: array): ArrayList`

Inserts every element of `values` before `index` and returns the list.

#### `removeAt(index: int): any`

Removes and returns the element at `index`; panics when out of range.

#### `remove(value: any): bool`

Removes the first structurally equal `value`; returns whether it existed.

#### `indexOf(value: any): int`

Returns the first index of `value`, or `-1`.

#### `lastIndexOf(value: any): int`

Returns the last index of `value`, or `-1`.

#### `contains(value: any): bool`

True when `value` is present.

#### `containsAll(values: array): bool`

True when every element of `values` is present.

#### `removeIf(f: function): ArrayList`

Removes every element for which `f(element)` is true and returns the list.

#### `retainAll(values: array): ArrayList`

Keeps only the elements present in `values` and returns the list.

#### `removeAll(values: array): ArrayList`

Removes every element present in `values` and returns the list.

#### `equals(other: any): bool`

True when `other` is an `ArrayList` with structurally equal elements.

#### `first(): any`

Returns the first element; panics when the list is empty.

#### `firstOr(fallback: any): any`

Returns the first element, or `fallback` when empty.

#### `last(): any`

Returns the last element; panics when the list is empty.

#### `lastOr(fallback: any): any`

Returns the last element, or `fallback` when empty.

#### `slice(start: int, end: int): ArrayList`

Returns a new list with the elements in `[start, end)`.

#### `subList(start: int, end: int): ArrayList`

Alias of `slice`, for callers used to `List.subList`.

#### `sort(less: function): ArrayList`

Sorts the list in place with `less(a, b)` and returns it.

#### `sorted(less: function): ArrayList`

Returns a sorted copy; the list is unchanged.

#### `reverse(): ArrayList`

Reverses the list in place and returns it.

#### `reversed(): ArrayList`

Returns a reversed copy; the list is unchanged.

#### `size(): int`

Returns how many elements the list holds.

#### `isEmpty(): bool`

True when the list holds no elements.

#### `clear(): ArrayList`

Empties the list and returns it.

#### `toArray(): array`

Returns a copy of the elements.

#### `each(f: function): ArrayList`

Calls `f(element)` for every element in order.

