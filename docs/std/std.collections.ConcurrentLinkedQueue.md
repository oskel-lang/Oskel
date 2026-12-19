# std.collections.ConcurrentLinkedQueue

`std.collections.ConcurrentLinkedQueue` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.ConcurrentLinkedQueue;` bind the class itself
instead of the module table (docs/language.md §18.6).

An unbounded FIFO queue safe to share between OS threads. Every operation
holds one mutex, so a value is never observed half-linked.

  import std.collections.concurrent;

  let q = concurrent.ConcurrentLinkedQueue();
  q.offer(1).offer(2);
  q.poll()   // 1

`nil` is not a valid element: `offer` rejects it, so `poll` can answer `nil`
for an empty queue without ambiguity. The queue is thread-safe but not
lock-free; a hot producer belongs in a bounded queue when back-pressure
matters.

This module imports `std.thread`, so a freestanding or WebAssembly image
refuses it with the thread module's hosted-only error.

## Classes

### `ConcurrentLinkedQueue`

A mutex-protected unbounded FIFO queue.

**Methods**

#### `init(): void`

Creates an empty queue.

#### `add(value: any): ConcurrentLinkedQueue`

Appends `value` and returns the queue.

#### `offer(value: any): bool`

Appends `value`; answers whether it was accepted.

#### `poll(): any`

Removes and returns the head, or `nil` when empty.

#### `peek(): any`

Returns the head without removing it, or `nil` when empty.

#### `peekOr(fallback: any): any`

Returns the head without removing it, or `fallback` when empty.

#### `size(): int`

Returns how many values are queued.

#### `isEmpty(): bool`

True when the queue holds nothing.

#### `contains(value: any): bool`

True when `value` is queued (structural equality).

#### `clear(): ConcurrentLinkedQueue`

Empties the queue and returns it.

#### `drain(): array`

Removes and returns every queued value, head first.

#### `toArray(): array`

Returns a copy of the queued values, head first.

#### `each(f: function): ConcurrentLinkedQueue`

Calls `f(value)` for every queued value of one snapshot.

