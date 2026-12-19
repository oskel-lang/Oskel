# std.datetime

Standard library: dates and time.

Imported as `import std.datetime;` (qualified: `std.datetime.now`),
`import std.datetime.*;` (unqualified: `now`), `import std.datetime as dt;`
or `import { now, Date } from std.datetime;`.

A `Date` is a civil calendar day (year, month, day) and a `DateTime` adds a
wall-clock time (hour, minute, second) plus a UTC offset in minutes. Both are
plain structs, so a value is an ordinary map: it prints, compares and nests
in a collection like any other. The module is pure Oskel over the portable
primitive surface (integer arithmetic, `str`, `int`, `len`, indexing,
`panic`), so it behaves identically on the development VM and under
`oskel build` on every AOT target.

All arithmetic is done on the proleptic Gregorian calendar through the
"days from civil" algorithm (Howard Hinnant), which is exact for every year
this library can represent. The clock is read from the `time()` builtin
(whole seconds since the Unix epoch, UTC); a `DateTime` carries the UTC
offset as data, so `local`/`utc` never consult a timezone database.

## Structs

### `Date`

A calendar date: `year`, `month` and `day`.

**Fields**

- `year: int`
- `month: int`
- `day: int`

### `DateTime`

A calendar date and a time of day: `year`, `month`, `day`, `hour`, `minute`, `second`.

**Fields**

- `year: int`
- `month: int`
- `day: int`
- `hour: int`
- `minute: int`
- `second: int`
- `offset: int`

## Functions

### `daysInMonth(year: int, month: int): int`

Returns the number of days in `month` of `year`.

### `isLeapYear(year: int): bool`

True when `year` is a leap year.

### `date(year: int, month: int, day: int): Date`

Builds a `Date`; out-of-range fields raise.

### `datetime(year: int, month: int, day: int, rest...: int): DateTime`

Builds a `DateTime`; the time components follow the date.

### `toDays(d: any): int`

Returns the day number since 1970-01-01.

### `fromDays(days: int): Date`

Builds a `Date` from a day number since 1970-01-01.

### `toSeconds(dt: any): int`

Returns the seconds since 1970-01-01 00:00:00.

### `toEpoch(dt: any): int`

Returns the Unix epoch seconds of a date or date-time.

### `fromEpoch(seconds: int, rest...: int): DateTime`

Builds a `DateTime` from Unix epoch seconds (an optional offset follows).

### `now(rest...: int): DateTime`

Returns the current local date and time (an optional offset follows).

### `today(rest...: int): Date`

Returns the current local date.

### `toOffset(dt: any, offset: int): DateTime`

Returns `dt` in the fixed UTC offset `offset`, in minutes.

### `toUtc(dt: any): DateTime`

Returns `dt` in UTC.

### `addDays(d: any, count: int): any`

Returns `d` shifted by `count` days.

### `addMonths(d: any, count: int): any`

Returns `d` shifted by `count` months, clamping the day to the target month.

### `addYears(d: any, count: int): any`

Returns `d` shifted by `count` years, clamping the day to the target month.

### `addSeconds(dt: any, count: int): DateTime`

Returns `dt` shifted by `count` seconds.

### `addMinutes(dt: any, count: int): DateTime`

Returns `dt` shifted by `count` minutes.

### `addHours(dt: any, count: int): DateTime`

Returns `dt` shifted by `count` hours.

### `daysBetween(a: any, b: any): int`

Returns the signed number of days from `a` to `b`.

### `secondsBetween(a: any, b: any): int`

Returns the signed number of seconds from `a` to `b`.

### `compare(a: any, b: any): int`

Returns `-1`, `0` or `1` by instant order.

### `isBefore(a: any, b: any): bool`

True when `a` is before `b`.

### `isAfter(a: any, b: any): bool`

True when `a` is after `b`.

### `isSameDay(a: any, b: any): bool`

True when both instants fall on the same civil day.

### `weekday(d: any): int`

Returns the ISO weekday of `d` (1 is Monday, 7 is Sunday).

### `weekdayName(d: any): string`

Returns the English name of the weekday of `d`.

### `monthName(d: any): string`

Returns the English name of the month of `d`.

### `startOfDay(dt: any): DateTime`

Returns `dt` at midnight at the same offset.

### `endOfDay(dt: any): DateTime`

Returns `dt` at 23:59:59 on the same day, at the same offset.

### `startOfMonth(d: any): any`

Returns the first day of the month, keeping the time for a `DateTime`.

### `endOfMonth(d: any): any`

Returns the last day of the month, keeping the time for a `DateTime`.

### `dayOfYear(d: any): int`

Returns the 1-based day of the year of `d`.

### `isoWeek(d: any): int`

Returns the ISO-8601 week number of `d`.

### `isoWeekYear(d: any): int`

Returns the ISO-8601 week-numbering year of `d`.

### `iso(value: any): string`

Returns the ISO-8601 text of a date or date-time.

### `isoLocal(dt: any): string`

Returns the ISO-8601 text of `dt` without a zone suffix.

### `format(value: any, pattern: string): string`

Formats `value` with the `pattern` tokens (`yyyy`, `MM`, `dd`, `HH`, `mm`, `ss`).

### `parse(text: string): any`

Parses an ISO-8601 date or date-time; invalid text raises.

### `isValid(text: string): bool`

True when `text` is an accepted ISO-8601 date or date-time.

### `tryParse(text: string): map`

Returns `{ok, value, error}` instead of raising on invalid text.

