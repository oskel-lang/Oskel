# std.collections.HashMap

`std.collections.HashMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.HashMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A hash map from scalar keys to arbitrary values.

  import std.collections.HashMap;

  let m = HashMap();
  m.put("b", 2).put("a", 1);
  m.get("a")     // 1
  m.has("b")     // true

Keys are type-tagged through `std.collections.key`, so `1` and `"1"` are
different keys. Only scalar keys are accepted; a container or class instance
raises a runtime error. Values may be any value, including `nil`.

Besides `put`/`get`/`remove`, the map exposes the `Map` update surface:
`getOrDefault`, `computeIfAbsent`, `computeIfPresent`, `compute`, `merge`
and `replaceAll`. `computeIfAbsent` does not create a mapping for a `nil`
result, and `computeIfPresent`/`compute`/`merge` treat `nil` as a removal,
which is why `put` remains the way to store an explicit `nil`. `keySet`
answers a `HashSet`, `entrySet` an array of `[key, value]` pairs, and
`forEach` is the chainable spelling of `each`.

The index is a native map from the encoded key to its slot. Removed slots
become tombstones and are compacted when they outnumber the live entries, so
a long-lived map does not grow without bound. Iteration follows insertion
order as an implementation detail; `LinkedHashMap` is the class that
guarantees it.

## Classes

### `HashMap`

A hash map with type-tagged scalar keys.

**Methods**

#### `init(): void`

Creates an empty map.

#### `put(key: any, value: any): HashMap`

Stores `value` under `key` and returns the map, for chaining.

#### `putIfAbsent(key: any, value: any): bool`

Inserts only when `key` is absent; answers whether it inserted.

#### `replace(key: any, value: any): bool`

Replaces an existing key; answers whether the key was present.

#### `computeIfAbsent(key: any, f: function): any`

Stores `f(key)` when `key` is absent and returns the current value.

#### `computeIfPresent(key: any, f: function): any`

Applies `f(key, old)` when present; a `nil` result removes the key.

#### `compute(key: any, f: function): any`

Applies `f(key, old)` for an absent (`nil`) or present key; `nil` removes.

#### `merge(key: any, value: any, f: function): any`

Merges `value` into `key` with `f(old, value)`; `nil` removes the key.

#### `replaceAll(f: function): HashMap`

Replaces every value with `f(key, value)` and returns the map.

#### `putAll(other: any): HashMap`

Copies every entry of `other` into this map and returns the map.

#### `get(key: any): any`

Returns the value under `key`, or `nil` when absent.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key`, or `fallback` when absent.

#### `getOrDefault(key: any, fallback: any): any`

Alias of `getOr`, for callers used to `Map.getOrDefault`.

#### `has(key: any): bool`

True when `key` is present.

#### `containsKey(key: any): bool`

Alias of `has`, for callers used to `Map.containsKey`.

#### `containsValue(value: any): bool`

True when some entry holds `value`.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `keys(): array`

Returns a copy of the keys in iteration order.

#### `values(): array`

Returns a copy of the values in key order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in key order.

#### `entrySet(): array`

Alias of `entries`, for callers used to `Map.entrySet`.

#### `keySet(): HashSet`

Returns the keys as a `HashSet`; the map is unchanged.

#### `each(f: function): HashMap`

Calls `f(key, value)` for every entry.

#### `forEach(f: function): HashMap`

Alias of `each`, for callers used to `Map.forEach`.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `clear(): HashMap`

Empties the map and returns it.

