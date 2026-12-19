# std.collections.CopyOnWriteArraySet

`std.collections.CopyOnWriteArraySet` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.CopyOnWriteArraySet;` bind the class itself instead
of the module table (docs/language.md §18.6).

A set backed by `CopyOnWriteArrayList`: an insertion copies the array, and
a snapshot taken by a reader never observes a later insertion.

  import std.collections.concurrent;

  let tags = concurrent.CopyOnWriteArraySet();
  tags.add("a").add("b").add("a");
  tags.size()   // 2

Membership uses structural equality, so two equal values collapse. The set
is for read-mostly state; a write copies the whole array.

This module imports `std.thread` through its list, so a freestanding or
WebAssembly image refuses it with the thread module's hosted-only error.

## Classes

### `CopyOnWriteArraySet`

A thread-safe set with copy-on-write snapshots.

**Methods**

#### `init(): void`

Creates an empty set.

#### `add(value: any): CopyOnWriteArraySet`

Adds `value` when absent and returns the set.

#### `addAll(values: array): CopyOnWriteArraySet`

Adds every element of `values` and returns the set.

#### `remove(value: any): bool`

Removes `value`; answers whether it was present.

#### `contains(value: any): bool`

True when `value` is present.

#### `size(): int`

Returns how many distinct elements the set holds.

#### `isEmpty(): bool`

True when the set holds no elements.

#### `clear(): CopyOnWriteArraySet`

Empties the set and returns it.

#### `toArray(): array`

Returns a copy of the elements in insertion order.

#### `snapshot(): array`

Alias of `toArray`, named for the copy-on-write contract.

#### `each(f: function): CopyOnWriteArraySet`

Calls `f(element)` for every element of one snapshot.

