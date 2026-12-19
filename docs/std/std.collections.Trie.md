# std.collections.Trie

`std.collections.Trie` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.Trie;` bind
the class itself instead of the module table (docs/language.md §18.6).

A prefix tree over strings.

  import std.collections.Trie;

  let t = Trie();
  t.insert("car").insert("cart").insert("cat");
  t.contains("car")     // true
  t.startsWith("ca")    // true
  t.words()             // ["car", "cart", "cat"]

Each node is a map with `end` and `children`; a child is keyed by one
character. `words()` walks the children in insertion order, not sorted
order. Removing the last word under a branch prunes the empty nodes.

## Classes

### `Trie`

A prefix tree over strings.

**Methods**

#### `init(): void`

Creates an empty trie.

#### `insert(word: string): Trie`

Inserts `word` and returns the trie, for chaining.

#### `contains(word: string): bool`

True when `word` was inserted.

#### `startsWith(prefix: string): bool`

True when any inserted word starts with `prefix`.

#### `remove(word: string): bool`

Removes `word`; returns whether it was present.

#### `words(): array`

Returns every word in depth-first insertion order.

#### `keys(): array`

Alias for `words`.

#### `each(f: function): Trie`

Calls `f(word)` for every word.

#### `size(): int`

Returns how many distinct words the trie holds.

#### `isEmpty(): bool`

True when the trie holds no words.

#### `clear(): Trie`

Empties the trie and returns it.

