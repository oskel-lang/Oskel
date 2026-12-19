# std.collections.TreeMultiMap

`std.collections.TreeMultiMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.TreeMultiMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A map from a key to the list of values stored under it, kept in comparator
order of its keys.

  import std.collections.TreeMultiMap;

  let m = TreeMultiMap((a: any, b: any) => a < b);
  m.put("b", 2).put("a", 1).put("b", 20);
  m.keys()       // ["a", "b"]
  m.get("b")     // [2, 20]
  m.entries()    // [["a", [1]], ["b", [2, 20]]]

Values under one key keep insertion order. The map implements the
`NavigableMap` contract, so `floorKey`/`ceilingKey`, `floorEntry` and the
bounded range queries work on the keys. `entries()` follows the map shape
(`[key, values]`); `pairs()` returns the flattened `[key, value]` pairs.

## Classes

### `TreeMultiMap`

A map from a key to a list of values, kept in comparator key order.

**Methods**

#### `init(less: function): void`

Creates an empty multimap ordered by `less(a, b)`.

#### `put(key: any, value: any): TreeMultiMap`

Adds `value` under `key` and returns the map, for chaining.

#### `add(key: any, value: any): TreeMultiMap`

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

Returns a copy of the keys in comparator order.

#### `values(): array`

Returns every value, flattened in key order.

#### `entries(): array`

Returns every `[key, values]` entry, in key order.

#### `pairs(): array`

Returns every `[key, value]` pair, flattened in key order.

#### `each(f: function): TreeMultiMap`

Calls `f(key, value)` for every stored value, in key order.

#### `size(): int`

Returns how many values the map holds.

#### `keyCount(): int`

Returns how many distinct keys the map holds.

#### `isEmpty(): bool`

True when the map holds no values.

#### `firstKey(): any`

The first key, or `nil` when empty.

#### `lastKey(): any`

The last key, or `nil` when empty.

#### `firstEntry(): any`

The first `[key, values]` entry, or `nil` when empty.

#### `lastEntry(): any`

The last `[key, values]` entry, or `nil` when empty.

#### `less(a: any, b: any): bool`

True when `a` comes before `b` in this map's key order.

#### `height(): int`

The height of the underlying tree.

#### `clear(): TreeMultiMap`

Empties the map and returns it.

#### `ceilingEntry(key: any): any`

#### `ceilingKey(key: any): any`

#### `floorEntry(key: any): any`

#### `floorKey(key: any): any`

#### `higherEntry(key: any): any`

#### `higherKey(key: any): any`

#### `lowerEntry(key: any): any`

#### `lowerKey(key: any): any`

#### `pollFirstEntry(): any`

#### `pollLastEntry(): any`

#### `rangeEntries(low: any, lowInclusive: bool, high: any, highInclusive: bool): array`

