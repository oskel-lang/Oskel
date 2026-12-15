# std.ui.reactive

Reactive state for `std.ui`: signals, computed values and effects.

A `Signal` is mutable state. A `Computed` is a lazily memoized value derived
from signals and other computeds. An `Effect` is a side effect that re-runs
when anything it read changes. Dependency tracking is automatic: reading a
signal or a computed inside a computed or an effect subscribes the reader,
so no dependency list is written by hand.

`set` only marks the dependents dirty and queues the effects; `flush` runs
the queue. The window loop calls `flush` once per frame, which coalesces a
burst of writes into one recomputation and one repaint. A headless caller
calls `flush` before `layout`.

The module is pure Oskel over the portable primitive surface, so the same
graph behaves identically on the VM, under `oskel build` and on WebAssembly.
`std.ui` re-exports `signal`, `computed`, `effect`, `untrack` and `flush`,
and adds the widget binding `bind`; the window loop calls `flush`.

  let count = ui.signal(0);
  let doubled = ui.computed(() => count.get() * 2);
  let label = ui.Text("0", 24);
  ui.bind(doubled, (value: any) => { label.content = str(value); });
  count.set(1);           // queues the effect
  _ = ui.flush();         // runs it; true, a bound widget changed
  ui.layout(root, 320, 200);

## Classes

### `Effect`

A side effect over the reactive graph. It runs once when created, then once
per `flush` for which something it read changed. `dispose` unsubscribes it.

**Methods**

#### `init(body: function)`

Creates the effect and runs it once.

#### `run(): void`

Runs the effect, re-collecting its dependencies.

#### `invalidate(): void`

Queues the effect for the next `flush`.

#### `dispose(): void`

Unsubscribes the effect; a later change does not run it.

### `Computed`

A lazily memoized value derived from the signals and computeds its compute
function reads. `get` recomputes only when a dependency changed since the
last read; `peek` does the same without subscribing the caller.

**Methods**

#### `init(compute: function)`

Creates the computed; the first `get` runs `compute`.

#### `get(): any`

Returns the value, recomputing when a dependency changed.

#### `peek(): any`

Returns the value without subscribing the current observer.

#### `map(body: function): Computed`

Returns a computed derived from this one.

#### `watch(body: function): Effect`

Runs `fn` with this value whenever the value changes.

#### `invalidate(): void`

Marks the value dirty and notifies its observers.

### `Signal`

Mutable reactive state. `set` marks every dependent dirty and queues the
effects; `flush` runs them. `peek` reads without subscribing.

**Methods**

#### `init(value: any)`

Creates the signal with `value`.

#### `get(): any`

Returns the value, subscribing the current computed or effect.

#### `peek(): any`

Returns the value without subscribing the current observer.

#### `set(value: any): void`

Stores `value` and queues the dependents.

#### `update(body: function): void`

Stores `fn(value)`.

#### `map(body: function): Computed`

Returns a computed derived from this signal.

#### `watch(body: function): Effect`

Runs `fn` with the value whenever it changes.

## Functions

### `signal(value: any): Signal`

Creates a signal holding `value`.

### `computed(compute: function): Computed`

Creates a computed value from `compute`.

### `effect(body: function): Effect`

Creates an effect from `fn`; it runs once immediately.

### `flush(): bool`

Runs the queued effects and answers whether any of them ran. The window loop
calls it once per frame; a headless caller calls it before `layout`.

### `untrack(body: function): any`

Runs `fn` without subscribing the current computed or effect.

