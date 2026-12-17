# std.collections.CopyOnWriteArrayList

`std.collections.CopyOnWriteArrayList` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.CopyOnWriteArrayList;` bind the class itself instead
of the module table (docs/language.md §18.6).

A list whose mutations copy the backing array, so a reader that took a
snapshot never observes a half-written change. Every mutation holds one
mutex, which is what makes the copy-on-write sequence atomic across threads.

  import std.collections.concurrent;

  let xs = concurrent.CopyOnWriteArrayList();
  xs.add("a").add("b");
  let snapshot = xs.snapshot();
  xs.add("c");
  snapshot.size()   // 2

Reads and writes are O(n) for a mutation and O(1) for an indexed read. The
list is meant for read-mostly state: a writer copies the whole array, so a
hot append loop belongs in `ArrayList` or `ConcurrentLinkedQueue` instead.

This module imports `std.thread`, so a freestanding or WebAssembly image
refuses it with the thread module's hosted-only error.

## Classes

### `CopyOnWriteArrayList`

A thread-safe list with copy-on-write snapshots.

**Methods**

#### `init(): void`

Creates an empty list.

#### `add(value: any): CopyOnWriteArrayList`

Appends `value` and returns the list.

#### `addAll(values: array): CopyOnWriteArrayList`

Appends every element of `values` and returns the list.

#### `addIfAbsent(value: any): bool`

Appends `value` only when it is absent; answers whether it inserted.

#### `get(index: int): any`

Returns the element at `index`; panics when out of range.

#### `getOr(index: int, fallback: any): any`

Returns the element at `index`, or `fallback` when out of range.

#### `set(index: int, value: any): CopyOnWriteArrayList`

Replaces the element at `index` and returns the list.

#### `removeAt(index: int): any`

Removes and returns the element at `index`; panics when out of range.

#### `remove(value: any): bool`

Removes the first structurally equal `value`; answers whether it existed.

#### `indexOf(value: any): int`

Returns the first index of `value`, or `-1`.

#### `lastIndexOf(value: any): int`

Returns the last index of `value`, or `-1`.

#### `contains(value: any): bool`

True when `value` is present.

#### `size(): int`

Returns how many elements the list holds.

#### `isEmpty(): bool`

True when the list holds no elements.

#### `clear(): CopyOnWriteArrayList`

Empties the list and returns it.

#### `toArray(): array`

Returns a copy of the current snapshot.

#### `snapshot(): array`

Alias of `toArray`, named for the copy-on-write contract.

#### `first(): any`

Returns the first element; panics when the list is empty.

#### `firstOr(fallback: any): any`

Returns the first element, or `fallback` when empty.

#### `last(): any`

Returns the last element; panics when the list is empty.

#### `lastOr(fallback: any): any`

Returns the last element, or `fallback` when empty.

#### `each(f: function): CopyOnWriteArrayList`

Calls `f(element)` for every element of one snapshot.

