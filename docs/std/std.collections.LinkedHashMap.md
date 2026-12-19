# std.collections.LinkedHashMap

`std.collections.LinkedHashMap` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.LinkedHashMap;` bind the class itself instead of
the module table (docs/language.md §18.6).

A hash map that guarantees insertion order.

  import std.collections.LinkedHashMap;

  let m = LinkedHashMap();
  m.put("b", 2).put("a", 1).put("c", 3);
  m.keys()       // ["b", "a", "c"]

It has the `HashMap` surface: type-tagged scalar keys, `put`, `get`,
`getOr`/`getOrDefault`, `has`, `remove`, `putIfAbsent`, `replace`, `putAll`,
`computeIfAbsent`, `computeIfPresent`, `compute`, `merge`, `replaceAll`,
`keys`, `values`, `entries`/`entrySet`, `keySet`, `size`, `isEmpty`, `clear`,
`each` and `forEach`.

## Classes

### `LinkedHashMap`

A hash map with guaranteed insertion order.

**Methods**

#### `init(): void`

Creates an empty map.

#### `put(key: any, value: any): LinkedHashMap`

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

#### `replaceAll(f: function): LinkedHashMap`

Replaces every value with `f(key, value)` and returns the map.

#### `putAll(other: any): LinkedHashMap`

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

Returns a copy of the keys in insertion order.

#### `values(): array`

Returns a copy of the values in insertion order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in insertion order.

#### `entrySet(): array`

Alias of `entries`, for callers used to `Map.entrySet`.

#### `keySet(): HashSet`

Returns the keys as a `HashSet`; the map is unchanged.

#### `each(f: function): LinkedHashMap`

Calls `f(key, value)` for every entry in insertion order.

#### `forEach(f: function): LinkedHashMap`

Alias of `each`, for callers used to `Map.forEach`.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `clear(): LinkedHashMap`

Empties the map and returns it.

