# std.collections.LinkedBlockingQueue

`std.collections.LinkedBlockingQueue` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.LinkedBlockingQueue;` bind the class itself instead
of the module table (docs/language.md §18.6).

A FIFO queue backed by linked nodes, with an optional capacity. A producer
parks while a bounded queue is full and a consumer parks while it is empty;
`close` wakes both.

  import std.collections.concurrent;

  let q = concurrent.LinkedBlockingQueue(2);
  q.put(1).put(2);
  q.take()       // 1

Capacity 0 means unbounded. `take` returns an error value after the queue is
closed and drained, like `std.thread.Channel.receive`; `put` raises after
close. This module imports `std.thread`, so freestanding and WebAssembly
images refuse it with the thread module's hosted-only error.

## Classes

### `LinkedBlockingQueue`

A linked FIFO queue with an optional capacity.

**Methods**

#### `init(capacity: int): void`

Creates a queue; `capacity` 0 is unbounded.

#### `put(value: any): LinkedBlockingQueue`

Adds `value`, parking while a bounded queue is full.

#### `offer(value: any): bool`

Adds `value` without blocking; returns false when full or closed.

#### `take(): any`

Removes and returns the head, parking while empty.

#### `poll(): any`

Removes and returns the head without blocking, or `nil` when empty.

#### `peekOr(fallback: any): any`

Returns the head without removing it, or `fallback` when empty.

#### `size(): int`

Returns how many values are queued.

#### `capacity(): int`

The configured capacity; 0 means unbounded.

#### `remainingCapacity(): int`

How many more values fit; -1 when unbounded.

#### `isEmpty(): bool`

True when the queue holds nothing.

#### `isFull(): bool`

True when a bounded queue is at capacity.

#### `isClosed(): bool`

True after `close`.

#### `close(): LinkedBlockingQueue`

Closes the queue and wakes every parked caller.

#### `drain(): array`

Removes and returns every queued value.

#### `clear(): LinkedBlockingQueue`

Empties the queue and returns it.

#### `contains(value: any): bool`

True when `value` is queued (structural equality).

#### `each(f: function): LinkedBlockingQueue`

Calls `f(value)` for every queued value, head first.

