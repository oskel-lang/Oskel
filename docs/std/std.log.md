# std.log

Standard library: leveled logging.

Imported as `import std.log;` (qualified: `std.log.create`),
`import std.log.*;` (unqualified: `create`), `import std.log as log;` or
`import { create, format } from std.log;`.

A logger is a map of closures over a small mutable state:

  let logger = create({name: "app", level: "info"});
  logger.info("started");
  logger.warn("slow request", {ms: 120, path: "/a"});
  logger.debug("hidden by the level");
  let ms = 120;
  logger.info(() => "slow " + str(ms));

The levels are `trace` (10), `debug` (20), `info` (30), `warn` (40) and
`error` (50); `off` (100) disables every record. A record below the
logger's level is dropped before the message producer runs, the clock is
read or the sink is called.

`create` accepts:

  - `level`: a level name or number, `"info"` by default;
  - `name`: a label printed before the message, `"root"` by default;
  - `thread`: the label in brackets, `"main"` by default;
  - `clock`: a `() -> int` function returning epoch seconds, `time` by
    default (pass a fixed value in a test);
  - `sink`: one appender, a `(record) -> nil` function;
  - `appenders`: an array of appenders, each a `(record) -> nil` function or
    a `{name, level, append, close}` map.

`sink` and `appenders` are mutually exclusive; a logger with neither uses
the module default appenders. `consoleAppender` builds the standard
output/error appender, and `std.log.file` adds `fileAppender` and
`rollingFileAppender`. A logger exposes `addAppender` and `close`.

A record is `{level, levelValue, name, thread, message, time, fields}` and
`format` renders it with Logback's default pattern:

  22:13:20.000 [main] INFO  app - started ms=120 path=/a

The timestamp is UTC with second resolution, the level is padded to five
characters and the logger name is abbreviated to 36 characters the way
Logback's `%logger{36}` does.

`setDefaultSink(sink)` replaces the module default with one appender and
`setDefaultAppenders(list)` with a list; either affects every logger without
explicit appenders, including one created before the call, because the
default is resolved when a record is emitted. `defaultSink()` and
`defaultAppenders()` read it. Configure it once at startup; changing it
while a worker logs is a data race.

`child(name)` returns a logger with the same level, thread, clock and
appenders and a dotted name (`app.db`), and `enabled(level)` tests a level
without building a record.

The module is plain Oskel over maps, closures, `time` and `std.datetime`,
so it behaves identically on the development VM, under `oskel build` and on
WebAssembly.

## Functions

### `levelOf(level: any): int`

Returns the numeric level for a name or a level constant.

### `levelName(level: int): string`

Returns the name of a numeric level.

### `format(record: any): string`

Renders one log record as text.

### `consoleAppender(rest...: any): map`

Returns an appender that writes to standard output (or standard error).

### `setDefaultAppenders(appenders: array): void`

Replaces the appenders new loggers start with.

### `setDefaultSink(sink: any): void`

Replaces the sink new loggers write through.

### `defaultAppenders(): array`

Returns the appenders new loggers start with.

### `defaultSink(): any`

Returns the sink new loggers write through.

### `create(options: any): map`

Creates a logger from an options map (`level`, `name`, `appenders`).

## Constants and variables

### `TRACE`

const

The most detailed level.

### `DEBUG`

const

The debugging level.

### `INFO`

const

The informational level.

### `WARN`

const

The warning level.

### `ERROR`

const

The error level.

### `OFF`

const

Disables logging.

