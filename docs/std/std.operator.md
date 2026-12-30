# std.operator

Standard library: functional operators.

Imported as `import std.operator;` (qualified: `std.operator.itemgetter`),
`import std.operator.*;` (unqualified: `itemgetter`), `import std.operator as op;`
or `import { itemgetter, attrgetter } from std.operator;`.

Every binary or unary operator from the language has a function form here,
so it can be passed directly to `map`, `filter`, `reduce` or `sortBy`:

  ["a", "b", "c"].map(op.itemgetter(0))  // ["a", "b", "c"]
  collections.fold([1, 2, 3], op.add, 0) // 6
  op.attrgetter("name")(person)
  op.methodcaller("upper")("hello")      // "HELLO"

`itemgetter`, `attrgetter` and `methodcaller` answer callable closures.
`itemgetter(i, j)` answers an array of the selected positions, as in Python.
Dotted names are supported by `attrgetter` (for example `"address.city"`).

`methodcaller` dispatches on the built-in method vocabulary shared by the
engines (array, map, string and range), and falls back to indexing a plain
map whose entry under `name` is a callable. Oskel has no reflection
primitive to look up a method by a runtime string, so the dispatch is
explicit and works identically on the VM, AOT and WebAssembly.

Identity operators (`is_`, `isNot`) are intentionally absent: Oskel has no
object-identity primitive, so `==` is structural equality in every engine.
The module is pure Oskel over closures and operators, so VM, AOT and
WebAssembly agree by construction.

## Functions

### `eq(a: any, b: any): bool`

`a == b`.

### `ne(a: any, b: any): bool`

`a != b`.

### `lt(a: any, b: any): bool`

`a < b`.

### `le(a: any, b: any): bool`

`a <= b`.

### `gt(a: any, b: any): bool`

`a > b`.

### `ge(a: any, b: any): bool`

`a >= b`.

### `not_(a: any): bool`

`!a`.

### `truth(a: any): bool`

Python's `bool(a)`: false for nil, false, 0, 0.0, "" and empty containers.

### `add(a: any, b: any): any`

`a + b`.

### `sub(a: any, b: any): any`

`a - b`.

### `mul(a: any, b: any): any`

`a * b`.

### `truediv(a: any, b: any): double`

`double(a) / double(b)`: floating division even for two integers.

### `floordiv(a: int, b: int): int`

Python-style floor division: `a // b`, rounding toward negative infinity.

### `mod(a: any, b: any): any`

Python-style modulo: `a % b`, with the result carrying the sign of `b`
(`mod(-7, 2)` is `1`, not the truncated `-1` the `%` operator answers).

### `pow(a: any, b: any): any`

`a ** b`.

### `neg(a: any): any`

`-a`.

### `pos(a: any): any`

`+a`.

### `abs(a: any): any`

`abs(a)`: the magnitude of a number.

### `and_(a: int, b: int): int`

`a & b`.

### `or_(a: int, b: int): int`

`a | b`.

### `xor(a: int, b: int): int`

`a ^ b`.

### `invert(a: int): int`

`~a`.

### `lshift(a: int, b: int): int`

`a << b`.

### `rshift(a: int, b: int): int`

`a >> b`.

### `contains(container: any, item: any): bool`

`item in container`.

### `itemgetter(i: any, rest...: any): function`

A callable answering `target[i]` (or an array of items when given several indices).

### `attrgetter(name: string): function`

A callable answering `target.name`, with dotted paths such as `"address.city"`.

### `methodcaller(name: string, rest...: any): function`

A callable invoking `target.name(...args)` on its first argument, with up
to three bound extra arguments (Oskel has no argument-spread call syntax).
The built-in method names come from the engine's shared method vocabulary;
any other name indexes the receiver, so a plain map carrying a callable
under that name works too.

