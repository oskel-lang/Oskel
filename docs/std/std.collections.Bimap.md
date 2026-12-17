# std.collections.Bimap

`std.collections.Bimap` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Bimap;` bind the
class itself instead of the module table (docs/language.md §18.6).

A bijective map: every key maps to exactly one value, and every value maps
back to exactly one key.

  import std.collections.Bimap;

  let b = Bimap();
  b.put("one", 1).put("two", 2);
  b.get("two")       // 2
  b.getKey(1)        // "one"
  b.put("two", 1)    // panics: 1 is already mapped to "one"
  b.forcePut("two", 1);
  b.getKey(1)        // "two"

`put` replaces the value a key already had, but refuses to steal a value
that another key owns; `forcePut` removes the old owner first. Keys and
values are type-tagged scalars, so `1` and `"1"` are different. Only scalar
keys and values are accepted; a container or class instance raises a
runtime error.

## Classes

### `Bimap`

A map whose keys and values are unique in both directions.

**Methods**

#### `init(): void`

Creates an empty bimap.

#### `put(key: any, value: any): Bimap`

Maps `key` to `value`, refusing a value another key already owns.

#### `forcePut(key: any, value: any): Bimap`

Maps `key` to `value`, removing any previous owner of either side.

#### `get(key: any): any`

Returns the value under `key`, or `nil` when absent.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key`, or `fallback` when absent.

#### `getKey(value: any): any`

Returns the key that maps to `value`, or `nil` when absent.

#### `getKeyOr(value: any, fallback: any): any`

Returns the key that maps to `value`, or `fallback` when absent.

#### `hasKey(key: any): bool`

True when `key` is mapped.

#### `containsKey(key: any): bool`

Alias of `hasKey`.

#### `hasValue(value: any): bool`

True when some key maps to `value`.

#### `containsValue(value: any): bool`

Alias of `hasValue`.

#### `containsEntry(key: any, value: any): bool`

True when `key` maps to `value`.

#### `removeKey(key: any): bool`

Removes `key` and its value; returns whether it was present.

#### `remove(key: any): bool`

Alias of `removeKey`, for the map surface.

#### `removeValue(value: any): bool`

Removes `value` and its key; returns whether it was present.

#### `keys(): array`

Returns a copy of the keys in insertion order.

#### `values(): array`

Returns a copy of the values in insertion order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in insertion order.

#### `inverse(): Bimap`

Returns a new bimap with the two sides exchanged.

#### `each(f: function): Bimap`

Calls `f(key, value)` for every entry in insertion order.

#### `size(): int`

Returns how many entries the bimap holds.

#### `isEmpty(): bool`

True when the bimap holds no entries.

#### `clear(): Bimap`

Empties the bimap and returns it.

