# std.date

Civil dates as a class: `std.date` is the facade over the `std.date.Date`
class module and the `std.datetime` civil-date functions.

  import std.date.*;
  let d = Date(2024, 2, 29);
  d.addDays(1).iso()   // "2024-03-01"

`Date` is a class (§4.7), so an instance is a value with fields and methods
and can be passed to a function like any other value. `std.datetime` keeps
the free functions and the `DateTime` struct; `Date.toMap()` bridges the two.

## Functions

### `today(): any`

Returns today's civil date at the host offset.

### `fromEpoch(seconds: int): any`

Returns the civil date of an epoch second count.

## Constants and variables

### `Date`

let

The civil-date class, re-exported.

