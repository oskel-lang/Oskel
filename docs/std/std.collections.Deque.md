# std.collections.Deque

`std.collections.Deque` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Deque;` bind the
class itself instead of the module table (docs/language.md §18.6).

A double-ended queue backed by a circular buffer.

  import std.collections.Deque;

  let d = Deque();
  d.pushBack(2).pushFront(1);
  d.popFront()   // 1
  d.popBack()    // 2

Both ends are O(1) amortised: the buffer doubles when full and the logical
order is `[_head, _head + _count)` modulo its length. `toArray()` returns a
copy in front-to-back order.

## Classes

### `Deque`

A double-ended queue backed by a circular buffer.

**Methods**

#### `pushBack(value: any): Deque`

Adds `value` at the back and returns the deque, for chaining.

#### `pushFront(value: any): Deque`

Adds `value` at the front and returns the deque, for chaining.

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

True when `value` is in the deque (structural equality).

#### `clear(): Deque`

Empties the deque and returns it.

#### `toArray(): array`

Returns a copy of the elements, front to back.

#### `each(f: function): Deque`

Calls `f(element)` for every element, front to back.

