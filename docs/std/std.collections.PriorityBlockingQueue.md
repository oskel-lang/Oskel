# std.collections.PriorityBlockingQueue

`std.collections.PriorityBlockingQueue` is a class module: one file, one
public class. The PascalCase file name is what makes
`import std.collections.PriorityBlockingQueue;` bind the class itself
instead of the module table (docs/language.md §18.6).

An unbounded blocking priority queue ordered by a caller-supplied
comparator.

  import std.collections.concurrent;

  let q = concurrent.PriorityBlockingQueue((a: any, b: any) => a < b);
  q.put(3).put(1).put(2);
  q.take()       // 1

`put` never blocks because the queue is unbounded; `take` parks while the
queue is empty. `close` wakes a parked consumer, which then returns an error
value. This module imports `std.thread`, so freestanding and WebAssembly
images refuse it with the thread module's hosted-only error.

## Classes

### `PriorityBlockingQueue`

An unbounded blocking priority queue.

**Methods**

#### `init(less: function): void`

Creates an empty queue ordered by `less(a, b)`.

#### `put(value: any): PriorityBlockingQueue`

Adds `value` and returns the queue.

#### `offer(value: any): bool`

Adds `value` without blocking; returns false after close.

#### `take(): any`

Removes and returns the least value, parking while empty.

#### `poll(): any`

Removes and returns the least value without blocking, or `nil`.

#### `peekOr(fallback: any): any`

Returns the least value without removing it, or `fallback`.

#### `size(): int`

Returns how many values are queued.

#### `isEmpty(): bool`

True when the queue holds nothing.

#### `isFull(): bool`

Priority queues are unbounded, so this is always false.

#### `remainingCapacity(): int`

Unbounded queues report -1.

#### `capacity(): int`

The configured capacity; 0 means unbounded.

#### `isClosed(): bool`

True after `close`.

#### `close(): PriorityBlockingQueue`

Closes the queue and wakes every parked caller.

#### `drain(): array`

Removes and returns every value in priority order.

#### `clear(): PriorityBlockingQueue`

Empties the queue and returns it.

#### `contains(value: any): bool`

True when `value` is queued (structural equality).

#### `toArray(): array`

Returns a copy of the values in priority order.

#### `each(f: function): PriorityBlockingQueue`

Calls `f(value)` for every value in priority order.

