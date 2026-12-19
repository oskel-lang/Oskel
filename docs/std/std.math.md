# std.math

Standard library: math.

Imported as `import std.math;` (qualified: `std.math.sqrt`),
`import std.math.*;` (unqualified: `sqrt`), or
`import { sqrt, pow } from std.math;` (selective).

A leading underscore marks a binding private: `_helper` below is not part
of the module's public surface and is not exported.

The primitives that need C++ (libm) are declared `native fn`: the name binds
to the host function of the same name, and the signature is checked at the
call site. Everything that can be written in Oskel (abs, min, max, clamp) is
plain Oskel, so the standard library is mostly Oskel.

## Functions

### `sqrt(x: double): double`

Returns the square root of `x`.

### `pow(base: double, exponent: double): double`

Raises `base` to `exponent`.

### `sin(x: double): double`

Returns the sine of `x`, in radians.

### `cos(x: double): double`

Returns the cosine of `x`, in radians.

### `tan(x: double): double`

Returns the tangent of `x`, in radians.

### `log(x: double): double`

Returns the natural logarithm of `x`.

### `exp(x: double): double`

Returns `e` raised to `x`.

### `floor(x: double): double`

Rounds `x` down to the nearest integer, as a `double`.

### `ceil(x: double): double`

Rounds `x` up to the nearest integer, as a `double`.

### `round(x: double): double`

Rounds `x` to the nearest integer, as a `double` (halves away from zero).

### `abs(x: any): any`

Returns the absolute value of `x`, keeping its type (`int` or `double`).

### `min(first: any, rest...: any): any`

Returns the smallest of the arguments.

### `max(first: any, rest...: any): any`

Returns the largest of the arguments.

### `clamp(x: any, lo: any, hi: any): any`

Limits `x` to the inclusive range `[lo, hi]`.

### `toRadians(angdeg: double): double`

Converts an angle in degrees to radians.

### `toDegrees(angrad: double): double`

Converts an angle in radians to degrees.

### `sign(x: any): int`

Returns `-1`, `0` or `1` for a negative, zero or positive `x`.

### `log2(x: double): double`

Returns the base-2 logarithm of `x`.

### `log10(x: double): double`

Returns the base-10 logarithm of `x`.

### `hypot(x: double, y: double): double`

Returns `sqrt(x * x + y * y)` without intermediate overflow.

### `lerp(a: double, b: double, t: double): double`

Linearly interpolates from `a` to `b` by `t` (`t = 0` is `a`, `t = 1` is `b`).

### `approxEqual(a: double, b: double, epsilon: double): bool`

True when `a` and `b` differ by at most `epsilon`.

### `isNaN(x: double): bool`

True when `x` is NaN.

### `isFinite(x: double): bool`

True when `x` is neither infinite nor NaN.

### `isInfinite(x: double): bool`

True when `x` is positive or negative infinity.

### `roundTo(x: double, digits: int): double`

Rounds `x` to `digits` decimal places.

### `gcd(a: int, b: int): int`

Returns the greatest common divisor of `a` and `b`.

### `lcm(a: int, b: int): int`

Returns the least common multiple of `a` and `b`.

## Constants and variables

### `PI`

const

The ratio of a circle circumference to its diameter.

### `E`

const

Euler's number, the base of the natural logarithm.

### `TAU`

const · `double`

A full turn in radians (`2 * PI`).

### `DEGREES_TO_RADIANS`

const · `double`

Multiplier from degrees to radians (`PI / 180`).

### `RADIANS_TO_DEGREES`

const · `double`

Multiplier from radians to degrees (`180 / PI`).

### `LN2`

const · `double`

The natural logarithm of 2.

### `LN10`

const · `double`

The natural logarithm of 10.

### `INFINITY`

let · `double`

Positive infinity.

### `NAN`

let · `double`

A quiet NaN.

