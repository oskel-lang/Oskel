# std.sql

Standard library: SQL text.

Imported as `import std.sql;` (qualified: `sql.quoteIdent`),
`import std.sql.*;` (unqualified: `quoteIdent`), `import std.sql as s;` or
`import { quoteIdent, bindNamed } from std.sql;`.

`std.sql` is the *text* half of SQL: it lexes a statement, splits a script
into statements, quotes identifiers and literals, numbers placeholders and
turns named parameters into positional ones. It opens no database and
imports no driver; `std.sqlite` is the driver, and a program composes the
two:

  let q = sql.bindNamed("SELECT * FROM people WHERE id = :id", {":id": 1});
  let stmt = db.prepare(q.sql);
  defer { stmt.finalize(); }
  stmt.bind(q.params);

  for statement in sql.splitStatements(script) {
    db.exec(statement);
  }

A statement is written as a fluent chain that reads like the SQL it
produces: `table("people").select(["id"]).where("active").eq(true).build()`
returns `{sql, params}`. The chain is a front end over the options-map
builders (`select`, `insert`, `insertMany`, `upsert`, `update`,
`deleteFrom`), which stay public for a condition assembled from data; both
bind every value as `?N` and quote every name. `case_(alias)` builds a
searched CASE column with the same `when`/`then` grammar, `union`/`unionAll`
compose a statement with another, and `insertFrom` copies the rows a
statement selects. A builder takes `with` (a `{name, query, columns}` CTE
list), a condition takes a `query` for `IN (SELECT ...)` and `EXISTS`, a
select column takes a searched `CASE`, `union` composes statements, and a
write takes `returning`. `minify` and `format` normalise the whitespace of a
statement that is already written.

The dialect is SQLite's, because that is the driver in this tree: `'...'`
strings double a quote (`''`), `"..."` identifiers double a quote (`""`),
the MySQL backtick and SQL Server bracket identifier forms are accepted,
`--` and `/* ... */` are comments, and the parameter forms are `?`, `?NNN`,
`:name`, `@name` and `$name`. The Tcl-style `$name(...)` form is not
supported.

`tokenize` returns one map per token:

  {kind, text, value, start, end, line, column}

`kind` is `word`, `number`, `string`, `identifier`, `parameter`, `operator`,
`punctuation` or `comment`. `text` is the exact source slice; `value` is the
decoded text for a string or a quoted identifier, the name without its
sigil for a parameter, and `text` for every other kind. `start` and `end`
are code-point offsets (the unit `len` and `s[i]` use); `line` and `column`
are 1-based and also count code points, so a tab is one column.

A malformed statement is a runtime error whose message is
`std.sql: line:column: reason`; `tryTokenize` and `tryBindNamed` report the
same text without aborting. An unterminated block comment is an error here,
although SQLite quietly treats it as a comment that runs to the end of the
input: a truncated script is a bug the caller wants to see.

A parameter key is the placeholder exactly as it is written, so
`bindNamed(sql, {":id": 1})` binds `:id`, and `:id`/`@id`/`$id` are distinct
parameters, as they are in SQLite. An anonymous `?` has no key and is
rejected by `bindNamed`; use `?1`, `?2`, ... (or the positional form of the
driver) instead. `bindNamed` rewrites every parameter to an explicit `?N`
and returns `{sql, params}`, where `params[i]` is the value of `?N` with
`N = i + 1`; repeated names share their slot.

The module is plain Oskel over indexing, slicing, `len`, `ord`, `str`,
`type`, `panic`, `for ... in`, closures and `std.bytes`, so it behaves
identically on the development VM, under `oskel build` and on WebAssembly.

## Functions

### `tokenize(text: string): array`

Splits SQL text into tokens (words, strings, quoted identifiers, comments).

### `tryTokenize(text: string): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `isValid(text: string): bool`

True when `text` tokenizes as SQL.

### `splitStatements(text: string): array`

Splits a script into statements on `;`, ignoring `;` in strings and comments.

### `quoteIdent(name: string): string`

Quotes an identifier with double quotes, doubling an embedded one.

### `quoteQualified(parts: array): string`

Quotes every part of a dotted name and joins them.

### `quoteLiteral(text: string): string`

Quotes a string literal, doubling an embedded quote.

### `quoteValue(value: any): string`

Renders a value as an SQL literal (`NULL`, a number, a quoted string).

### `placeholder(index: int): string`

Returns the placeholder of position `index` (`?` or `$n`).

### `placeholders(count: int): string`

Returns `count` placeholders separated by commas.

### `parameterCount(text: string): int`

Returns how many placeholders the statement has.

### `bindNamed(text: string, values: map): map`

Rewrites `:name` placeholders to positional ones and returns the values in order.

### `tryBindNamed(text: string, values: map): map`

Returns `{ok, value, error}` for a named binding.

### `splitQualified(name: string): array`

Splits a dotted name into its parts, respecting quoted parts.

### `quoteName(name: string): string`

Quotes a possibly dotted name part by part.

### `select(options: map): map`

Builds a `SELECT` statement from an options map.

### `insert(options: map): map`

Builds an `INSERT` statement from an options map.

### `insertMany(options: map): map`

Builds a multi-row `INSERT` from an options map.

### `upsert(options: map): map`

Builds an `INSERT ... ON CONFLICT` statement.

### `insertSelect(options: map): map`

Builds an `INSERT ... SELECT` statement.

### `update(options: map): map`

Builds an `UPDATE` statement.

### `deleteFrom(options: map): map`

Builds a `DELETE` statement.

### `union(options: map): map`

Builds a `UNION` of the given queries.

### `table(name: string): any`

Returns a table reference for the builder.

### `case_(alias: string): any`

Starts a `CASE` expression for the builder.

### `minify(text: string): string`

Removes comments and collapses whitespace.

### `format(text: string): string`

Formats SQL text with one clause per line.

