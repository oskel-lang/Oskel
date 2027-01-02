# Features

The whole surface, by area. The front page keeps a condensed list; this page is
the inventory, and each group links to the reference that owns the details.
The syntax and semantics are in [language.md](language.md), the standard
library in [../std](../std), and the portability of each facility in
[portability.md](portability.md).

## Types and declarations

- Dynamic types: `nil`, `bool`, `int` (64-bit), `float` (binary32), `double` (binary64), `string`, `error`, `array`, `map`, `function` and `range`.
- Variables with `var` (mutable), `let` (immutable, runtime) and `const` (immutable, folded at compile time), block scope and real closures.
- First-class functions, recursion, `=>` lambdas (`(x: int) => x * 2`) and variadic `rest...` parameters.
- Typed signatures and nullability: every named `fn` spells out its parameter and return types (the rule is unconditional; write `any` for a dynamic value), while a lambda infers its parameters from context. Locals are inferred or annotated (`let x: int = 5`), and nullable `T?`, unions (`T | E`, narrowed by `type`/`isError`/`nil` checks in an `if`) and the null-safe `?.`, `??` and `!!` operators are available.
- `struct` declarations (data only, no methods) checked against their literal at compile time.
- Generic functions and structs (type erasure): `fn identity<T>(x: T): T`, `struct Box<T> { value: T }`, with explicit (`identity<int>(1)`, `Box<int> { ... }`) or inferred (`identity(1)`, `Box { value: 1 }`) type arguments. The compiler substitutes and checks the instantiated signature, but the value stays a closure or a plain map, so the VM, `oskel build` and WASM agree.
- `class` declarations (fields plus methods): instantiating is calling the class name (`Point(3, 4)`, no `new`) and `self` is explicit. A class may extend one parent with `extends` and use `super`/`super.method`; a child instance is assignable to its base class and inherited interfaces. A class is parser sugar over a map plus closures, so it runs identically on the VM and under `oskel build`. Field and method annotations are checked at compile time.
- `interface`/`trait` contracts with `class X implements A, B`: compile-time method and arity checking, optional default method bodies, importable across modules, with no runtime interface value. Interfaces add contracts, not state; class inheritance is limited to one parent.
- `enum` declarations: scoped integer constants folded at compile time; module imports expose them like any other name.

## Control flow and values

- String interpolation with `"${expression}"` and UTF-8 support.
- Ordered arrays and maps that preserve insertion order, with `for k, v in map` key/value iteration.
- Ascending and descending ranges: `1..5`, `0..=10`, `5..0`.
- Arithmetic, logical, bitwise, comparison, ternary, increment/decrement and compound assignment operators.
- Control flow: `if`/`else`, `while`, classic `for`, `for ... in`, `switch`, `break`/`continue` and `defer`.
- Error handling as values: `error(message, code?)`, `isError`, `pcall`, `try`/`catch` and `@MustUse`.
- Diagnostics with file, line, column, code snippet and stack trace.

## Modules, annotations and interop

- Modules with Java-style `import`, and C interop via `extern "C"` / `native fn`.
- Effect annotations `@Pure`, `@IO` and `@Blocking`: the compiler propagates the
  two effects over the call graph and rejects a `@Pure` function that does IO or
  blocks, reports an `async fn` that may block, and reports an annotation its
  body does not justify. They are compile-time metadata, so the image is
  identical with and without them (language.md §7.7.4).
- User-defined annotations: `@interface Route { path: string = "/"; }` and
  `@Route(path = "/users")` before a top-level `fn`, `async fn`, `native fn`,
  `struct`, `class` or `enum`. The parser validates every use (unknown field,
  duplicate, missing required field, non-constant or wrong-typed value) and the
  metadata never reaches the bytecode, so a program is identical with and
  without it. An annotation is importable from the module that declares it
  (`import { Route } from lib.routes;`, `import lib.routes.*;` or
  `@routes.Route` through an alias), and the use is validated against the
  provider's fields and defaults. `oskel --annotations-json <file>` (and the
  `oskelc` twin) writes the declarations and uses, with defaults and arguments
  folded and the declaring module of each imported use, for a processor to read
  ([annotations.md](annotations.md)); there is no runtime reflection. A project
  declares its processors in `oskel.toml` (`[annotations] processors = [...]`),
  and `oskelp build`/`run`/`check`/`test`/`bench` run them over that model
  before compiling, with the modules they generate living under `src/` so the
  compiler imports them like any other ([oskelp.md](oskelp.md)).
