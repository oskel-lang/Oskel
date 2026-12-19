# std.collections.LinkedList

`std.collections.LinkedList` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.LinkedList;`
bind the class itself instead of the module table (docs/language.md §18.6).

A doubly linked list with O(1) insertion and removal at either end.

  import std.collections.LinkedList;

  let xs = LinkedList();
  xs.pushBack(2).pushFront(1).pushBack(3);
  xs.toArray()    // [1, 2, 3]
  xs.popFront()   // 1
  xs.popBack()    // 3

The nodes live in parallel arrays (`_values`, `_next`, `_prev`) and removed
slots are recycled through `_free`, so growing the list does not allocate a
node object per element. An index-based operation walks from the head, so
`insertAt`/`removeAt` are O(n); the end operations are O(1).

## Classes

### `LinkedList`

A doubly linked list with O(1) operations at both ends.

**Methods**

#### `pushFront(value: any): LinkedList`

Adds `value` at the front and returns the list, for chaining.

#### `pushBack(value: any): LinkedList`

Adds `value` at the back and returns the list, for chaining.

#### `popFront(): any`

Removes and returns the front value; panics when empty.

#### `popFrontOr(fallback: any): any`

Removes and returns the front value, or `fallback` when empty.

#### `popBack(): any`

Removes and returns the back value; panics when empty.

#### `popBackOr(fallback: any): any`

Removes and returns the back value, or `fallback` when empty.

#### `peekFront(): any`

Returns the front value without removing it; panics when empty.

#### `peekFrontOr(fallback: any): any`

Returns the front value, or `fallback` when empty.

#### `peekBack(): any`

Returns the back value without removing it; panics when empty.

#### `peekBackOr(fallback: any): any`

Returns the back value, or `fallback` when empty.

#### `insertAt(index: int, value: any): LinkedList`

Inserts `value` before `index` (0..size) and returns the list.

#### `removeAt(index: int): any`

Removes and returns the value at `index`; panics when out of range.

#### `remove(value: any): bool`

Removes the first structurally equal value; returns whether it existed.

#### `indexOf(value: any): int`

Returns the index of the first structurally equal value, or `-1`.

#### `contains(value: any): bool`

True when a structurally equal value is present.

#### `size(): int`

Returns how many values the list holds.

#### `isEmpty(): bool`

True when the list holds no values.

#### `clear(): LinkedList`

Empties the list and returns it.

#### `toArray(): array`

Returns a copy of the values, front to back.

#### `each(f: function): LinkedList`

Calls `f(value)` for every value, front to back.

