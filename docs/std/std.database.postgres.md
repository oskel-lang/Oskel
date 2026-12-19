# std.database.postgres

Standard library: the PostgreSQL driver for `std.database`.

Imported as `import std.database.postgres;`. Importing the module registers
the driver under the `postgres` and `postgresql` schemes, so
`database.connect("postgres://...")` works without an explicit `register`:

  import std.database;
  import std.database.postgres;

  let conn = database.connect("postgres://ada:secret@localhost/app");

URLs:

  postgres://user:password@host:port/database?sslmode=require
  postgresql:///database
  postgres://localhost/app

The URL is turned into a libpq conninfo string. The components map to
`host`, `port`, `dbname`, `user` and `password`; every query parameter and
every key of the options map is passed through as a libpq keyword, except
`mode`, which is ignored so a URL shared with the SQLite driver still
parses. The options map wins over the URL, and `database` is accepted as an
alias of `dbname`.

Statements use `$1`, `$2` placeholders. A `?` (or `?1`) outside a string
literal or a comment is rewritten to the corresponding `$n`, so the same
SQL text works on SQLite and PostgreSQL. A statement that already contains
a `$n` placeholder keeps its `?` characters untouched, which is what lets
the PostgreSQL JSONB `?` operator through; use one style per statement.

PostgreSQL has no numeric result code: `DbError.code` is 0 and `sqlState`
carries the server's five-character SQLSTATE. The detail, hint, constraint
and severity fields travel in `DbError.cause`.

The driver is hosted: `std.internal.postgres_bindings` declares the libpq
symbols. A freestanding or WebAssembly build therefore fails with exit 65
and a message naming the symbol, never a mis-compiled image.

## Functions

### `driver(): db.Driver`

Returns the PostgreSQL driver.