- A top-level binding whose name starts with `_` is private to its module;
  `@Public` exports it. `@Deprecated` functions warn at every call or
  reference, and the flag follows the export across modules;
  `@Deprecated(forRemoval = true)` says the function will be removed.

## Concurrency

- `async fn` / `await` (PHASE 11.2.2/11.2.3): a call returns a pending `Future`, `await` suspends the current task until the future settles and yields its payload, and the declared return type is the payload. `spawn f()` enqueues an async call explicitly, `yield()` requeues the current task so the other ready tasks run, and a script drains its queue before exiting, so `async fn main` needs no top-level `await` (a top-level `await` is also accepted, PHASE 11.2.4a). The scheduler and the splitter are ordinary Oskel over maps and arrays, so the VM, `oskel build` and WASM agree. Async lambdas, `then`/`catch` chaining, cancellation and the `joinAll`/`allFutures`/`race` combinators are implemented; the hosted POSIX TCP foundation is `std.internal.net`, the parking event loop is PHASE 11.2.6c, and asynchronous socket reads are `std.internal.net_async` (PHASE 11.2.6d). The compiler treats `Future` as opaque: indexing, slicing, iteration and member access on a `Future`-typed value are compile errors, so only `await` reads its state. At run time a future is a class-tagged map (`type(f) == "Future"`), so an `any`-erased value cannot index it and its ordinary member names are not exposed; the scheduler reaches the private `$`-prefixed fields through map accessors.
- **Real OS threads (`std.thread`)**: `thread.start` runs a closure on a new
  OS thread that shares the program's heap and global table, with `Mutex` and
  `Channel` for synchronization. The VM has no global interpreter lock, so
  workers execute in parallel. The hosted AOT backend supports the start/join
  base (PHASE 15.2a), `Mutex` (PHASE 15.2b) and `Channel` (PHASE 15.2c); a
  freestanding or WASM image rejects the module.

## Standard library

- Built-in standard library: strings, arrays, maps, math, files, network address text, hosted POSIX TCP sockets (`std.internal.net`) and asynchronous socket reads (`std.internal.net_async`), the hosted C error surface (`std.clib`) and utilities.
- Stateful collections: `std.collections.ArrayList`, `Stack`/`LinkedStack`, `Queue`/`LinkedQueue`, `Deque`/`ArrayDeque`, `Set`/`HashSet`/`LinkedHashSet`, `Bag`/`Multiset`, `PriorityQueue`, `LruCache`, `RingBuffer`, `LinkedList`, `HashMap`/`LinkedHashMap`, `SortedSet`/`TreeSet`, `SkipListSet`, `SortedMap`/`TreeMap`, `SkipListMap`, `SortedBag`/`TreeBag`/`TreeMultiSet`/`SortedMultiSet`, `MultiMap`/`TreeMultiMap`, `Bimap`, `Table`, `Trie`/`TrieSet`/`TrieMap`, `UnionFind`, `BitSet`, `Graph` and `Digraph` are class modules over arrays and typed-key maps; the ordered classes implement the compile-time `NavigableSet`/`NavigableMap` contracts in `std.collections.contracts` (`floor`, `ceiling`, `lower`, `higher`, `pollFirst`/`pollLast` and inclusive ranges), and the grouped `std.collections.*` facade re-exports the classes beside the free functions. `ConcurrentMap`/`ConcurrentHashMap`, `BlockingQueue`/`ArrayBlockingQueue`/`LinkedBlockingQueue`/`PriorityBlockingQueue`/`SynchronousQueue`/`DelayQueue`, `ConcurrentLinkedQueue`/`ConcurrentLinkedDeque`, `LinkedBlockingDeque`, `CopyOnWriteArrayList` and `CopyOnWriteArraySet` live in `std.collections.concurrent` because they use `std.thread`. See [Collections](collections.md).
- **Descriptive statistics (`std.stats`)**: `mean`, `median`, `mode`/`modes`,
  population and sample `variance`/`stddev`, quantiles, percentiles and
  quartiles, `span`, `frequency`/`histogram`, and `covariance`/`correlation`.
  It is pure Oskel over the portable primitive surface, so the VM,
  `oskel build` and WebAssembly produce the same numbers.
