# std.collections.ConcurrentHashMap

`std.collections.ConcurrentHashMap` is a class module: one file, one public
class. The PascalCase file name is what makes
`import std.collections.ConcurrentHashMap;` bind the class itself instead of
the module table (docs/language.md §18.6).

The conventional `ConcurrentHashMap` spelling of `ConcurrentMap`: a map safe
to share between OS threads. It delegates the complete `ConcurrentMap`
surface (`put`, `putIfAbsent`, `get`, `getOr`, `has`, `replace`, `remove`,
`update`, `keys`, `values`, `entries`, `each`, `size`, `isEmpty` and
`clear`) to one inner map, so the two names cannot drift apart.

This module reaches `std.thread` through `ConcurrentMap`, so a freestanding
or WebAssembly image refuses it with the thread module's hosted-only error.

  import std.collections.concurrent as concurrent;

  let m = concurrent.ConcurrentHashMap();
  m.put("a", 1);

## Classes

### `ConcurrentHashMap`

The conventional `ConcurrentHashMap` spelling of `ConcurrentMap`.

**Methods**

#### `init(): void`

Creates an empty concurrent map.

#### `put(key: any, value: any): ConcurrentHashMap`

Stores `value` under `key` and returns the map.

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

#### `update(key: any, f: function): ConcurrentHashMap`

Applies `f(current)` under the lock and stores the result.

#### `keys(): array`

Returns a copy of the keys in first-insertion order.

#### `values(): array`

Returns a copy of the values in key order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in key order.

#### `each(f: function): ConcurrentHashMap`

Calls `f(key, value)` for every entry, outside the lock.

#### `size(): int`

Returns how many entries the map holds.

#### `isEmpty(): bool`

True when the map holds no entries.

#### `clear(): ConcurrentHashMap`

Empties the map and returns it.

