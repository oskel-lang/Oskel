# std.thread

Standard library: OS threads, mutexes and channels (PHASE 15.1).

  import std.thread;

  let mutex = thread.Mutex();
  let t = thread.start(() => mutex.with(() => 1));
  print(t.join());          // 1

These are real system threads, not the cooperative tasks of `async fn`.
Every worker shares the program's heap and global table, exactly like a
Java thread shares the JVM heap; there is no global interpreter lock, so
two workers can run at the same time.

Sharing mutable state is the programmer's responsibility, as it is in Java:
a `Mutex` (or a `Channel`) is the synchronization point. The runtime makes
the value graph safe to move between threads (atomic reference counts) and
keeps the cycle collector quiescent while workers are alive, so a worker
can allocate freely; cycles created by workers are reclaimed after the last
join. An unsynchronized write to the same array, map or global from two
workers is a data race and remains a program error.

The hosted AOT backend has the whole surface (PHASE 15.2a-c): `start`,
`startWith`, `join`, `isAlive`, `currentId`, `pause` and `yieldNow` work on a
real OS thread, `Mutex` is a real OS mutex and `Channel` is a real OS queue
behind a mutex and a condition variable, so a sender parks on a full channel
and a receiver on an empty one. A freestanding or WASM image rejects the
module with a dedicated message.

## Classes

### `Thread`

A handle to a running OS thread. `join` blocks the calling thread until the
worker returns (or raises); the returned value is the worker's result, or an
error value when the worker failed.

**Methods**

#### `init(id: int): void`

Wraps a thread id (the runtime calls this).

#### `id(): int`

Returns the worker id.

#### `isAlive(): bool`

True while the worker runs.

#### `join(): any`

Waits for the worker and returns its result.

### `Mutex`

A mutual-exclusion lock. `with` releases it even when the body raises.

**Methods**

#### `init(): void`

Creates an unlocked mutex.

#### `lock(): void`

Acquires the mutex, blocking while another thread holds it.

#### `unlock(): void`

Releases the mutex.

#### `with(body: fn(): any): any`

Runs `body` while holding the mutex and returns its result.

### `Channel`

A FIFO channel. A capacity of 0 is unbounded; a positive capacity blocks
`send` while the queue is full. `receive` blocks until a value is available;
after `close`, it returns the queued values and then an error value.

**Methods**

#### `init(capacity: int): void`

Creates a channel; `capacity` 0 is unbounded.

#### `send(value: any): void`

Sends `value`, parking while a bounded channel is full.

#### `receive(): any`

Receives the next value, parking while the channel is empty.

#### `close(): void`

Closes the channel; a drained receiver gets an error value.

### `Atomic`

A shared value whose read-modify-write operations are serialized. The
implementation uses a mutex, so the operations are atomic on both engines;
it is not a lock-free atomic and is not meant for a tight numeric loop.

**Methods**

#### `init(value: any): void`

Creates an atomic holding `value`.

#### `load(): any`

Returns the current value.

#### `store(value: any): void`

Replaces the value.

#### `exchange(value: any): any`

Replaces the value and returns the previous one.

#### `compareExchange(expected: any, replacement: any): any`

Replaces the value when it still equals `expected`; returns the previous value.

#### `add(delta: any): any`

Adds `delta` and returns the previous value.

#### `sub(delta: any): any`

Subtracts `delta` and returns the previous value.

#### `increment(): any`

Adds one and returns the previous value.

#### `decrement(): any`

Subtracts one and returns the previous value.

### `Condition`

A condition variable over a `Mutex`. `wait(lock)` releases `lock`, parks the
caller until a matching `signal`/`broadcast`, and reacquires `lock` before it
returns. The caller must hold `lock` when it calls `wait`.

The queue is a `Channel`: a signal posts a generation token and a waiter
accepts only a token newer than the generation it saw when it registered, so
a token left by an earlier broadcast cannot wake a later waiter spuriously.

**Methods**

#### `init(): void`

Creates a condition variable.

#### `wait(lock: Mutex): void`

Releases `lock`, parks until signalled and reacquires it.

#### `signal(): void`

Wakes one waiter.

#### `broadcast(): void`

Wakes every waiter.

### `RwLock`

A readers-writer lock. Readers run concurrently; a writer runs alone and a
waiting writer blocks new readers so it cannot starve. `withRead` and
`withWrite` release the lock even when the body raises.

**Methods**

#### `init(): void`

Creates an unlocked reader-writer lock.

#### `readLock(): void`

Acquires the lock for reading.

#### `readUnlock(): void`

Releases a read lock.

#### `writeLock(): void`

Acquires the lock for writing.

#### `writeUnlock(): void`

Releases a write lock.

#### `withRead(body: fn(): any): any`

Runs `body` under a read lock and returns its result.

#### `withWrite(body: fn(): any): any`

Runs `body` under a write lock and returns its result.

## Functions

### `start(body: fn(): any): Thread`

Starts `body` on a new OS thread and returns its `Thread`.

### `startWith(body: fn(): any, args: array): Thread`

Starts `body` with `args` on a new OS thread.

### `yieldNow(): void`

Yields the processor to another runnable thread.

### `pause(ms: int): void`

Sleeps the current thread for `ms` milliseconds.

### `currentId(): int`

Returns the current thread id.

### `scope(threads: array): array`

Joins every thread in `threads` and returns their results.

