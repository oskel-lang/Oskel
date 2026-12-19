# std.database.sqlite

Standard library: the SQLite3 driver for `std.database`.

Imported as `import std.database.sqlite;`. Importing the module registers the
driver under the `sqlite` scheme, so `database.connect("sqlite:...")` works
without an explicit `register`:

  import std.database;
  import std.database.sqlite;

  let conn = database.connect("sqlite::memory:");

URLs:

  sqlite::memory:                an in-memory database
  sqlite:///absolute/path.db     a file (three slashes: empty authority)
  sqlite:///path.db?mode=ro      a read-only file

Options (the map after the URL, or the URL query; the map wins):

  path      overrides the path from the URL
  flags     the `sqlite3_open_v2` flags as an int
  readOnly  true opens the database read-only
  mode      "ro" opens the database read-only

SQLite has no native SQLSTATE, so the driver maps its extended result code
onto the ANSI/PostgreSQL spellings `std.database` documents. Extended result
codes are enabled on every connection, which is what makes a UNIQUE
violation report `23505` instead of the generic integrity code `23000`.

The driver is hosted: it uses `std.sqlite`, whose `sqlite3_*` symbols are C
declarations. A freestanding or WebAssembly build therefore fails with exit
65 and a message naming the symbol, never a mis-compiled image.

## Functions

### `driver(): db.Driver`

Returns the SQLite driver.

