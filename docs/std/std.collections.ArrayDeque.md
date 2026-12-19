# std.collections.ArrayDeque

`std.collections.ArrayDeque` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.ArrayDeque;`
bind the class itself instead of the module table (docs/language.md §18.6).

The conventional `ArrayDeque` spelling of `Deque`: a double-ended queue
backed by a circular buffer. It delegates the complete `Deque` surface
(`pushFront`, `pushBack`, `popFront`, `popBack`, `peekFront`, `peekBack`,
the `*Or` forms, `contains`, `size`, `isEmpty`, `clear`, `toArray` and
`each`) to one inner deque, so the two names cannot drift apart.

  import std.collections.ArrayDeque;

  let d = ArrayDeque();
  d.pushBack(2).pushFront(1);
  d.toArray()    // [1, 2]

## Classes

### `ArrayDeque`

The conventional `ArrayDeque` spelling of `Deque`.

**Methods**

#### `init(): void`

Creates an empty deque.

#### `pushBack(value: any): ArrayDeque`

Adds `value` at the back and returns the deque.

#### `pushFront(value: any): ArrayDeque`

Adds `value` at the front and returns the deque.

#### `popFront(): any`

Removes and returns the front element; panics when empty.

#### `popBack(): any`

Removes and returns the back element; panics when empty.

#### `popFrontOr(fallback: any): any`

Removes and returns the front element, or `fallback` when empty.

#### `popBackOr(fallback: any): any`

Removes and returns the back element, or `fallback` when empty.

#### `peekFront(): any`

Returns the front element without removing it; panics when empty.

#### `peekBack(): any`

Returns the back element without removing it; panics when empty.

#### `peekFrontOr(fallback: any): any`

Returns the front element, or `fallback` when empty.

#### `peekBackOr(fallback: any): any`

Returns the back element, or `fallback` when empty.

#### `size(): int`

Returns how many elements the deque holds.

#### `isEmpty(): bool`

True when the deque holds no elements.

#### `contains(value: any): bool`

True when `value` is present.

#### `clear(): ArrayDeque`

Empties the deque and returns it.

#### `toArray(): array`

Returns a copy of the elements, front first.

#### `each(f: function): ArrayDeque`

Calls `f(element)` for every element, front first.

