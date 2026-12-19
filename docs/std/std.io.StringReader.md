# std.io.StringReader

`std.io.StringReader` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.io.StringReader;` bind the
class itself instead of the module table (docs/language.md §18.6).

A forward-only cursor over a string.

  let r = StringReader("hello\nworld");
  r.readLine()   // "hello"
  r.readLine()   // "world"
  r.eof()        // true

## Classes

### `StringReader`

A reader over a string.

**Fields**

- `text: string` — The text being read.
- `pos: int` — The index of the next character to read.

**Methods**

#### `init(text: string): void`

Creates a reader over `text`, positioned at the start.

#### `eof(): bool`

True when every character has been consumed.

#### `position(): int`

Returns the current index, in characters.

#### `remaining(): int`

Returns how many characters are left.

#### `rest(): string`

Returns the text that has not been read yet.

#### `peek(): string`

Returns the next character without consuming it, or `""` at the end.

#### `readChar(): string`

Consumes and returns the next character, or `""` at the end.

#### `read(count: int): string`

Consumes and returns up to `count` characters.

#### `readLine(): string`

Consumes the rest of the current line, without its `\n`.

#### `readUntil(delimiter: string): string`

Reads up to `separator` and consumes it.

#### `readAll(): string`

Consumes and returns everything that is left.

#### `skip(count: int): int`

Skips up to `count` characters and returns how many it skipped.

#### `readWhile(pred: function): string`

Consumes the characters for which `pred` is true.

#### `skipWhile(pred: function): int`

Skips the characters for which `pred` is true and returns the count.

#### `readToken(): string`

Consumes the next run of non-whitespace characters.

#### `lines(): array`

Returns the remaining lines, consuming the reader.

