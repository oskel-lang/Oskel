# std.collections.ArrayBlockingQueue

`std.collections.ArrayBlockingQueue` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.ArrayBlockingQueue;` bind the class itself instead
of the module table (docs/language.md §18.6).

A bounded blocking FIFO queue backed by the array storage of `BlockingQueue`.
The conventional Java spelling is an alias for the same behavior.

  import std.collections.concurrent;

  let q = concurrent.ArrayBlockingQueue(2);
  q.put(1).put(2);
  q.take()   // 1

A producer parks while the queue is full and a consumer parks while it is
empty. `take` returns an error value after `close` and the final drain;
`put` raises after close.

This module imports `std.thread` through `BlockingQueue`, so a freestanding
or WebAssembly image refuses it with the thread module's hosted-only error.

## Classes

### `ArrayBlockingQueue`

A bounded blocking FIFO queue.

**Methods**

#### `init(capacity: int): void`

Creates a queue with `capacity` slots; `capacity` must be positive.

#### `put(value: any): ArrayBlockingQueue`

Adds `value`, parking while the queue is full.

#### `offer(value: any): bool`

Adds `value` without blocking; answers whether it fit.

#### `take(): any`

Removes and returns the head, parking while empty.

#### `poll(): any`

Removes and returns the head without blocking, or `nil` when empty.

#### `peekOr(fallback: any): any`

Returns the head without removing it, or `fallback` when empty.

#### `size(): int`

Returns how many values are queued.

#### `capacity(): int`

The configured capacity.

#### `remainingCapacity(): int`

How many more values fit.

#### `isEmpty(): bool`

True when the queue holds nothing.

#### `isFull(): bool`

True when the queue is at capacity.

#### `isClosed(): bool`

True after `close`.

#### `close(): ArrayBlockingQueue`

Closes the queue and wakes every parked caller.

#### `drain(): array`

Removes and returns every queued value.

#### `clear(): ArrayBlockingQueue`

Removes every queued value and returns the queue.

#### `each(f: function): ArrayBlockingQueue`

Calls `f(value)` for every queued value without removing it.

