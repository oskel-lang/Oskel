# std.collections.LinkedStack

`std.collections.LinkedStack` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.LinkedStack;`
bind the class itself instead of the module table (docs/language.md §18.6).

The conventional `LinkedStack` spelling of `Stack`: a last-in, first-out
collection. It delegates the complete `Stack` surface (`push`, `pop`,
`peek`, the `*Or` forms, `contains`, `size`, `isEmpty`, `clear`, `toArray`
and `each`) to one inner stack, so the two names cannot drift apart.

  import std.collections.LinkedStack;

  let s = LinkedStack();
  s.push(1).push(2);
  s.pop()    // 2

## Classes

### `LinkedStack`

The conventional `LinkedStack` spelling of `Stack`.

**Methods**

#### `init(): void`

Creates an empty stack.

#### `push(value: any): LinkedStack`

Pushes `value` and returns the stack.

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

True when `value` is present.

#### `clear(): LinkedStack`

Empties the stack and returns it.

#### `toArray(): array`

Returns a copy of the elements, bottom first.

#### `each(f: function): LinkedStack`

Calls `f(element)` for every element, bottom first.

