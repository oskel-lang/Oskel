# std.collections.contracts

Compile-time contracts for comparator-ordered collections.

An interface is compile-time metadata: a class names it in `implements` and
the compiler checks the method surface, but the interface emits no runtime
table entry (docs/language.md §4.7.2). The default methods below are injected
into an implementing class that does not override them, so `SortedSet`,
`TreeSet`, `SkipListSet`, `SortedMap`, `TreeMap` and `SkipListMap` share one
navigation implementation.

The contracts live in a lowercase module on purpose: a PascalCase module is
a class module and binds its single export as a value, which is not what an
interface needs. Import the contract selectively to name it in an
annotation:

  import { NavigableSet } from std.collections.contracts;
  import std.collections.SkipListSet;
  let s = SkipListSet((a: any, b: any) => a < b);
  let nav: NavigableSet = s;

## Interfaces

### `NavigableSet`

The navigation surface shared by the comparator-ordered sets.

**Methods**

#### `less(a: any, b: any): bool`

True when `a` comes before `b` in this collection's order.

#### `isEmpty(): bool`

True when the set holds no members.

#### `first(): any`

Returns the first member; panics when empty.

#### `last(): any`

Returns the last member; panics when empty.

#### `remove(value: any): bool`

Removes `value`; returns whether it was present.

#### `toArray(): array`

Returns a copy of the members in comparator order.

#### `floor(value: any): any`

Returns the greatest member `<= value`, or `nil`.

#### `ceiling(value: any): any`

Returns the least member `>= value`, or `nil`.

#### `lower(value: any): any`

Returns the greatest member `< value`, or `nil`.

#### `higher(value: any): any`

Returns the least member `> value`, or `nil`.

#### `pollFirst(): any`

Removes and returns the first member, or `nil` when empty.

#### `pollLast(): any`

Removes and returns the last member, or `nil` when empty.

#### `range(low: any, lowInclusive: bool, high: any, highInclusive: bool): array`

Returns the members in the requested comparator range.

### `NavigableMap`

The navigation surface shared by the comparator-ordered maps.

**Methods**

#### `less(a: any, b: any): bool`

True when `a` comes before `b` in this map's key order.

#### `keys(): array`

Returns a copy of the keys in comparator order.

#### `entries(): array`

Returns a copy of the `[key, value]` entries in key order.

#### `remove(key: any): bool`

Removes `key`; returns whether it was present.

#### `floorKey(key: any): any`

Returns the greatest key `<= key`, or `nil`.

#### `ceilingKey(key: any): any`

Returns the least key `>= key`, or `nil`.

#### `lowerKey(key: any): any`

Returns the greatest key `< key`, or `nil`.

#### `higherKey(key: any): any`

Returns the least key `> key`, or `nil`.

#### `floorEntry(key: any): any`

Returns the entry for the greatest key `<= key`, or `nil`.

#### `ceilingEntry(key: any): any`

Returns the entry for the least key `>= key`, or `nil`.

#### `lowerEntry(key: any): any`

Returns the entry for the greatest key `< key`, or `nil`.

#### `higherEntry(key: any): any`

Returns the entry for the least key `> key`, or `nil`.

#### `pollFirstEntry(): any`

Removes and returns the first entry, or `nil` when empty.

#### `pollLastEntry(): any`

Removes and returns the last entry, or `nil` when empty.

#### `rangeEntries(low: any, lowInclusive: bool, high: any, highInclusive: bool): array`

Returns the entries in the requested key range.

