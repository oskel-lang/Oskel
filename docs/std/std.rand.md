# std.rand

Standard library: randomness, sampling and distributions.

Imported as `import std.rand;` (qualified: `std.rand.pick`),
`import std.rand.*;` (unqualified: `pick`), `import std.rand as rnd;` or
`import { shuffle, sample } from std.rand;`.

The module is named `rand`, not `random`, because a qualified import also
binds the last path segment as a short alias, and a module named `random`
would shadow the `random()` builtin for every program that imports it. The
`random()`/`seed()` builtins stay the source of the stream: everything here
draws from the same `mt19937_64` generator, so a seeded program reproduces
its sequence identically on the development VM, `oskel build` and
WebAssembly.

Two conventions are worth stating up front:

  - Every function that reorders or selects allocates a new array. The
    caller's array is never modified, matching `std.collections.sort` and
    `reverse`.
  - `uniform` is half-open, `[low, high)`, like `random()`. `chance(p)` is
    the boolean form: `p <= 0` never draws and `p >= 1` always answers true,
    so a probability outside the unit interval clamps instead of raising.

`normal` and `exponential` are the only entry points that depend on `libm`
(`sqrt`, `log`, `cos`). Their exact bits follow the platform's `libm`, as
the transcendental builtins do, so a program that needs a bit-for-bit
repeatable value draws a `uniform` instead. The other entry points use only
integer arithmetic and the generator, so they agree by construction.

Every entry point that can refuse validates its input and raises a runtime
error naming the function (`rand.pick: the array is empty`).

## Functions

### `uniform(low: double, high: double): double`

Returns a random `double` in `[low, high)`.

### `chance(p: double): bool`

True with probability `p`.

### `pick(xs: array): any`

Returns a random element, or `nil` for an empty array.

### `pickOr(xs: array, fallback: any): any`

Returns a random element, or `fallback` for an empty array.

### `shuffle(xs: array): array`

Returns a shuffled copy.

### `sample(xs: array, count: int): array`

Returns `count` distinct elements in random order.

### `sampleWithReplacement(xs: array, count: int): array`

Returns `count` elements drawn with replacement.

### `weighted(xs: array, weights: array): any`

Returns an element with probability proportional to its weight.

### `normal(mean: double, stddev: double): double`

Returns a normally distributed value with the given mean and standard deviation.

### `exponential(rate: double): double`

Returns an exponentially distributed value with the given rate.

