# std.sqlite

Standard library: SQLite3.

Imported as `import std.sqlite;` (qualified: `sqlite.Database`),
`import std.sqlite.*;` (unqualified: `Database`), `import std.sqlite as db;`
or `import { Database } from std.sqlite;`.

The low-level C declarations live in `std/internal/sqlite_bindings.oskl`,
which `bindgen` generates from `bindings/sqlite/sqlite3_subset.h`. This
module is the hand-written layer over them: a `Database` class and a
`Statement` class over the portable primitive surface (maps, arrays,
closures, `defer` and `pcall`).

  let db = sqlite.Database(":memory:");
  db.exec("CREATE TABLE people (id INTEGER PRIMARY KEY, name TEXT)");
  db.run("INSERT INTO people (name) VALUES (?)", "Ada");
  for row in db.query("SELECT id, name FROM people") {
    print(row.id, row.name);
  }
  db.close();

A parameter is positional (`?`). The wrapper binds an `int`/`bool` as an
INTEGER, a `float`/`double` as a REAL, a `string` as TEXT, `nil` as NULL and
an array of bytes (`0..255`) as a BLOB. A column comes back as an `int`, a
`double`, a `string`, an array of bytes for a BLOB, or `nil`.

`query` returns every row as a map from the column name to the value; a
duplicate column name keeps the last one. `run` returns
`{changes, lastInsertRowId}` and expects a statement that produces no rows.
`prepare` returns a `Statement` for a step-by-step loop; `defer` its
`finalize` (or use `query`/`run`, which do it for you).

SQLite is a host library. The development engine links it when CMake finds
it; a native binary needs `oskel build --mode hosted --link-lib sqlite3`.
The freestanding image has no host, so a used `sqlite3_*` symbol is a build
error there, and WebAssembly has no SQLite binding at all. The module is
therefore VM/AOT-hosted only; it is not part of the portable surface.

## Classes

### `Database`

A connection. `Database(path)` opens read-write and creates the file;
`Database({path: path, flags: flags})` passes `sqlite3_open_v2` flags.

**Fields**

- `handle: ptr` — The raw `sqlite3 *` handle.
- `path: string` — The database path (`:memory:` for an in-memory database).

**Methods**

#### `init(options: any)`

Opens the database named in the options map (`path` or `:memory:`).

#### `error(): string`

Returns the last error message.

#### `exec(sql: string): int`

Runs one or more statements and returns the result code.

#### `prepare(sql: string): any`

Prepares a statement and returns the native handle.

#### `query(sql: string, params...): array`

Runs a query and returns its rows as maps.

#### `run(sql: string, params...): map`

Runs a statement and returns `{changes, lastInsertRowId}`.

#### `transaction(body: function): any`

Runs `body` inside a transaction, committing or rolling back.

#### `changes(): int`

Returns the rows changed by the last statement.

#### `totalChanges(): int`

Returns the rows changed since the connection opened.

#### `lastInsertRowId(): int`

Returns the rowid of the last insert.

#### `version(): string`

Returns the SQLite version text.

#### `versionNumber(): int`

Returns the SQLite version number.

#### `busyTimeout(ms: int): int`

Sets the busy timeout in milliseconds and returns the previous one.

#### `autocommit(): bool`

True when no transaction is open.

#### `errcode(): int`

Returns the last extended result code.

#### `extendedErrcode(): int`

Returns the extended result code of the last failure.

#### `extendedResultCodes(on: bool): int`

Enables or disables extended result codes; returns the previous setting.

#### `close(): void`

Closes the connection, finalising its statements.

### `Statement`

A prepared statement. Prefer `Database.query`/`run`; use this when the
rows need to be processed one at a time or the statement is reused.

**Fields**

- `db` — The connection that prepared the statement.
- `handle: ptr` — The raw `sqlite3_stmt *` handle.
- `sql: string` — The SQL text.

**Methods**

#### `init(db: Database, sql: string)`

Prepares `sql` on `db`.

#### `finalize(): void`

Finalises the statement.

#### `reset(): int`

Resets the statement so it can run again.

#### `clearBindings(): int`

Clears every bound parameter.

#### `parameterCount(): int`

Returns the number of parameters.

#### `columnCount(): int`

Returns the number of result columns.

#### `declType(index: int): any`

Returns the declared type of column `index`, or `nil`.

#### `bind(params: array): any`

Binds `params` positionally.

#### `set(index: int, value: any): any`

Binds one 1-based position.

#### `step(): int`

Advances the cursor; returns `SQLITE_ROW`, `SQLITE_DONE` or an error.

#### `row(): map`

Returns the current row as a map.

#### `columns(): array`

Returns the column names.

#### `value(index: int): any`

Returns the value of column `index` in the current row.

## Functions

### `open(path: string): Database`

Opens a database, creating it when missing.

### `openReadOnly(path: string): Database`

Opens an existing database read-only.

### `version(): string`

Returns the SQLite library version.

## Constants and variables

### `SQLITE_OK`

let

The success result code.

### `SQLITE_ROW`

let

A row is available.

### `SQLITE_DONE`

let

The statement finished.

### `SQLITE_INTEGER`

let

The INTEGER column type.

### `SQLITE_FLOAT`

let

The FLOAT column type.

### `SQLITE_TEXT`

let

The TEXT column type.

### `SQLITE_BLOB`

let

The BLOB column type.

### `SQLITE_NULL`

let

The NULL column type.

## C bindings

### `memcpy(dest: ptr, src: ptr, n: size_t): ptr`

