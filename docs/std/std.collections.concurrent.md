# std.collections.concurrent

`std.collections.concurrent` is the thread-safe collection facade.

  import std.collections.concurrent as concurrent;

  let m = concurrent.ConcurrentMap();
  let h = concurrent.ConcurrentHashMap();
  let q = concurrent.BlockingQueue(16);
  let c = concurrent.CopyOnWriteArrayList();

It is deliberately separate from `std.collections`: these classes import
`std.thread`, so importing this facade makes the program a hosted one. A
program that only needs the portable collections keeps importing
`std.collections` and still builds freestanding and for WebAssembly.

## Constants and variables

### `ConcurrentMap`

let

A mutex-protected map.

### `ConcurrentHashMap`

let

The conventional `ConcurrentHashMap` spelling of `ConcurrentMap`.

### `BlockingQueue`

let

A blocking FIFO queue with an optional capacity.

### `ArrayBlockingQueue`

let

A bounded blocking FIFO queue.

### `ConcurrentLinkedQueue`

let

A mutex-protected unbounded FIFO queue.

### `ConcurrentLinkedDeque`

let

A mutex-protected double-ended queue.

### `LinkedBlockingDeque`

let

A bounded or unbounded blocking double-ended queue.

### `LinkedBlockingQueue`

let

A linked FIFO queue with an optional capacity.

### `PriorityBlockingQueue`

let

An unbounded blocking priority queue.

### `SynchronousQueue`

let

A zero-capacity rendezvous queue.

### `DelayQueue`

let

A blocking queue whose elements become available after a delay.

### `CopyOnWriteArrayList`

let

A thread-safe list with copy-on-write snapshots.

### `CopyOnWriteArraySet`

let

A thread-safe set with copy-on-write snapshots.

