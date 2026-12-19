# std.internal.postgres_bindings

## Constants and variables

### `CONNECTION_OK`

let

### `CONNECTION_BAD`

let

### `PGRES_EMPTY_QUERY`

let

### `PGRES_COMMAND_OK`

let

### `PGRES_TUPLES_OK`

let

### `PGRES_COPY_OUT`

let

### `PGRES_COPY_IN`

let

### `PGRES_BAD_RESPONSE`

let

### `PGRES_NONFATAL_ERROR`

let

### `PGRES_FATAL_ERROR`

let

### `PGRES_COPY_BOTH`

let

### `PGRES_SINGLE_TUPLE`

let

### `PQTRANS_IDLE`

let

### `PQTRANS_ACTIVE`

let

### `PQTRANS_INTRANS`

let

### `PQTRANS_INERROR`

let

### `PQTRANS_UNKNOWN`

let

### `PG_DIAG_SEVERITY`

let

### `PG_DIAG_SQLSTATE`

let

### `PG_DIAG_MESSAGE_PRIMARY`

let

### `PG_DIAG_MESSAGE_DETAIL`

let

### `PG_DIAG_MESSAGE_HINT`

let

### `PG_DIAG_STATEMENT_POSITION`

let

### `PG_DIAG_SCHEMA_NAME`

let

### `PG_DIAG_TABLE_NAME`

let

### `PG_DIAG_COLUMN_NAME`

let

### `PG_DIAG_CONSTRAINT_NAME`

let

### `BOOLOID`

let

### `BYTEAOID`

let

### `INT8OID`

let

### `INT2OID`

let

### `INT4OID`

let

### `TEXTOID`

let

### `FLOAT4OID`

let

### `FLOAT8OID`

let

### `VARCHAROID`

let

### `BPCHAROID`

let

### `DATEOID`

let

### `TIMEOID`

let

### `TIMESTAMPOID`

let

### `TIMESTAMPTZOID`

let

### `NUMERICOID`

let

### `UUIDOID`

let

### `JSONOID`

let

### `JSONBOID`

let

## C bindings

### `PQconnectdb(conninfo: cstring): ptr`

### `PQfinish(conn: ptr): void`

### `PQstatus(conn: ptr): int32`

### `PQerrorMessage(conn: ptr): cstring`

### `PQserverVersion(conn: ptr): int32`

### `PQparameterStatus(conn: ptr, paramName: cstring): cstring`

### `PQdb(conn: ptr): cstring`

### `PQuser(conn: ptr): cstring`

### `PQhost(conn: ptr): cstring`

### `PQport(conn: ptr): cstring`

### `PQsetClientEncoding(conn: ptr, encoding: cstring): int32`

### `PQtransactionStatus(conn: ptr): int32`

### `PQexec(conn: ptr, query: cstring): ptr`

### `PQprepare(conn: ptr, stmtName: cstring, query: cstring, nParams: int32, paramTypes: ptr): ptr`

### `PQdescribePrepared(conn: ptr, stmtName: cstring): ptr`

### `PQexecPrepared(conn: ptr, stmtName: cstring, nParams: int32, paramValues: ptr, paramLengths: ptr, paramFormats: ptr, resultFormat: int32): ptr`

### `PQexecParams(conn: ptr, command: cstring, nParams: int32, paramTypes: ptr, paramValues: ptr, paramLengths: ptr, paramFormats: ptr, resultFormat: int32): ptr`

### `PQresultStatus(res: ptr): int32`

### `PQresultErrorMessage(res: ptr): cstring`

### `PQresultErrorField(res: ptr, fieldcode: int32): cstring`

### `PQntuples(res: ptr): int32`

### `PQnfields(res: ptr): int32`

### `PQnparams(res: ptr): int32`

### `PQfname(res: ptr, column_number: int32): cstring`

### `PQftype(res: ptr, column_number: int32): uint32`

### `PQgetisnull(res: ptr, tup_num: int32, field_num: int32): int32`

### `PQgetvalue(res: ptr, tup_num: int32, field_num: int32): cstring`

### `PQgetlength(res: ptr, tup_num: int32, field_num: int32): int32`

### `PQcmdTuples(res: ptr): cstring`

### `PQclear(res: ptr): void`

