# std.stats

Standard library: descriptive statistics.

Imported as `import std.stats;` (qualified: `std.stats.mean`),
`import std.stats.*;` (unqualified: `mean`), `import std.stats as st;` or
`import { mean, median } from std.stats;`.

The module answers the questions one asks of a sample: where its centre is
(`mean`, `median`, `mode`), how far it spreads (`variance`, `stddev`,
`span`, `iqr`), where a value sits in it (`quantile`, `percentile`,
`quartiles`) and how the values are distributed (`frequency`, `histogram`).
`covariance` and `correlation` describe two paired samples.

The width of a sample is spelled `span` rather than `range`, because `range`
is a language builtin (`range(5)`) and an exported name would shadow it for
every program that imports this module unqualified.

Two conventions are worth stating up front, because the same names mean
different things in different libraries:

  - `variance` and `stddev` are the **population** formulas (divide by `n`).
    `varianceSample` and `stddevSample` are the **sample** formulas (divide
    by `n - 1`). Both are provided instead of a flag so a call site reads
    which one it meant.
  - A quantile uses **linear interpolation between the closest ranks**, the
    method NumPy selects by default and Excel spells `PERCENTILE.INC`.
    `quantile(xs, 0.5)` is the median, so an even-sized sample averages its
    two middle values and the result is a `double` even when the elements
    are `int`.

Every numeric entry point validates its input and raises a runtime error
naming the function (`stats.mean: the array is empty`) instead of failing
later inside an operator, and an empty sample is an error everywhere except
`frequency`, whose answer is simply `[]` (there are no values to count).

The module is written over the portable primitive surface (indexing,
`len`, `type`, `floor`, `sqrt`, `push`, `sorted`, `panic`, `for ... in` and
the operators), so the development VM, `oskel build` and WebAssembly produce
the same numbers. Arithmetic is `double`, like Java's statistics libraries,
so a very large `int` (above 2^53) loses precision in the accumulator.

## Functions

### `mean(xs: array): double`

Returns the arithmetic mean.

### `median(xs: array): double`

Returns the middle value (the average of the two middle values for an even count).

### `mode(xs: array): any`

Returns the most frequent value, or `nil` for an empty array.

### `modes(xs: array): array`

Returns every value tied for the highest frequency.

### `variance(xs: array): double`

Returns the population variance.

### `varianceSample(xs: array): double`

Returns the sample variance (divides by `n - 1`).

### `stddev(xs: array): double`

Returns the population standard deviation.

### `stddevSample(xs: array): double`

Returns the sample standard deviation.

### `span(xs: array): double`

Returns `max - min`.

### `quantile(xs: array, q: double): double`

Returns the `q` quantile (`0..1`), interpolating between neighbours.

### `percentile(xs: array, p: double): double`

Returns the `p` percentile (`0..100`).

### `quartiles(xs: array): array`

Returns `[q1, q2, q3]`.

### `iqr(xs: array): double`

Returns the interquartile range (`q3 - q1`).

### `frequency(xs: array): array`

Returns `{value, count}` pairs, most frequent first.

### `histogram(xs: array, bins: int): array`

Returns `bins` equal-width buckets over the range.

### `covariance(xs: array, ys: array): double`

Returns the population covariance of two equal-length arrays.

### `correlation(xs: array, ys: array): double`

Returns the Pearson correlation coefficient of two equal-length arrays.

