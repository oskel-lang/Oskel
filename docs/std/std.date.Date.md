# std.date.Date

`std.date.Date` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.date.Date;` bind the class
itself instead of the module table (docs/language.md §18.6).

A civil calendar day with methods. The value stays interoperable with
`std.datetime`: `toMap()` answers the plain struct the free functions take.

  let d = Date(2024, 2, 29);
  d.addDays(1).iso()   // "2024-03-01"

## Classes

### `Date`

A civil calendar day (year, month, day).

**Fields**

- `year: int` — The year.
- `month: int` — The month, 1 through 12.
- `day: int` — The day of the month, 1 through 31.

**Methods**

#### `init(year: int, month: int, day: int): void`

Creates a date, validating the day against the month.

#### `toMap(): map`

Returns the `std.datetime` civil-date struct.

#### `iso(): string`

Returns the ISO-8601 text (`2024-02-29`).

#### `format(pattern: string): string`

Formats the date with a `std.datetime` pattern.

#### `addDays(count: int): Date`

Returns the date shifted by `count` days.

#### `addMonths(count: int): Date`

Returns the date shifted by `count` months, clamping the day.

#### `addYears(count: int): Date`

Returns the date shifted by `count` years, clamping the day.

#### `weekday(): int`

Returns the weekday (`0` is Sunday).

#### `weekdayName(): string`

Returns the weekday name.

#### `monthName(): string`

Returns the month name.

#### `dayOfYear(): int`

Returns the 1-based day of the year.

#### `isoWeek(): int`

Returns the ISO-8601 week number.

#### `isoWeekYear(): int`

Returns the ISO-8601 week-numbering year.

#### `startOfMonth(): Date`

Returns the first day of the month.

#### `endOfMonth(): Date`

Returns the last day of the month.

#### `daysUntil(other: Date): int`

Returns the signed number of days until `other`.

#### `compare(other: Date): int`

Returns `-1`, `0` or `1` by date order.

#### `isBefore(other: Date): bool`

True when this date is before `other`.

#### `isAfter(other: Date): bool`

True when this date is after `other`.

#### `isSameDay(other: Date): bool`

True when both dates are the same day.

#### `equals(other: Date): bool`

True when both dates are the same day.

