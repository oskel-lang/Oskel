# std.collections.TreeMap

`std.collections.TreeMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.TreeMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A comparator-ordered map backed by an AVL tree. Insertion, removal and
lookup are O(log n).

  import std.collections.TreeMap;

  let m = TreeMap((a: any, b: any) => a < b);
  m.put("b", 2).put("a", 1);
  m.keys()       // ["a", "b"]

## Classes

### `TreeMap`

A map kept in comparator order of its keys.

**Methods**

#### `init(less: function): void`

Creates an empty map ordered by `less(a, b)`.

#### `put(key: any, value: any): TreeMap`

Stores `value` under `key` and returns the map, for chaining.

#### `get(key: any): any`

Returns the value under `key`, or `nil` when absent.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key`, or `fallback` when absent.

#### `has(key: any): bool`

True when `key` is present.

#### `less(a: any, b: any): bool`

True when `a` comes before `b` in this map's key order.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `firstKey(): any`

Returns the first key, or `nil` when empty.

#### `lastKey(): any`

Returns the last key, or `nil` when empty.

#### `firstEntry(): any`

Returns the first `[key, value]` entry, or `nil` when empty.

#### `lastEntry(): any`

Returns the last `[key, value]` entry, or `nil` when empty.

#### `keys(): array`

Returns a copy of the keys in comparator order.

#### `values(): array`

Returns a copy of the values in key order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in key order.

#### `each(f: function): TreeMap`

Calls `f(key, value)` for every entry in key order.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `height(): int`

Returns the AVL height, useful for diagnostics and tests.

#### `clear(): TreeMap`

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

