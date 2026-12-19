# std.collections.key

Internal key codec for the `std.collections` classes.

A collection that must tell `1` from `"1"` cannot index by the bare string
form: both render as `"1"`. This module tags the scalar type before it
renders the value, so the collection index distinguishes `int:1` from
`string:1`, `bool:true` from `string:true` and `nil` from `string:nil`. The
tag is private to the collection; a program still sees the original values
from `toArray()`, `keys()` and `entries()`.

Only the scalar keys a map literal accepts are valid here: `nil`, `bool`,
`int`, `float`, `double` and `string`. A container, a class instance or any
other value raises a runtime error naming its type, because a mutable key
would change its own index after insertion.

## Functions

### `encode(value: any): string`

Renders `value` as a type-tagged key for a collection index.

