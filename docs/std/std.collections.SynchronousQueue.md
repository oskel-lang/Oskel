# std.collections.SynchronousQueue

`std.collections.SynchronousQueue` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.SynchronousQueue;` bind the class itself instead of
the module table (docs/language.md §18.6).

A rendezvous queue with no internal capacity: a producer hands its value
directly to a waiting consumer.

  import std.collections.concurrent;

  let q = concurrent.SynchronousQueue();
  let t = thread.start(() => q.take());
  q.put(42);        // parks until the worker takes it
  t.join()          // 42

`put` parks until a consumer takes the value, and `take` parks until a
producer arrives. `offer` succeeds only when a consumer is already waiting.
`close` wakes both sides; a parked `take` then returns an error value and a
parked `put` raises. This module imports `std.thread`, so freestanding and
WebAssembly images refuse it with the thread module's hosted-only error.

## Classes

### `SynchronousQueue`

A zero-capacity rendezvous queue.

**Methods**

#### `init(): void`

Creates an empty rendezvous queue.

#### `put(value: any): SynchronousQueue`

Hands `value` to a consumer, parking until one takes it.

#### `offer(value: any): bool`

Hands `value` to an already waiting consumer; otherwise false.

#### `take(): any`

Waits for a producer and returns its value.

#### `poll(): any`

Takes a waiting value without blocking, or `nil`.

#### `peekOr(fallback: any): any`

Returns the waiting value without removing it, or `fallback`.

#### `size(): int`

0 or 1: a value waiting for a consumer.

#### `isEmpty(): bool`

True when no value is waiting.

#### `isFull(): bool`

True when a value is waiting for a consumer.

#### `capacity(): int`

A rendezvous queue holds one value at a time.

#### `remainingCapacity(): int`

1 when empty, 0 when a value is waiting.

#### `isClosed(): bool`

True after `close`.

#### `close(): SynchronousQueue`

Closes the queue and wakes every parked caller.

#### `clear(): SynchronousQueue`

Removes the waiting value, if any.

#### `drain(): array`

Returns the waiting value, if any.

#### `each(f: function): SynchronousQueue`

Calls `f(value)` when a value is waiting.

