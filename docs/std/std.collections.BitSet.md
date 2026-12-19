# std.collections.BitSet

`std.collections.BitSet` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.BitSet;`
bind the class itself instead of the module table (docs/language.md §18.6).

A set of non-negative integers stored as 32-bit words.

  import std.collections.BitSet;

  let bits = BitSet();
  bits.add(3).add(7).add(3);
  bits.toArray()    // [3, 7]
  bits.has(7)       // true
  bits.count()      // 2

The set grows to the highest index added. A negative index raises a runtime
error; `has` and `remove` answer `false` for an index that was never set.

## Classes

### `BitSet`

A set of non-negative integers stored as 32-bit words.

**Methods**

#### `add(index: int): BitSet`

Adds `index` and returns the set, for chaining.

#### `addAll(values: array): BitSet`

Adds every index in `values` and returns the set.

#### `remove(index: int): bool`

Removes `index`; returns whether it was set.

#### `toggle(index: int): BitSet`

Toggles `index` and returns the set, for chaining.

#### `has(index: int): bool`

True when `index` is set.

#### `union(other: BitSet): BitSet`

Returns a new set with the bits of both sets.

#### `intersection(other: BitSet): BitSet`

Returns a new set with the bits present in both sets.

#### `difference(other: BitSet): BitSet`

Returns a new set with the bits of this set that `other` lacks.

#### `isSubsetOf(other: BitSet): bool`

True when every bit of this set is set in `other`.

#### `equals(other: BitSet): bool`

True when both sets hold the same bits.

#### `count(): int`

Returns how many bits are set.

#### `size(): int`

Returns how many bits are set (alias for `count`).

#### `isEmpty(): bool`

True when no bit is set.

#### `clear(): BitSet`

Empties the set and returns it.

#### `toArray(): array`

Returns the set bits in ascending order.

#### `each(f: function): BitSet`

Calls `f(index)` for every set bit, ascending.

