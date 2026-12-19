# std.collections.DelayQueue

`std.collections.DelayQueue` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.DelayQueue;`
bind the class itself instead of the module table (docs/language.md §18.6).

A blocking queue whose elements become available after a per-element delay.

  import std.collections.concurrent;

  let q = concurrent.DelayQueue();
  q.put("later", 1000);
  q.take()       // "later", after about one second

`put`/`offer` take the value and a delay in milliseconds. The only wall
clock the portable surface exposes is `time()`, in whole seconds, so a
delay is rounded up to the next second; `take` parks until the earliest
deadline has passed and `poll`/`peekOr` only answer an already-due value.
`close` wakes a consumer parked on an empty queue, which then returns an
error value. This module imports `std.thread`, so freestanding and
WebAssembly images refuse it with the thread module's hosted-only error.

## Classes

### `DelayQueue`

A blocking queue ordered by per-element deadlines.

**Methods**

#### `init(): void`

Creates an empty delay queue.

#### `put(value: any, delayMs: int): DelayQueue`

Adds `value` after `delayMs` milliseconds, rounded up to whole seconds.

#### `offer(value: any, delayMs: int): bool`

Adds `value` after `delayMs` without blocking; false after close.

#### `take(): any`

Waits for the earliest deadline and returns that value.

#### `poll(): any`

Removes and returns the earliest value whose deadline passed, or `nil`.

#### `peekOr(fallback: any): any`

Returns the earliest due value without removing it, or `fallback`.

#### `size(): int`

Returns how many values are queued.

#### `isEmpty(): bool`

True when the queue holds nothing.

#### `isFull(): bool`

Delay queues are unbounded.

#### `remainingCapacity(): int`

Unbounded queues report -1.

#### `capacity(): int`

The configured capacity; 0 means unbounded.

#### `isClosed(): bool`

True after `close`.

#### `close(): DelayQueue`

Closes the queue and wakes every parked caller.

#### `drain(): array`

Removes and returns every value in deadline order.

#### `clear(): DelayQueue`

Empties the queue and returns it.

#### `contains(value: any): bool`

True when `value` is queued (structural equality).

#### `toArray(): array`

Returns a copy of the values in deadline order.

#### `each(f: function): DelayQueue`

Calls `f(value)` for every value in deadline order.

