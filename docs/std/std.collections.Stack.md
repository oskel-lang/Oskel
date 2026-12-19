# std.collections.Stack

`std.collections.Stack` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Stack;` bind the
class itself instead of the module table (docs/language.md §18.6).

A last-in, first-out collection.

  import std.collections.Stack;

  let s = Stack();
  s.push(1).push(2);
  s.pop()      // 2
  s.peek()     // 1
  s.size()     // 1

The stack is plain Oskel over an array, so it runs identically on the VM, in
a native binary and on WebAssembly. `toArray()` returns a copy in
bottom-to-top order; mutating it never changes the stack.

## Classes

### `Stack`

A last-in, first-out collection.

**Methods**

#### `push(value: any): Stack`

Pushes `value` and returns the stack, for chaining.

#### `pop(): any`

Removes and returns the top element; panics when empty.

#### `popOr(fallback: any): any`

Removes and returns the top element, or `fallback` when empty.

#### `peek(): any`

Returns the top element without removing it; panics when empty.

#### `peekOr(fallback: any): any`

Returns the top element, or `fallback` when empty.

#### `size(): int`

Returns how many elements the stack holds.

#### `isEmpty(): bool`

True when the stack holds no elements.

#### `contains(value: any): bool`

True when `value` is in the stack (structural equality).

#### `clear(): Stack`

Empties the stack and returns it.

#### `toArray(): array`

Returns a copy of the elements, bottom first.

#### `each(f: function): Stack`

Calls `f(element)` for every element, bottom first.

