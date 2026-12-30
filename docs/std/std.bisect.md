# std.bisect

Standard library: binary search and insertion on sorted arrays.

Imported as `import std.bisect;` (qualified: `std.bisect.bisectLeft`),
`import std.bisect.*;` (unqualified: `bisectLeft`), `import std.bisect as bs;`
or `import { bisectLeft, insortRight } from std.bisect;`.

The array must be sorted in ascending order by the same comparison the
search uses. `bisectLeft` answers the first insertion point that keeps the
order, `bisectRight` the last one:

  let xs = [1, 2, 2, 2, 3];
  bisectLeft(xs, 2)     // 1
  bisectRight(xs, 2)    // 4
  bisect(xs, 2)         // 4 (alias of bisectRight)
  insortLeft(xs, 2); xs // [1, 2, 2, 2, 2, 3]

`insort*` inserts in place with `array.insert` (O(n)), so the binary search
finds the position in O(log n) and the insertion pays for the shift.

The `*By` variants take a `key` function applied to each array element, not
to the searched value, matching Python 3.10's `key=` argument: `x` is
already a comparison key. Pass `key(record)` as `x` to search a record.

Every function is pure Oskel over indexing, `<`/`<=` and `array.insert`, so
the VM, the AOT binary and WebAssembly agree by construction.

## Functions

### `bisectLeft(xs: array, x: any): int`

First insertion point for `x` in the sorted array `xs`, keeping equal items to the right.

### `bisectRight(xs: array, x: any): int`

Last insertion point for `x` in the sorted array `xs`, keeping equal items to the left.

### `bisect(xs: array, x: any): int`

Alias of `bisectRight`, as in Python.

### `bisectLeftBy(xs: array, x: any, key: function): int`

`bisectLeft` where each element of `xs` is compared through `key`; `x` is already a key value.

### `bisectRightBy(xs: array, x: any, key: function): int`

`bisectRight` where each element of `xs` is compared through `key`; `x` is already a key value.

### `insortLeft(xs: array, x: any): void`

Insert `x` into `xs` at the leftmost position that keeps the order.

### `insortRight(xs: array, x: any): void`

Insert `x` into `xs` at the rightmost position that keeps the order.

### `insort(xs: array, x: any): void`

Alias of `insortRight`, as in Python.

### `insortLeftBy(xs: array, x: any, key: function): void`

`insortLeft` with `key` applied to each element of `xs`. `x` is an item, and
the position is the one `key(x)` earns: the array stays ordered by the key,
so `insortRightBy(xs, item, key)` never has to build a key-only value.

### `insortRightBy(xs: array, x: any, key: function): void`

`insortRight` with `key` applied to each element of `xs`; `x` is an item.

