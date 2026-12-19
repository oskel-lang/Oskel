# std.decimal.BigDecimal

Standard library: arbitrary-precision decimal arithmetic.

`std.decimal.BigDecimal` is a class module: its PascalCase file name is the
class, so `import std.decimal.BigDecimal;` binds the constructor.

The API follows Java's `java.math.BigDecimal`: the value is an arbitrary
precision signed integer (the *unscaled* value) plus a 32-bit scale, and the
represented number is `unscaled * 10^-scale`. Addition, subtraction and
multiplication are exact. Division is exact when it terminates; otherwise
call `divide(divisor, scale, roundingMode)` with one of the Java rounding
modes (`UP`, `DOWN`, `CEILING`, `FLOOR`, `HALF_UP`, `HALF_DOWN`,
`HALF_EVEN`, `UNNECESSARY`).

The implementation is pure Oskel over arrays, strings, loops and closures.
The big integer uses base-10 limbs in little-endian order, so parsing and
formatting are exact and the same code runs on the VM, under `oskel build`
and on WebAssembly. There is no `double` in the representation.

## Classes

### `BigDecimal`

An arbitrary-precision decimal number.

**Methods**

#### `init(value: any): void`

Parses `value` (a string, an int or a double) into a decimal.

#### `scale(): int`

Returns the number of digits after the decimal point.

#### `precision(): int`

Returns the number of significant digits.

#### `signum(): int`

Returns `-1`, `0` or `1`.

#### `negate(): BigDecimal`

Returns the value with the opposite sign.

#### `abs(): BigDecimal`

Returns the absolute value.

#### `add(other: any): BigDecimal`

Returns `self + other` exactly.

#### `subtract(other: any): BigDecimal`

Returns `self - other` exactly.

#### `multiply(other: any): BigDecimal`

Returns `self * other` exactly.

#### `divide(divisor: any, rest...: any): BigDecimal`

Returns `self / divisor`, rounding to the requested scale.

#### `divideToIntegralValue(divisor: any): BigDecimal`

Returns the integer part of the division.

#### `remainder(divisor: any): BigDecimal`

Returns the remainder of the division.

#### `setScale(targetScale: int, rest...: any): BigDecimal`

Returns the value at `targetScale`, rounding when it must drop digits.

#### `round(targetScale: int, mode: any): BigDecimal`

Rounds to `targetScale` with the given mode.

#### `stripTrailingZeros(): BigDecimal`

Returns the value without trailing fractional zeros.

#### `compareTo(other: any): int`

Returns `-1`, `0` or `1` by numeric order.

#### `equals(other: any): bool`

True when the two values are numerically equal.

#### `pow(exponent: any): BigDecimal`

Returns `self` raised to a non-negative integer power.

#### `doubleValue(): double`

Returns the nearest `double`.

#### `intValue(): int`

Returns the truncated `int`.

#### `toPlainString(): string`

Renders the value without an exponent.

#### `toString(): string`

Renders the value in canonical form.

