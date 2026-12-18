# std.collections.TrieMap

`std.collections.TrieMap` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.TrieMap;` bind
the class itself instead of the module table (docs/language.md §18.6).

A map with string keys stored in a prefix tree, so every key under a prefix
is reachable without scanning the whole map.

  import std.collections.TrieMap;

  let m = TrieMap();
  m.put("car", 1).put("cart", 2).put("cat", 3);
  m.get("cart")             // 2
  m.keysWithPrefix("car")   // ["car", "cart"]
  m.longestPrefixOf("carton") // "cart"

A node stores `has`, `value` and `children`; `has` distinguishes a stored
`nil` from an absent key. `keys()` and `entries()` walk the children in
insertion order. Keys must be strings; a non-string key raises a runtime
error.

## Classes

### `TrieMap`

A prefix tree that maps string keys to arbitrary values.

**Methods**

#### `init(): void`

Creates an empty trie map.

#### `put(key: any, value: any): TrieMap`

Stores `value` under `key` and returns the map, for chaining.

#### `get(key: any): any`

Returns the value under `key`, or `nil` when absent.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key`, or `fallback` when absent.

#### `has(key: any): bool`

True when `key` is stored.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `keys(): array`

Returns every key in depth-first insertion order.

#### `values(): array`

Returns every value in key order.

#### `entries(): array`

Returns every `[key, value]` entry in key order.

#### `keysWithPrefix(prefix: any): array`

Returns every key that starts with `prefix`, in key order.

#### `valuesWithPrefix(prefix: any): array`

Returns every value whose key starts with `prefix`, in key order.

#### `entriesWithPrefix(prefix: any): array`

Returns every `[key, value]` entry whose key starts with `prefix`.

#### `startsWith(prefix: any): bool`

True when any stored key starts with `prefix`.

#### `longestPrefixOf(text: any): any`

The longest stored key that is a prefix of `text`, or `nil`.

#### `each(f: function): TrieMap`

Calls `f(key, value)` for every entry in key order.

#### `size(): int`

Returns how many keys the map holds.

#### `isEmpty(): bool`

True when the map holds no keys.

#### `clear(): TrieMap`

Empties the map and returns it.

