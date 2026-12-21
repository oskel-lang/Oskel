# std.collections.TrieSet

`std.collections.TrieSet` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.TrieSet;` bind
the class itself instead of the module table (docs/language.md §18.6).

A set of strings stored in a prefix tree. It is the conventional set
spelling of `Trie` and delegates to one.

  import std.collections.TrieSet;

  let s = TrieSet();
  s.add("car").add("cart").add("cat");
  s.contains("car")     // true
  s.startsWith("ca")    // true
  s.words()             // ["car", "cart", "cat"]

`words()` walks the children in insertion order, not sorted order.

## Classes

### `TrieSet`

A prefix tree of strings.

**Methods**

#### `init(): void`

Creates an empty trie set.

#### `insert(word: string): TrieSet`

Inserts `word` and returns the set, for chaining.

#### `add(word: string): TrieSet`

Alias of `insert`, for the set surface.

#### `contains(word: string): bool`

True when `word` is stored.

#### `startsWith(prefix: string): bool`

True when any stored word starts with `prefix`.

#### `remove(word: string): bool`

Removes `word`; returns whether it was present.

#### `words(): array`

Returns every word in depth-first insertion order.

#### `keys(): array`

Alias of `words`.

#### `toArray(): array`

Alias of `words`, for the set surface.

#### `each(f: function): TrieSet`

Calls `f(word)` for every word.

#### `size(): int`

Returns how many distinct words the set holds.

#### `isEmpty(): bool`

True when the set holds no words.

#### `clear(): TrieSet`

Empties the set and returns it.

