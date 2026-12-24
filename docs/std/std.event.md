# std.event

Standard library: events (a publish/subscribe emitter).

Imported as `import std.event;` (qualified: `std.event.Emitter`),
`import std.event.*;` (unqualified: `Emitter`), `import std.event as ev;`
or `import { Emitter } from std.event;`.

  let bus = Emitter();
  let off = bus.on("save", values => print("saved", values[0]));
  bus.emit("save", ["notes.txt"]);   // saved notes.txt
  off();
  bus.emit("save", ["other.txt"]);   // nothing

A handler is an ordinary function that receives **one** argument: the array
`emit` was called with. That is the only shape a dynamically typed callback
can be called with, and it keeps `on`/`emit` symmetrical. `emitWith(name, a,
b)` is the variadic convenience: it packs its arguments into that array.

`on` answers an unsubscribe function, `off` removes one registration and
answers whether it found it, `once` registers a handler that runs at most
once, and `emit` answers the number of handlers it called.

An emit works over a snapshot: a handler added during an emit runs on the
next one, and a handler removed during an emit may still run in the current
snapshot. An emit that re-enters `emit` for the same event is allowed; it
gets its own snapshot. A handler that raises propagates the error to the
caller of `emit` and the remaining handlers of that snapshot do not run.

The module is plain Oskel over maps, arrays, closures and the portable
primitive surface, so it behaves identically on the development VM, under
`oskel build` and on WebAssembly.

## Classes

### `Emitter`

A named-event emitter.

**Methods**

#### `init(): void`

Creates an emitter with no listeners.

#### `on(name: string, handler: function): function`

Registers `handler` for `name`; returns a function that unsubscribes.

#### `once(name: string, handler: function): function`

Registers `handler` to run at most once; returns an unsubscribe function.

#### `off(name: string, handler: function): bool`

Removes the first registration of `handler` for `name`.

#### `emit(name: string, values: array): int`

Calls every handler registered for `name` with `values`; returns the count.

#### `emitWith(name: string, rest...: any): int`

Packs `rest` into an array and calls `emit`.

#### `listenerCount(name: string): int`

Returns how many handlers are registered for `name`.

#### `has(name: string): bool`

True when `name` has at least one handler.

#### `listeners(name: string): array`

Returns a copy of the handlers registered for `name`.

#### `names(): array`

Returns the event names that have at least one handler.

#### `clear(name: string): void`

Removes every handler of `name`.

#### `clearAll(): void`

Removes every handler of every event.

