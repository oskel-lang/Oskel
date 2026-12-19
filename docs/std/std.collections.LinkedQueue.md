# std.collections.LinkedQueue

`std.collections.LinkedQueue` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.LinkedQueue;`
bind the class itself instead of the module table (docs/language.md §18.6).

The conventional `LinkedQueue` spelling of `Queue`: a first-in, first-out
collection. It delegates the complete `Queue` surface (`enqueue`/`push`,
`dequeue`, `peek`, the `*Or` forms, `contains`, `size`, `isEmpty`, `clear`,
`toArray` and `each`) to one inner queue, so the two names cannot drift
apart.

  import std.collections.LinkedQueue;

  let q = LinkedQueue();
  q.enqueue("a").enqueue("b");
  q.dequeue()    // "a"

## Classes

### `LinkedQueue`

The conventional `LinkedQueue` spelling of `Queue`.

**Methods**

#### `init(): void`

Creates an empty queue.

#### `enqueue(value: any): LinkedQueue`

Appends `value` and returns the queue.

#### `push(value: any): LinkedQueue`

Alias for `enqueue`.

#### `dequeue(): any`

Removes and returns the oldest element; panics when empty.

#### `dequeueOr(fallback: any): any`

Removes and returns the oldest element, or `fallback` when empty.

#### `peek(): any`

Returns the oldest element without removing it; panics when empty.

#### `peekOr(fallback: any): any`

Returns the oldest element, or `fallback` when empty.

#### `size(): int`

Returns how many elements the queue holds.

#### `isEmpty(): bool`

True when the queue holds no elements.

#### `contains(value: any): bool`

True when `value` is present.

#### `clear(): LinkedQueue`

Empties the queue and returns it.

#### `toArray(): array`

Returns a copy of the elements in arrival order.

#### `each(f: function): LinkedQueue`

Calls `f(element)` for every element in arrival order.

