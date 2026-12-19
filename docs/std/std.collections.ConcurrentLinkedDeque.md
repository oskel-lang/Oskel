# std.collections.ConcurrentLinkedDeque

`std.collections.ConcurrentLinkedDeque` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.ConcurrentLinkedDeque;` bind the class itself
instead of the module table (docs/language.md §18.6).

A double-ended queue safe to share between OS threads. Both ends are O(1)
amortised through the portable `Deque`, and one mutex makes every operation
atomic.

  import std.collections.concurrent;

  let d = concurrent.ConcurrentLinkedDeque();
  d.addFirst(2).addLast(3);
  d.pollFirst()   // 2

`nil` is not a valid element, so `pollFirst`/`pollLast` can answer `nil` for
an empty deque without ambiguity. The deque is thread-safe but not lock-free.

This module imports `std.thread`, so a freestanding or WebAssembly image
refuses it with the thread module's hosted-only error.

## Classes

### `ConcurrentLinkedDeque`

A mutex-protected double-ended queue.

**Methods**

#### `init(): void`

Creates an empty deque.

#### `addFirst(value: any): ConcurrentLinkedDeque`

Adds `value` at the front and returns the deque.

#### `addLast(value: any): ConcurrentLinkedDeque`

Adds `value` at the back and returns the deque.

#### `offerFirst(value: any): bool`

Adds `value` at the front; answers whether it was accepted.

#### `offerLast(value: any): bool`

Adds `value` at the back; answers whether it was accepted.

#### `pollFirst(): any`

Removes and returns the front, or `nil` when empty.

#### `pollLast(): any`

Removes and returns the back, or `nil` when empty.

#### `peekFirst(): any`

Returns the front without removing it, or `nil` when empty.

#### `peekLast(): any`

Returns the back without removing it, or `nil` when empty.

#### `peekFirstOr(fallback: any): any`

Returns the front without removing it, or `fallback` when empty.

#### `peekLastOr(fallback: any): any`

Returns the back without removing it, or `fallback` when empty.

#### `size(): int`

Returns how many elements the deque holds.

#### `isEmpty(): bool`

True when the deque holds no elements.

#### `contains(value: any): bool`

True when `value` is present (structural equality).

#### `clear(): ConcurrentLinkedDeque`

Empties the deque and returns it.

#### `toArray(): array`

Returns a copy of the elements, front to back.

#### `each(f: function): ConcurrentLinkedDeque`

Calls `f(element)` for every element of one snapshot.

