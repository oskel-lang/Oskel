# std.internal.sqlite_bindings

## Constants and variables

### `SQLITE_OK`

let

### `SQLITE_ERROR`

let

### `SQLITE_INTERNAL`

let

### `SQLITE_PERM`

let

### `SQLITE_ABORT`

let

### `SQLITE_BUSY`

let

### `SQLITE_LOCKED`

let

### `SQLITE_NOMEM`

let

### `SQLITE_READONLY`

let

### `SQLITE_INTERRUPT`

let

### `SQLITE_IOERR`

let

### `SQLITE_CORRUPT`

let

### `SQLITE_NOTFOUND`

let

### `SQLITE_FULL`

let

### `SQLITE_CANTOPEN`

let

### `SQLITE_PROTOCOL`

let

### `SQLITE_EMPTY`

let

### `SQLITE_SCHEMA`

let

### `SQLITE_TOOBIG`

let

### `SQLITE_CONSTRAINT`

let

### `SQLITE_CONSTRAINT_CHECK`

let

### `SQLITE_CONSTRAINT_FOREIGNKEY`

let

### `SQLITE_CONSTRAINT_NOTNULL`

let

### `SQLITE_CONSTRAINT_PRIMARYKEY`

let

### `SQLITE_CONSTRAINT_UNIQUE`

let

### `SQLITE_MISMATCH`

let

### `SQLITE_MISUSE`

let

### `SQLITE_NOLFS`

let

### `SQLITE_AUTH`

let

### `SQLITE_FORMAT`

let

### `SQLITE_RANGE`

let

### `SQLITE_NOTADB`

let

### `SQLITE_NOTICE`

let

### `SQLITE_WARNING`

let

### `SQLITE_ROW`

let

### `SQLITE_DONE`

let

### `SQLITE_OPEN_READONLY`

let

### `SQLITE_OPEN_READWRITE`

let

### `SQLITE_OPEN_CREATE`

let

### `SQLITE_OPEN_URI`

let

### `SQLITE_OPEN_MEMORY`

let

### `SQLITE_OPEN_NOMUTEX`

let

### `SQLITE_OPEN_FULLMUTEX`

let

### `SQLITE_OPEN_SHAREDCACHE`

let

### `SQLITE_OPEN_PRIVATECACHE`

let

### `SQLITE_INTEGER`

let

### `SQLITE_FLOAT`

let

### `SQLITE_TEXT`

let

### `SQLITE_BLOB`

let

### `SQLITE_NULL`

let

### `SQLITE_UTF8`

let

### `SQLITE_DETERMINISTIC`

let

## C bindings

### `sqlite3_open(filename: cstring, ppDb: ptr): int32`

### `sqlite3_open_v2(filename: cstring, ppDb: ptr, flags: int32, zVfs: cstring): int32`

### `sqlite3_close(db: ptr): int32`

### `sqlite3_close_v2(db: ptr): int32`

### `sqlite3_exec(db: ptr, sql: cstring, callback: ptr, arg: ptr, errmsg: ptr): int32`

### `sqlite3_prepare_v2(db: ptr, zSql: cstring, nByte: int32, ppStmt: ptr, pzTail: ptr): int32`

### `sqlite3_step(stmt: ptr): int32`

### `sqlite3_finalize(stmt: ptr): int32`

### `sqlite3_reset(stmt: ptr): int32`

### `sqlite3_clear_bindings(stmt: ptr): int32`

### `sqlite3_bind_null(stmt: ptr, index: int32): int32`

### `sqlite3_bind_int64(stmt: ptr, index: int32, value: int64): int32`

### `sqlite3_bind_double(stmt: ptr, index: int32, value: double): int32`

### `sqlite3_bind_text(stmt: ptr, index: int32, value: cstring, n: int32, destructor: ptr): int32`

### `sqlite3_bind_blob(stmt: ptr, index: int32, value: ptr, n: int32, destructor: ptr): int32`

### `sqlite3_bind_parameter_count(stmt: ptr): int32`

### `sqlite3_bind_parameter_index(stmt: ptr, zName: cstring): int32`

### `sqlite3_column_count(stmt: ptr): int32`

### `sqlite3_column_name(stmt: ptr, column: int32): cstring`

### `sqlite3_column_type(stmt: ptr, column: int32): int32`

### `sqlite3_column_decltype(stmt: ptr, column: int32): cstring`

### `sqlite3_column_int64(stmt: ptr, column: int32): int64`

### `sqlite3_column_double(stmt: ptr, column: int32): double`

### `sqlite3_column_text(stmt: ptr, column: int32): cstring`

### `sqlite3_column_blob(stmt: ptr, column: int32): ptr`

### `sqlite3_column_bytes(stmt: ptr, column: int32): int32`

### `sqlite3_changes(db: ptr): int32`

### `sqlite3_total_changes(db: ptr): int32`

### `sqlite3_last_insert_rowid(db: ptr): int64`

### `sqlite3_errmsg(db: ptr): cstring`

### `sqlite3_errstr(code: int32): cstring`

### `sqlite3_errcode(db: ptr): int32`

### `sqlite3_extended_errcode(db: ptr): int32`

### `sqlite3_extended_result_codes(db: ptr, onoff: int32): int32`

### `sqlite3_libversion(): cstring`

### `sqlite3_libversion_number(): int32`

### `sqlite3_busy_timeout(db: ptr, ms: int32): int32`

### `sqlite3_get_autocommit(db: ptr): int32`

### `sqlite3_free(p: ptr): void`

