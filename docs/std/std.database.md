# std.database

Standard library: the database API (JDBC-style).

Imported as `import std.database;` (qualified: `database.connect`),
`import std.database.*;` (unqualified: `connect`), `import std.database as
db;` or `import { connect, DbError } from std.database;`.

The module is the *contract* between a program and a database driver, not a
driver itself: `Driver`, `Connection`, `Statement` and `ResultSet` are
abstract classes, and a driver module extends the first three. `std.database`
owns the whole public surface -- URLs, the driver registry, transactions,
batching, errors, `ResultSet` -- so a driver implements only a small set of
primitives:

  Connection: _prepare, _begin, _commit, _rollback, _close, _meta
  Statement:  _bindOne, _clearBindings, _parameterCount, _columns, _meta,
              _step, _row, _reset, _finalize, _changes, _lastInsertId
  Driver:     name, version, schemes, open

A primitive is **total**: it never raises, it returns `{ok, value, error}`.
That is what lets the base classes offer both forms of every operation -- the
raising one (`query`, `run`, `prepare`) and the structured one (`tryQuery`,
`tryRun`, `tryPrepare`). The raising form panics with the message; the code,
the SQLSTATE and the driver are available through `lastError()` and through
the `try*` result.

  import std.database;
  import std.database.sqlite;      // registers the driver at import

  fn main(): void {
    let conn = database.connect("sqlite::memory:");
    defer { conn.close(); }

    conn.exec("CREATE TABLE people (id INTEGER PRIMARY KEY, name TEXT NOT NULL)");
    conn.run("INSERT INTO people (name) VALUES (?)", "Ada");

    for row in conn.all("SELECT id, name FROM people") {
      print(row.id, row.name);
    }

    let rs = conn.query("SELECT id, name FROM people WHERE id > ?", 0);
    defer { rs.close(); }
    while (rs.next()) {
      print(rs.get("id"), rs.get(0), rs.row());
    }

    let outcome = conn.tryRun("INSERT INTO people (name) VALUES (?)", nil);
    if (!outcome.ok && outcome.error.isUniqueViolation()) {
      print(outcome.error.sqlState);   // "23505"
    }
  }

A statement is positional: `?` (or `?1`, `?2`) for SQLite, translated to
`$1`, `$2` by a driver whose engine uses that spelling. `bind(array)` fills
every parameter in order and `set(index, value)` changes one; the index is
**0-based**, like every other Oskel index. `std.sql.bindNamed` turns named
parameters into positional ones, and its `{sql, params}` result can be passed
straight to `query`/`run`/`exec`:

  let q = sql.bindNamed("SELECT * FROM people WHERE id = :id", {":id": 1});
  let rows = conn.all(q);

The types a driver binds are the portable ones: `nil` is NULL, `bool` a
boolean, `int` an integer, `float`/`double` a real, `string` text and an
array of bytes (`0..255`) a blob. A column comes back as one of those; a
driver may return a string for a date, a decimal or a UUID and document it.

The module is pure Oskel over the portable primitive surface (classes,
maps, arrays, closures, `pcall`, `panic`, `error` and `std.url`), so it runs
identically on the development VM, under `oskel build` and on WebAssembly.
Only a driver is hosted: `std.database.sqlite` needs SQLite3 and fails with
exit 65 on a freestanding or WebAssembly target.

A `Connection` is not thread-safe, like a JDBC connection. Use one per
worker and synchronise the registry (`register` is meant for module load,
not for concurrent calls).

## Classes

### `DbError`

A driver failure: message, code, SQLSTATE, operation and cause.

**Fields**

- `message: string` — The driver message.
- `code: int` — The driver-specific code.
- `sqlState: string` — The SQLSTATE name, when the driver reports one.
- `driver: string` — The driver name.
- `operation: string` — The operation that failed.
- `retryable: bool` — True when the driver marks the failure retryable.
- `cause: any` — The underlying value, when the driver kept one.

**Methods**

#### `init(options: any)`

Builds an error from an options map (`message`, `sqlState`, `code`).

#### `isConstraint(): bool`

True for a constraint violation (`23xxx`).

#### `isUniqueViolation(): bool`

True for a unique violation (`23505`).

#### `isConnectionError(): bool`

True for a connection error (`08xxx`).

#### `isRetryable(): bool`

True for a serialization failure or a deadlock.

#### `isUnsupported(): bool`

