# std.collections.LinkedBlockingDeque

`std.collections.LinkedBlockingDeque` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.LinkedBlockingDeque;` bind the class itself instead
of the module table (docs/language.md §18.6).

A double-ended blocking queue with an optional capacity. A producer parks
while a bounded deque is full and a consumer parks while it is empty; either
end can be used independently.

  import std.collections.concurrent;

  let d = concurrent.LinkedBlockingDeque(2);
  d.putFirst(1).putLast(2);
  d.takeFirst()   // 1

Capacity 0 is unbounded. `takeFirst`/`takeLast` return an error value after
`close` and the final drain; the put forms raise after close. `nil` is not a
valid element, so the poll forms can answer `nil` for an empty deque without
ambiguity.

This module imports `std.thread`, so a freestanding or WebAssembly image
refuses it with the thread module's hosted-only error.

## Classes

### `LinkedBlockingDeque`

A bounded or unbounded blocking double-ended queue.

**Methods**

#### `init(capacity: int): void`

Creates a deque; `capacity` 0 is unbounded.

#### `putFirst(value: any): LinkedBlockingDeque`

Adds `value` at the front, parking while full.

#### `putLast(value: any): LinkedBlockingDeque`

Adds `value` at the back, parking while full.

#### `offerFirst(value: any): bool`

Adds `value` at the front without blocking; answers whether it fit.

#### `offerLast(value: any): bool`

Adds `value` at the back without blocking; answers whether it fit.

#### `takeFirst(): any`

Removes and returns the front, parking while empty.

#### `takeLast(): any`

Removes and returns the back, parking while empty.

#### `pollFirst(): any`

Removes and returns the front without blocking, or `nil` when empty.

#### `pollLast(): any`

Removes and returns the back without blocking, or `nil` when empty.

#### `peekFirst(): any`

Returns the front without removing it, or `nil` when empty.

#### `peekLast(): any`

Returns the back without removing it, or `nil` when empty.

#### `peekFirstOr(fallback: any): any`

Returns the front without removing it, or `fallback` when empty.

#### `peekLastOr(fallback: any): any`

Returns the back without removing it, or `fallback` when empty.

#### `size(): int`

Returns how many elements are queued.

#### `capacity(): int`

The configured capacity; 0 means unbounded.

#### `remainingCapacity(): int`

How many more values fit; -1 when unbounded.

#### `isEmpty(): bool`

True when the deque holds nothing.

#### `isFull(): bool`

True when a bounded deque is at capacity.

#### `isClosed(): bool`

True after `close`.

#### `close(): LinkedBlockingDeque`

Closes the deque and wakes every parked caller.

#### `drain(): array`

Removes and returns every queued value, front to back.

#### `clear(): LinkedBlockingDeque`

Removes every queued value and returns the deque.

#### `contains(value: any): bool`

True when `value` is queued (structural equality).

#### `toArray(): array`

Returns a copy of the elements, front to back.

#### `each(f: function): LinkedBlockingDeque`

Calls `f(element)` for every element of one snapshot.

