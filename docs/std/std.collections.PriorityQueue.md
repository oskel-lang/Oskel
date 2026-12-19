# std.collections.PriorityQueue

`std.collections.PriorityQueue` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.PriorityQueue;` bind the class itself instead of the
module table (docs/language.md §18.6).

A binary heap ordered by a caller-supplied comparator. The element for which
`less` is true comes out first, so `(a, b) => a < b` is a min-heap:

  import std.collections.PriorityQueue;

  let pq = PriorityQueue((a: any, b: any) => a < b);
  pq.push(3).push(1).push(2);
  pq.pop()      // 1
  pq.peek()     // 2

`push` and `pop` are O(log n); `toArray()` drains a copy and returns the
elements in comparator order without changing the queue.

## Classes

### `PriorityQueue`

A binary heap ordered by a comparator.

**Methods**

#### `init(less: function): void`

Creates a queue ordered by `less(a, b)`.

#### `push(value: any): PriorityQueue`

Adds `value` and returns the queue, for chaining.

#### `pushAll(values: array): PriorityQueue`

Adds every element of `values` and returns the queue.

#### `pop(): any`

Removes and returns the first element; panics when empty.

#### `popOr(fallback: any): any`

Removes and returns the first element, or `fallback` when empty.

#### `peek(): any`

Returns the first element without removing it; panics when empty.

#### `peekOr(fallback: any): any`

Returns the first element, or `fallback` when empty.

#### `size(): int`

Returns how many elements the queue holds.

#### `isEmpty(): bool`

True when the queue holds no elements.

#### `contains(value: any): bool`

True when `value` is in the queue (structural equality).

#### `clear(): PriorityQueue`

Empties the queue and returns it.

#### `toArray(): array`

Returns the elements in comparator order, draining a copy.

#### `each(f: function): PriorityQueue`

Calls `f(element)` in comparator order.

