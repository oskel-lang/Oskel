# std.io.StringWriter

`std.io.StringWriter` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.io.StringWriter;` bind the
class itself instead of the module table (docs/language.md §18.6).

Concatenates `chunks[lo:hi]` with a balanced tree, so `k` chunks cost
O(total * log k) instead of O(total * k) when the prefix is copied per write.

## Classes

### `StringWriter`

A growable text buffer. Writes never re-scan the accumulated text; `toString`
concatenates the chunks with a balanced tree.

let w = StringWriter();
w.write("a").writeln("b");
w.toString()   // "a\nb\n"

**Fields**

- `chunks: array` — The pieces written so far.
- `count: int` — The total character count.

**Methods**

#### `init(): void`

Creates an empty writer.

#### `write(s: string): StringWriter`

Appends `s` and returns the writer, so calls chain.

#### `writeln(s: string): StringWriter`

Appends `s` followed by `\n` and returns the writer.

#### `writeAll(xs: array): StringWriter`

Appends every element of `xs` and returns the writer.

#### `writeLines(xs: array): StringWriter`

Appends every element of `xs` followed by `\n` and returns the writer.

#### `size(): int`

Returns the number of characters written.

#### `isEmpty(): bool`

True when nothing has been written.

#### `toString(): string`

Returns everything written so far.

#### `clear(): StringWriter`

Drops everything written and returns the writer.

