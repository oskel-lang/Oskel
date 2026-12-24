# std.time

Standard library: durations and clocks.

Imported as `import std.time;` (qualified: `std.time.seconds`),
`import std.time.*;` (unqualified: `seconds`), `import std.time as clock;`
or `import { Duration, Stopwatch } from std.time;`.

`std.datetime` owns the calendar: civil dates, wall-clock `DateTime`,
time zones as an offset and calendar arithmetic. `std.time` owns the
*duration* and the *clock*: a `Duration` is a signed span stored as whole
milliseconds, and `Stopwatch` measures elapsed monotonic time.

A qualified `import std.time;` binds the module name `time`, which shadows
the builtin `time()` in that module; use `epochSeconds()` for the epoch or
alias the import (`import std.time as clock;`).

  let timeout = seconds(30);
  let budget = minutes(5).minus(seconds(10));
  timeout.toString()            // "30s"
  budget.toString()             // "4m 50s"
  hours(36).iso()               // "P1DT12H"
  parse("1h 30m").toString()    // "1h 30m"

A `Duration` is immutable in practice: `plus`, `minus`, `times`,
`dividedBy`, `negated` and `abs` answer a new value, and `compare`/`equals`
compare two durations. `toString` writes the compact human form (`1d 2h 3m
4s 5ms`, omitting zero units) and `iso` writes the ISO 8601 form (`P1DT2H`,
`PT0.5S`). `parse`/`tryParse` accept both forms: `"1h30m"`, `"2.5s"`,
`"500ms"`, `"-1d 2h"`, `"P1DT2H3M4.5S"` and `"P2W"`.

`epochSeconds()` is `time()`: whole seconds since the Unix epoch, UTC.
`monotonicSeconds()` is `clock()`: a non-negative, non-decreasing clock for
measuring elapsed time. `since(start)` and `measure(body)` turn a
`monotonicSeconds()` reading into a `Duration`. The clock is monotonic, not
an epoch: never print one, and never compare one across processes.

  let start = monotonicSeconds();
  work();
  print(since(start).toString());

Sleeping is deliberately not here: `std.thread.pause(ms)` is the hosted
thread sleep, and a busy wait would burn a core on every target. The module
stays on the portable primitive surface (integer and floating arithmetic,
`str`/`double`, `time`, `clock`, `panic`, arrays and the bound methods every
engine shares), so it behaves identically on the development VM, under
`oskel build` and on WebAssembly.

## Classes

### `Duration`

A signed span of time, stored as whole milliseconds.

**Methods**

#### `init(milliseconds: int): void`

Builds a duration of `milliseconds`.

#### `inMilliseconds(): int`

The duration in whole milliseconds.

#### `inSeconds(): double`

The duration in seconds, possibly fractional.

#### `inMinutes(): double`

The duration in minutes, possibly fractional.

#### `inHours(): double`

The duration in hours, possibly fractional.

#### `inDays(): double`

The duration in days, possibly fractional.

#### `wholeSeconds(): int`

Whole seconds, truncated toward zero.

#### `wholeMinutes(): int`

Whole minutes, truncated toward zero.

#### `wholeHours(): int`

Whole hours, truncated toward zero.

#### `wholeDays(): int`

Whole days, truncated toward zero.

#### `plus(other: Duration): Duration`

Returns this duration plus `other`.

#### `minus(other: Duration): Duration`

Returns this duration minus `other`.

#### `times(factor: double): Duration`

Returns this duration scaled by `factor`.

#### `dividedBy(divisor: double): Duration`

Returns this duration divided by `divisor`.

#### `negated(): Duration`

Returns this duration with the opposite sign.

#### `abs(): Duration`

Returns this duration with a non-negative sign.

#### `isZero(): bool`

True when the duration is exactly zero.

#### `isNegative(): bool`

True when the duration is negative.

#### `compare(other: Duration): int`

Compares two durations: -1, 0 or 1.

#### `equals(other: Duration): bool`

True when both durations name the same span.

#### `toString(): string`

The compact human form: `1d 2h 3m 4s 5ms`, zero units omitted.

#### `iso(): string`

The ISO 8601 form: `P1DT2H3M4.5S`, `PT0.5S`; a week is written as days.

### `Stopwatch`

A stopwatch over the monotonic clock.

**Methods**

#### `init(): void`

Creates a stopped stopwatch at zero.

#### `start(): Stopwatch`

Starts the watch; starting a running watch does nothing.

#### `stop(): Stopwatch`

Stops the watch, keeping the elapsed time.

#### `reset(): Stopwatch`

Returns the watch to zero, stopped.

#### `restart(): Stopwatch`

Resets the watch and starts it.

#### `isRunning(): bool`

True while the watch is running.

#### `elapsedMilliseconds(): int`

The elapsed milliseconds, including the current running segment.

#### `elapsed(): Duration`

The elapsed time as a `Duration`.

#### `lap(): Duration`

The time since the previous lap (or since `start`), and starts a new lap.
A stopped watch answers its total elapsed time and stays stopped.

## Functions

### `milliseconds(n: int): Duration`

A duration of `n` milliseconds.

### `seconds(n: int): Duration`

A duration of `n` seconds.

### `minutes(n: int): Duration`

A duration of `n` minutes.

### `hours(n: int): Duration`

A duration of `n` hours.

### `days(n: int): Duration`

A duration of `n` days.

### `weeks(n: int): Duration`

A duration of `n` weeks.

### `fromSeconds(value: double): Duration`

A duration of `value` seconds, rounded to the nearest millisecond.

### `fromMinutes(value: double): Duration`

A duration of `value` minutes, rounded to the nearest millisecond.

### `fromHours(value: double): Duration`

A duration of `value` hours, rounded to the nearest millisecond.

### `fromDays(value: double): Duration`

A duration of `value` days, rounded to the nearest millisecond.

### `fromWeeks(value: double): Duration`

A duration of `value` weeks, rounded to the nearest millisecond.

### `zero(): Duration`

The zero duration.

### `tryParse(text: string): map`

Parses a duration, answering `{ok, value, error}` instead of raising.

### `parse(text: string): Duration`

Parses a duration or raises a `std.time:` runtime error.

### `isValid(text: string): bool`

True when `text` is a duration this module parses.

### `epochSeconds(): int`

Whole seconds since the Unix epoch, UTC (`time()`).

### `epochMillis(): int`

Whole milliseconds since the Unix epoch, UTC (`time() * 1000`).

### `monotonicSeconds(): double`

A non-negative, non-decreasing clock in seconds (`clock()`). It is monotonic,
not an epoch: use it only for elapsed time.

### `since(startSeconds: double): Duration`

The time elapsed since a `monotonicSeconds()` reading.

### `measure(body: function): Duration`

Runs `body` and returns how long it took on the monotonic clock.

## Constants and variables

### `MILLIS_PER_SECOND`

const

Milliseconds in one second.

### `MILLIS_PER_MINUTE`

const

Milliseconds in one minute.

### `MILLIS_PER_HOUR`

const

Milliseconds in one hour.

### `MILLIS_PER_DAY`

const

Milliseconds in one day.

### `MILLIS_PER_WEEK`

const

Milliseconds in one week.

### `SECONDS_PER_MINUTE`

const

Seconds in one minute.

### `SECONDS_PER_HOUR`

const

Seconds in one hour.

### `SECONDS_PER_DAY`

const

Seconds in one day.

