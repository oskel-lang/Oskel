# std.collections.RingBuffer

`std.collections.RingBuffer` is a class module: one file, one public class.
The PascalCase file name is what makes
`import std.collections.RingBuffer;` bind the class itself instead of the
module table (docs/language.md §18.6).

A fixed-capacity circular buffer. Writing when full overwrites the oldest
element, which makes it a bounded history or a streaming window:

  import std.collections.RingBuffer;

  let r = RingBuffer(3);
  r.write(1).write(2).write(3).write(4);
  r.toArray()    // [2, 3, 4]
  r.read()       // 2

`toArray()` returns a copy in oldest-to-newest order. The capacity is fixed
at construction and a value below 1 is a runtime error.

## Classes

### `RingBuffer`

A fixed-capacity circular buffer that overwrites the oldest element.

**Methods**

#### `init(capacity: int): void`

Creates a buffer that holds at most `capacity` elements.

#### `write(value: any): RingBuffer`

Writes `value`, overwriting the oldest element when full, and returns the buffer.

#### `read(): any`

Removes and returns the oldest element; panics when empty.

#### `readOr(fallback: any): any`

Removes and returns the oldest element, or `fallback` when empty.

#### `peek(): any`

Returns the oldest element without removing it; panics when empty.

#### `peekOr(fallback: any): any`

Returns the oldest element, or `fallback` when empty.

#### `size(): int`

Returns how many elements the buffer holds.

#### `capacity(): int`

The maximum number of elements.

#### `isEmpty(): bool`

True when the buffer holds no elements.

#### `isFull(): bool`

True when the buffer holds `capacity` elements.

#### `contains(value: any): bool`

True when `value` is in the buffer (structural equality).

#### `clear(): RingBuffer`

Empties the buffer and returns it.

#### `toArray(): array`

Returns a copy of the elements, oldest first.

#### `each(f: function): RingBuffer`

Calls `f(element)` for every element, oldest first.

