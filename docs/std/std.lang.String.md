# std.lang.String

`std.lang.String` is a class wrapper around Oskel's primitive `string`.

  import std.lang.String;
  let s = String("hello");
  s.upper().value()   // "HELLO"

It is portable over the primitive string surface and delegates the larger
text helpers to `std.strings`.

## Classes

### `String`

An immutable string value with a Java/Python-style method API.

**Fields**

- `text: string` — The underlying primitive text.

**Methods**

#### `init(value: any): void`

Creates a string. Non-string values are converted with `str`.

#### `value(): string`

Returns the underlying primitive text.

#### `toString(): string`

Alias for `value`.

#### `length(): int`

Returns the number of Unicode code points.

#### `byteLength(): int`

Returns the number of UTF-8 bytes.

#### `isEmpty(): bool`

Returns true when the text is empty.

#### `isBlank(): bool`

Returns true when the text is empty or contains only whitespace.

#### `charAt(index: int): string`

Returns the character at `index`, counting from the end for negatives.

#### `codePointAt(index: int): int`

Returns the Unicode code point at `index`.

#### `upper(): String`

Returns the text in upper case.

#### `lower(): String`

Returns the text in lower case.

#### `trim(): String`

Trims Unicode whitespace at both ends.

#### `trimStart(): String`

Trims Unicode whitespace at the start.

#### `trimEnd(): String`

Trims Unicode whitespace at the end.

#### `trimChars(chars: string): String`

Trims every character in `chars` at both ends.

#### `contains(needle: string): bool`

Returns true when this text contains `needle`.

#### `startsWith(prefix: string): bool`

Returns true when this text starts with `prefix`.

#### `endsWith(suffix: string): bool`

Returns true when this text ends with `suffix`.

#### `indexOf(needle: string): int`

Returns the first code-point index of `needle`, or `-1`.

#### `lastIndexOf(needle: string): int`

Returns the last code-point index of `needle`, or `-1`.

#### `indexOfAll(needle: string): array`

Returns every non-overlapping occurrence start.

#### `countOf(needle: string): int`

Counts non-overlapping occurrences of `needle`.

#### `concat(value: any): String`

Concatenates another value.

#### `replace(oldText: string, newText: string): String`

Replaces every occurrence of `oldText`.

#### `replaceFirst(oldText: string, newText: string): String`

Replaces the first occurrence of `oldText`.

#### `reversed(): String`

Reverses the text by Unicode code point.

#### `repeat(count: int): String`

Returns `count` repetitions.

#### `substring(start: int, end: int): String`

Returns a substring by code-point range.

#### `slice(start: int, end: int): String`

Returns a substring by code-point range.

#### `split(separator: any): array`

Splits on `separator`; omits separator to split whitespace.

#### `words(): array`

Splits whitespace runs and returns a new array of strings.

#### `lines(): array`

Returns the text split at line boundaries.

#### `chars(): array`

Returns the characters as an array of strings.

#### `padStart(width: int, fill: string): String`

Pads the start to `width` code points.

#### `padEnd(width: int, fill: string): String`

Pads the end to `width` code points.

#### `padBoth(width: int, fill: string): String`

Pads both sides to `width` code points.

#### `truncate(width: int, ellipsis: string): String`

Truncates the text with `ellipsis`.

#### `stripPrefix(prefix: string): String`

Removes `prefix` when present.

#### `stripSuffix(suffix: string): String`

Removes `suffix` when present.

#### `capitalize(): String`

Upper-cases the first character.

#### `title(): String`

Applies title case to whitespace-separated words.

#### `join(parts: array): string`

Joins `parts` with this text as the separator.

#### `equals(other: any): bool`

Compares exactly with another value.

#### `compare(other: String): int`

Compares by lexicographic code-point order.

#### `compareIgnoreCase(other: String): int`

Compares after Unicode case folding.