True when the driver does not support the operation.

#### `toString(): string`

Renders the message, with the SQLSTATE when present.

### `ResultSet`

A forward-only cursor over a statement's rows.

**Methods**

#### `init(stmt: any, owns: bool, prefetched: any)`

Wraps a statement (the runtime calls this).

#### `next(): bool`

Advances to the next row; false at the end.

#### `row(): map`

Returns the current row as a map.

#### `get(key: any): any`

Returns the column at `key` (a name or a 1-based index) in the current row.

#### `rows(): array`

Reads every remaining row into an array.

#### `columns(): array`

Returns the column names.

#### `meta(): array`

Returns the column metadata.

#### `each(body: function): void`

Runs `body` on every remaining row.

#### `lastError(): any`

Returns the last structured error, or `nil`.

#### `isClosed(): bool`

True after `close`.

#### `close(): void`

Closes the cursor.

### `Statement`

A prepared statement: binding, stepping and metadata.

**Methods**

#### `init(conn: any, sql: string)`

Prepares `sql` on `conn`.

#### `sql(): string`

Returns the SQL text.

#### `isClosed(): bool`

True after `close`.

#### `lastError(): any`

Returns the last structured error, or `nil`.

#### `parameterCount(): int`

Returns how many parameters the statement takes.

#### `columnCount(): int`

Returns how many columns the result has.

#### `columns(): array`

Returns the column names.

#### `meta(): array`

Returns the column metadata.

#### `bind(values: array): void`

Binds every parameter from `values`.

#### `tryBind(values: array): map`

Returns `{ok, value, error}` instead of raising.

#### `set(index: int, value: any): void`

Binds one 1-based parameter.

#### `trySet(index: int, value: any): map`

Returns `{ok, value, error}` for one binding.

#### `clearBindings(): void`

Clears every binding.

#### `tryClearBindings(): map`

Returns `{ok, value, error}` for the clear.

#### `reset(): void`

Resets the statement so it can run again.

#### `tryReset(): map`

Returns `{ok, value, error}` for the reset.

#### `step(): bool`

Runs the statement one step; true when a row is available.

#### `tryStep(): map`

Returns `{ok, value, error}` for one step.

#### `row(): map`

Returns the current row as a map.

#### `tryRow(): map`

Returns `{ok, value, error}` for the current row.

#### `query(): ResultSet`

Runs the statement and returns its `ResultSet`.

#### `execute(): bool`

Runs a statement that returns no rows.

#### `getResultSet(): any`

Returns the current `ResultSet`, or `nil`.

#### `getUpdateCount(): int`

Returns the rows changed by the last execution.

#### `update(): map`

Runs the statement and returns `{changes, lastInsertId}`.

#### `tryUpdate(): map`

Returns `{ok, value, error}` for the update.

#### `generatedKeys(): array`

Returns the generated keys, when the driver provides them.

#### `addBatch(values: array): void`

Adds one parameter set to the batch.

#### `clearBatch(): void`

Drops every batched parameter set.

#### `executeBatch(): array`

Runs the batch and returns one result per set.

#### `close(): void`

Closes the statement.

### `Connection`

A driver connection: prepare, transactions and metadata.

**Fields**

- `driver: string` — The driver that opened the connection.

**Methods**

#### `init(driver: string, url: map, options: map)`

Opens `url` through the named driver (the runtime calls this).

#### `url(): string`

Returns the URL text, with the password redacted.

#### `isClosed(): bool`

True after `close`.

#### `lastError(): any`

Returns the last structured error, or `nil`.

#### `inTransaction(): bool`

True while a transaction is open.

#### `prepare(sql: string): Statement`

Prepares `sql`; a failure raises.

#### `tryPrepare(sql: string): map`

Returns `{ok, value, error}` instead of raising.

#### `query(sql: any, params...: any): ResultSet`

Runs a query and returns its `ResultSet`.

#### `tryQuery(sql: any, params...: any): map`

Returns `{ok, value, error}` for the query.

#### `all(sql: any, params...: any): array`

Runs a query and returns every row as an array of maps.

#### `run(sql: any, params...: any): map`

Runs a statement and returns `{changes, lastInsertId}`.

#### `tryRun(sql: any, params...: any): map`

Returns `{ok, value, error}` for the run.

#### `exec(sql: any, params...: any): int`

Runs a statement and returns the number of changed rows.

