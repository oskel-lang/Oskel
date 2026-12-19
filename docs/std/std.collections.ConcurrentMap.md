# std.collections.ConcurrentMap

`std.collections.ConcurrentMap` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.ConcurrentMap;`
bind the class itself instead of the module table (docs/language.md §18.6).

A map safe to share between OS threads. Every operation holds one mutex, so
a `put` from one worker is never observed half-written by another.

  import std.collections.concurrent;

  let m = concurrent.ConcurrentMap();
  m.put("a", 1).put("b", 2);
  m.update("a", (v: any) => v + 1);

Keys are type-tagged, so `1` and `"1"` are different keys. `update` runs its
callback while the map is locked; the callback must not call this map (that
would deadlock a non-recursive mutex). `keys`, `values` and `entries` return
copies, so iterating one does not hold the lock.

This module imports `std.thread`, so a freestanding or WebAssembly image
refuses it with the thread module's hosted-only error.

## Classes

### `ConcurrentMap`

A mutex-protected map.

**Methods**

#### `init(): void`

Creates an empty concurrent map.

#### `put(key: any, value: any): ConcurrentMap`

Stores `value` under `key` and returns the map, for chaining.

#### `putIfAbsent(key: any, value: any): bool`

Stores `value` only when `key` is absent; returns whether it inserted.

#### `get(key: any): any`

Returns the value under `key`, or `nil` when absent.

#### `getOr(key: any, fallback: any): any`

Returns the value under `key`, or `fallback` when absent.

#### `has(key: any): bool`

True when `key` is present.

#### `replace(key: any, value: any): bool`

Replaces the value under `key`; returns whether it was present.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `update(key: any, f: function): ConcurrentMap`

Applies `f(current)` under the lock and stores the result.

#### `keys(): array`

Returns a copy of the keys in first-insertion order.

#### `values(): array`

Returns a copy of the values in key order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in key order.

#### `each(f: function): ConcurrentMap`

Calls `f(key, value)` for every entry, outside the lock.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `clear(): ConcurrentMap`

Empties the map and returns it.

