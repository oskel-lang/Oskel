# std.log.file

Standard library: file appenders for `std.log`.

Imported as `import std.log.file;` (qualified: `std.log.file.fileAppender`),
`import std.log.file.*;` or `import { fileAppender } from std.log.file;`.

  import std.log.*;
  import std.log.file.*;

  let logger = create({name: "app", appenders: [fileAppender("app.log")]});
  logger.info("started");
  logger.close();

These appenders write to the disk, so they need a target with a file system:
the VM, a freestanding Linux/Windows image and a hosted image. WebAssembly
has none, so a call there raises the file builtin's runtime error. The
module is separate from `std.log` on purpose: a program that only logs to
the console never pulls in `std.fs`.

## Functions

### `fileAppender(path: string, rest...: any): map`

Returns an appender that appends formatted lines to `path`.

### `rollingFileAppender(path: string, rest...: any): map`

Returns an appender that appends to `path` and rotates it when it grows too large.

