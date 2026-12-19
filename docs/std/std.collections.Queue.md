# std.collections.Queue

`std.collections.Queue` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Queue;` bind the
class itself instead of the module table (docs/language.md §18.6).

A first-in, first-out collection.

  import std.collections.Queue;

  let q = Queue();
  q.enqueue("a").enqueue("b");
  q.dequeue()    // "a"
  q.peek()       // "b"

Dequeueing advances a head index instead of shifting the array, so a queue
that is filled and drained repeatedly stays linear. The array is compacted
once the dead prefix outgrows the live tail. `push` is an alias for
`enqueue`; `toArray()` returns a copy in arrival order.

## Classes

### `Queue`

A first-in, first-out collection.

**Methods**

#### `enqueue(value: any): Queue`

Appends `value` and returns the queue, for chaining.

#### `push(value: any): Queue`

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

True when `value` is in the queue (structural equality).

#### `clear(): Queue`

Empties the queue and returns it.

#### `toArray(): array`

Returns a copy of the elements, oldest first.

#### `each(f: function): Queue`

Calls `f(element)` for every element, oldest first.

