# std.collections.SkipListMap

`std.collections.SkipListMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.SkipListMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A map kept in the order of a caller-supplied key comparator, stored in a
skip list.

  import std.collections.SkipListMap;

  let m = SkipListMap((a: any, b: any) => a < b);
  m.put("b", 2).put("a", 1);
  m.keys()       // ["a", "b"]
  m.firstKey()   // "a"

The comparator defines both the order and key equality: two keys are the
same entry when `less(a, b)` and `less(b, a)` are both false. It must accept
every key the map can hold.

A node carries a geometric number of forward links, so search, insertion
and removal are O(log n) on average. The level is derived from a counter
rather than a random source, which keeps the structure reproducible.

## Classes

### `SkipListMap`

A map kept in comparator order by a skip list.

**Methods**

#### `init(less: function): void`

Creates an empty map ordered by `less(a, b)`.

#### `put(key: any, value: any): SkipListMap`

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

#### `each(f: function): SkipListMap`

Calls `f(key, value)` for every entry in key order.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `height(): int`

Returns the highest forward-link count in use.

#### `clear(): SkipListMap`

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