- **Randomness and sampling (`std.rand`)**: `uniform`, `chance`, `pick`/`pickOr`,
  `shuffle`, `sample` (without replacement), `sampleWithReplacement`, weighted
  choice and the `normal`/`exponential` distributions, all drawn from the
  `random()`/`seed()` generator so a seeded program is reproducible on the VM,
  under `oskel build` and on WebAssembly.
- **HTTP cookies and media types (`std.http.cookie`, `std.http.mime`)**:
  `parseHeader`/`formatCookie` and `parseSetCookie`/`formatSetCookie` cover the
  RFC 6265 request and response forms, including `Expires`, `Max-Age`, `Path`,
  `Domain`, `Secure`, `HttpOnly` and `SameSite`; `CookieJar` stores cookies per
  domain and path and builds the request header. `typeFor`, `extensionFor`,
  `parseType`, `formatType`, `charsetOf` and `isTextual` cover the media-type
  half. Both are plain Oskel over the portable primitive surface, so the VM,
  `oskel build` and WebAssembly agree; `CookieJar` is re-exported by
  `std.http`.
- **INI files (`std.ini`)**: `parse`/`tryParse` and `render` over the
  language's own maps, the typed `getInt`/`getDouble`/`getBool` families with
  their `...Or` forms, and text-preserving `setValue`/`removeKey` that keep
  comments, blank lines, indentation and line endings. It is plain Oskel over
  the portable primitive surface, so the VM, `oskel build` and WebAssembly
  agree.
- **Glob patterns (`std.glob`)**: `match`, `filter` and `hasMatch` over shell
  patterns with `*`, `?`, `[a-z]` classes, nested `{a,b}` alternatives and `**`
  for zero or more path segments, plus `compile`/`tryCompile`/`isValid`,
  `isPattern` and `escape`. It is a text matcher over the portable primitive
  surface -- no file system -- so the VM, `oskel build` and WebAssembly agree.
- **SQL text (`std.sql`)**: the portable half of SQL. `tokenize`/`tryTokenize`
  return one map per token with its decoded value and position,
  `splitStatements` splits a script on the `;` outside strings, identifiers and
  comments, `quoteIdent`/`quoteQualified`/`quoteLiteral`/`quoteValue` quote an
  identifier, a dotted name, a literal and a value, and
  `placeholder`/`placeholders`/`parameterCount`/`bindNamed`/`tryBindNamed`
  number the parameters and rewrite `:name`/`@name`/`$name`/`?N` to positional
  `?N` with the matching array. A statement is built from a fluent chain that
  reads as the SQL it writes --
  `table("people").select("id").where("active").eq(true).build()` -- with
  `insert`/`insertFrom`/`insertMany`/`upsert`/`update`/`delete` (with
  `doNothing` for `ON CONFLICT DO NOTHING`), the joins
  (`innerJoin`/`leftJoin`/`rightJoin`/`fullJoin`/`crossJoin` with `on`), the
  comparison terminals (`eq`, `ne`, `lt`, `le`, `gt`, `ge`, `like`, `between`,
  `inList`, `inQuery`, `isNull`, `eqColumn`, ...), `groupBy`/`having`,
  `orderBy`, `limit`/`offset`, `with` and `returning`; the same statements are
  available as an options map, which is what the builder produces. Every value
  is bound and every name quoted, a subquery renumbers its parameters to follow
  the ones already bound, a select column may be a searched `CASE`
  (`case_("g").when("age").lt(18).then("minor")`), `union`/`unionAll` compose
  a statement with another, and `update`/`delete` take `orderBy`/`limit`
  (never with `returning`).
  `minify` collapses a statement to one line without comments and `format`
  lays it out clause per line, both on the token stream. It opens no database
  and imports no driver; `std.database` is the driver layer, and the two
  compose. See [SQL text](sql.md).
