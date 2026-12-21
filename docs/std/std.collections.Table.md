# std.collections.Table

`std.collections.Table` is a class module: one file, one public class. The
PascalCase file name is what makes `import std.collections.Table;` bind the
class itself instead of the module table (docs/language.md §18.6).

A table indexed by a row key and a column key.

  import std.collections.Table;

  let t = Table();
  t.put("north", "q1", 10).put("north", "q2", 20);
  t.put("south", "q1", 30);
  t.get("north", "q2")       // 20
  t.row("north")             // [["q1", 10], ["q2", 20]]
  t.column("q1")             // [["north", 10], ["south", 30]]
  t.cells()                  // [["north", "q1", 10], ...]

Row and column keys are type-tagged scalars, so `1` and `"1"` are different.
Only scalar keys are accepted; a container or class instance raises a
runtime error. Values may be any value, including `nil`.

A row or column exists only while it has at least one cell, so removing the
last cell in a row or column removes its key too. `row` and `column` answer
copies of `[key, value]` pairs in the table's own row/column order.

## Classes

### `Table`

A row/column table with type-tagged scalar keys.

**Methods**

#### `init(): void`

Creates an empty table.

#### `put(row: any, column: any, value: any): Table`

Stores `value` at `(row, column)` and returns the table.

#### `get(row: any, column: any): any`

Returns the value at `(row, column)`, or `nil` when absent.

#### `getOr(row: any, column: any, fallback: any): any`

Returns the value at `(row, column)`, or `fallback` when absent.

#### `has(row: any, column: any): bool`

True when `(row, column)` holds a cell.

#### `contains(row: any, column: any): bool`

Alias of `has`.

#### `remove(row: any, column: any): bool`

Removes one cell; returns whether it was present.

#### `removeRow(row: any): bool`

Removes every cell in `row`; returns whether the row existed.

#### `removeColumn(column: any): bool`

Removes every cell in `column`; returns whether the column existed.

#### `row(row: any): array`

Returns the `[column, value]` cells in `row`, or `[]`.

#### `rowEntries(row: any): array`

Alias of `row`.

#### `column(column: any): array`

Returns the `[row, value]` cells in `column`, or `[]`.

#### `columnEntries(column: any): array`

Alias of `column`.

#### `rowKeys(): array`

Returns the row keys in first-seen order.

#### `columnKeys(): array`

Returns the column keys in first-seen order.

#### `cells(): array`

Returns every `[row, column, value]` cell in row/column order.

#### `cellSet(): array`

Alias of `cells`, for callers used to `Table.cellSet`.

#### `rowSize(row: any): int`

How many cells the row holds.

#### `columnSize(column: any): int`

How many cells the column holds.

#### `rowCount(): int`

How many rows have at least one cell.

#### `columnCount(): int`

How many columns have at least one cell.

#### `size(): int`

Returns how many cells the table holds.

#### `isEmpty(): bool`

True when the table holds no cells.

#### `each(f: function): Table`

Calls `f(row, column, value)` for every cell in row/column order.

#### `transpose(): Table`

Returns a new table with rows and columns exchanged.

#### `clear(): Table`

Empties the table and returns it.