#### `begin(): void`

Opens a transaction.

#### `commit(): void`

Commits the open transaction.

#### `rollback(): void`

Rolls the open transaction back.

#### `transaction(body: function): any`

Runs `body` in a transaction, committing or rolling back.

#### `autocommit(): bool`

True when every statement commits on its own.

#### `setAutocommit(on: bool): void`

Turns autocommit on or off.

#### `isolation(): string`

Returns the isolation level name.

#### `setIsolation(level: string): void`

Sets the isolation level.

#### `savepoint(name: string): void`

Creates a savepoint.

#### `rollbackTo(name: string): void`

Rolls back to a savepoint.

#### `releaseSavepoint(name: string): void`

Releases a savepoint.

#### `meta(): map`

Returns the driver and server metadata.

#### `close(): void`

Closes the connection.

### `Driver`

The contract a database driver implements.

**Methods**

#### `name(): string`

Returns the driver name.

#### `version(): string`

Returns the driver version.

#### `schemes(): array`

Returns the URL schemes the driver accepts.

#### `accepts(url: map): bool`

True when the driver accepts `url`.

#### `open(url: map, options: map): map`

Opens a connection for `url` (the driver implements this).

## Functions

### `register(driver: Driver): void`

Registers a driver.

### `unregister(name: string): void`

Removes a driver by name.

### `drivers(): array`

Returns the registered drivers.

### `find(url: map): any`

Returns the driver that accepts `url`, or `nil`.

### `tryParseUrl(text: string): map`

Returns `{ok, value, error}` instead of raising on a malformed URL.

### `parseUrl(text: string): map`

Parses a connection URL into a map.

### `redact(text: string): string`

Replaces the password in a URL with `***`.

### `connect(text: string, options...: any): Connection`

Opens a connection to `text` through the matching driver.

### `tryConnect(text: string, options...: any): map`

Returns `{ok, value, error}` instead of raising.

### `withConnection(text: string, body: function): any`

Opens a connection, runs `body` and closes it.

### `version(): string`

Returns the database module version.

## Constants and variables

### `SQLSTATE_GENERAL`

let

### `SQLSTATE_CONNECTION`

let

### `SQLSTATE_CONNECTION_FAILED`

let

### `SQLSTATE_CONNECTION_CLOSED`

let

### `SQLSTATE_FEATURE_NOT_SUPPORTED`

let

### `SQLSTATE_INTEGRITY_CONSTRAINT`

let

### `SQLSTATE_UNIQUE_VIOLATION`

let

### `SQLSTATE_FOREIGN_KEY_VIOLATION`

let

### `SQLSTATE_NOT_NULL_VIOLATION`

let

### `SQLSTATE_CHECK_VIOLATION`

let

### `SQLSTATE_INVALID_CURSOR`

let

### `SQLSTATE_INVALID_TRANSACTION`

let

### `SQLSTATE_ACTIVE_TRANSACTION`

let

### `SQLSTATE_READ_ONLY`

let

### `SQLSTATE_INSUFFICIENT_PRIVILEGE`

let

### `SQLSTATE_SYNTAX`

let

### `SQLSTATE_UNDEFINED_TABLE`

let

### `SQLSTATE_UNDEFINED_COLUMN`

let

### `SQLSTATE_DATATYPE_MISMATCH`

let

### `SQLSTATE_INVALID_PARAMETER`

let

### `SQLSTATE_SERIALIZATION_FAILURE`

let

### `SQLSTATE_DEADLOCK`

let

### `SQLSTATE_DISK_FULL`

let

### `SQLSTATE_PROGRAM_LIMIT`

let

### `SQLSTATE_IO_ERROR`

let

### `SQLSTATE_CORRUPT`

let

### `TYPE_UNKNOWN`

let

### `TYPE_NULL`

let

### `TYPE_BOOLEAN`

let

### `TYPE_INTEGER`

let

### `TYPE_REAL`

let

### `TYPE_TEXT`

let

### `TYPE_BLOB`

let

### `TYPE_TIMESTAMP`

let

### `TYPE_NUMERIC`

let

### `TYPE_JSON`

let

### `TYPE_UUID`

let

### `ISOLATION_NONE`

let

### `READ_UNCOMMITTED`

let

### `READ_COMMITTED`

let

### `REPEATABLE_READ`

let

### `SERIALIZABLE`

let

