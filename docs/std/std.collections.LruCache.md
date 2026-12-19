# std.collections.LruCache

`std.collections.LruCache` is a class module: one file, one public class.
The PascalCase file name is what makes
`import std.collections.LruCache;` bind the class itself instead of the
module table (docs/language.md §18.6).

A bounded cache that evicts the least-recently-used entry.

  import std.collections.LruCache;

  let cache = LruCache(2);
  cache.put("a", 1).put("b", 2);
  cache.get("a");      // 1, and "a" becomes the most recent
  cache.put("c", 3);   // evicts "b"
  cache.has("b");      // false

`get` and `put` both count as a use; `peek` reads without touching the
order. The keys are normalized with a private type-tagged key, because a map
key is a string (§10), so `1` and `"1"` are different entries. Only scalar
keys are accepted; a container or class instance raises a runtime error.

## Classes

### `LruCache`

A bounded least-recently-used cache.

**Methods**

#### `init(capacity: int): void`

Creates a cache that holds at most `capacity` entries.

#### `put(key: any, value: any): LruCache`

Stores `value` under `key` and returns the cache.

#### `get(key: any): any`

Returns the value under `key` and marks it as used, or `nil`.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key` and marks it as used, or `fallback`.

#### `peek(key: any): any`

Returns the value under `key` without touching the order, or `nil`.

#### `has(key: any): bool`

True when `key` is in the cache.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `size(): int`

Returns how many entries the cache holds.

#### `capacity(): int`

The maximum number of entries.

#### `isEmpty(): bool`

True when the cache holds no entries.

#### `clear(): LruCache`

Empties the cache and returns it.

#### `keys(): array`

Returns a copy of the original keys, least recent first.

#### `values(): array`

Returns the values, least recent first.

#### `entries(): array`

Returns `[key, value]` pairs, least recent first.

#### `leastRecent(): any`

Returns the least-recently-used key, or `nil` when empty.

#### `mostRecent(): any`

Returns the most-recently-used key, or `nil` when empty.

