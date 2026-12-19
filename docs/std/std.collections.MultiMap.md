# std.collections.MultiMap

`std.collections.MultiMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.MultiMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A map from a key to the list of values stored under it.

  import std.collections.MultiMap;

  let m = MultiMap();
  m.put("fruit", "apple").put("fruit", "pear").put("veg", "leek");
  m.get("fruit")     // ["apple", "pear"]
  m.size()           // 3 values
  m.keyCount()       // 2 keys

Keys are normalized with the private type-tagged key, so `1` and `"1"` are
different keys. Only scalar keys are accepted; a container or class instance
raises a runtime error. `get` returns a copy, so changing it does not change
the map.

## Classes

### `MultiMap`

A map from a key to a list of values.

**Methods**

#### `put(key: any, value: any): MultiMap`

Adds `value` under `key` and returns the map, for chaining.

#### `add(key: any, value: any): MultiMap`

Alias for `put`.

#### `get(key: any): array`

Returns a copy of the values under `key` (empty when absent).

#### `getOr(key: any, fallback: any): any`

Returns a copy of the values under `key`, or `fallback` when absent.

#### `containsKey(key: any): bool`

True when `key` has at least one value.

#### `containsEntry(key: any, value: any): bool`

True when `value` is stored under `key` (structural equality).

#### `remove(key: any): bool`

Removes every value under `key`; returns whether the key existed.

#### `removeValue(key: any, value: any): bool`

Removes the first structurally equal value under `key`.

#### `keys(): array`

Returns the keys, first-seen order.

#### `values(): array`

Returns every value, flattened in key order.

#### `entries(): array`

Returns every `[key, value]` pair, in key order.

#### `each(f: function): MultiMap`

Calls `f(key, value)` for every stored value.

#### `size(): int`

Returns how many values the map holds.

#### `keyCount(): int`

Returns how many distinct keys the map holds.

#### `isEmpty(): bool`

True when the map holds no values.

#### `clear(): MultiMap`

Empties the map and returns it.