- **Database API (`std.database`)**: the JDBC-style standard layer. A
  `Driver` registers itself for a URL scheme; a program uses `Connection`,
  `Statement` (always prepared) and a forward-only `ResultSet`, with
  `try*` forms, `DbError` (driver code + SQLSTATE), transactions,
  savepoints, autocommit, batching, generated keys and column metadata.
  Two drivers ship: `import std.database.sqlite;` for
  `connect("sqlite:...")` with `?` parameters and a full SQLite-to-SQLSTATE
  error map, and `import std.database.postgres;` for
  `connect("postgres://...")` with `?` or `$1` parameters and the server's
  SQLSTATE. `std.database` itself is portable (VM, `oskel build` and
  WebAssembly); only a driver is hosted (SQLite3 or libpq). See
  [Database](database.md).
- **SQLite3 (`std.sqlite`)**: a `Database`/`Statement` wrapper over
  `bindgen`-generated C declarations, with positional parameters,
  transactions and TEXT/BLOB round trips. It is a host binding: the VM links
  SQLite3 when CMake finds it (and on Windows loads `sqlite3.dll` on demand), a
  native binary uses `oskel build --mode hosted --link-lib sqlite3`
  (`--linker own` on Windows, where no import library is needed), and a
  freestanding image rejects the used symbols with exit 65. See
  [SQLite](sqlite.md).

## Execution engines and targets

- Interactive REPL with session state, commands and expression evaluation.
- **Ahead-of-time native compilation**: `oskel build file.oskl` emits a
  self-contained static executable (no libc, no runtime to install; `ldd`
  reports *"not a dynamic executable"*). The AOT backend covers the language
  core and the portable standard library; target-specific facilities such as
  FFI, files and the UI backend have their own conditions. The same backend
  cross-compiles: `--target windows-x64`, `macos-x64` or `wasm32` from any
  host, with no C compiler or SDK. See
  [What runs where](portability.md#what-runs-where-vm-vs-aot),
  [Cross-compilation](portability.md#cross-compilation) and the
  [CLI tutorial](tutorial-cli.md).
- **Bare-metal target (experimental)**: `oskel build --target
  x86_64-freestanding-sysv` emits a multiboot kernel that boots with no
  operating system underneath, printing to a serial port. It runs under
  `qemu-system-x86_64 -kernel`, GRUB or Limine; see
  [Bare metal](portability.md#bare-metal-experimental).
- **WebAssembly target (experimental)**: `oskel build --target
  wasm32-freestanding-wasm` emits a `.wasm` module that runs in a browser, an
  edge runtime or Node. The module imports the `oskel` host namespace
  (`write`, `exit`, `fail`, `time`, `clock`, `sleep`, `waitReady`, `input`,
  `argc`, `arg`, `pcall`, the `fs*` family and the transcendentals); see
  [WebAssembly](portability.md#webassembly-experimental).

## UI

- **A window in 42 lines**: `std.ui` builds a widget tree, lays it out and emits
  a display list that SDL3 and Skia paint; `std.ui.window` owns the window and
  the event loop, and the widget layer stays pure Oskel so it also builds for
  WebAssembly. See the [UI tutorial](tutorial-ui.md) and
  [Declarative UI](ui.md).

## Tooling

- `oskelp` (project and package manager), `oskeldoc` (documentation
  generator), `oskelint` (linter), `oskel-fmt` (formatter), `oskel-lsp`
  (language server) and `bindgen` (C binding and C++ bridge generator). See
  [tools.md](tools.md).
