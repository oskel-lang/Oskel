# std.functools

Standard library: functional tools for callables and iterables.

Imported as `import std.functools;` (qualified: `std.functools.reduce`),
`import std.functools.*;` (unqualified: `reduce`), `import std.functools as ft;`
or `import { reduce, partial } from std.functools;`.

  import std.functools as ft;
  ft.reduce((a, b) => a + b, [1, 2, 3], 0)  // 6
  ft.partial((a, b) => a + b, 10)(5)        // 15
  ft.pipe((x) => x + 1, (x) => x * 2)(3)    // 8
  let expensive = ft.memoize((n: int) => n * n);

Because Oskel has no argument-spread call syntax, `partial` binds one to
three leading positional arguments and accepts up to three more at the call
site; `compose`/`pipe` compose unary functions and `composeAll`/`pipeAll`
compose an array of them. `memoize`/`lruCache` cache one-argument functions
keyed by `str(arg)`, with an optional eviction bound for `lruCache`.

Every function is pure Oskel over arrays, maps, closures and `str`, so the
VM, the AOT binary and WebAssembly agree by construction.

## Functions

### `identity(x: any): any`

Identity function: answers its argument unchanged.

### `const_(value: any): function`

A callable that always answers `value`, ignoring its argument.

### `flip(f: function): function`

Swap the first two arguments of a binary function.

### `reduce(f: function, xs: array, rest...: any): any`

Reduce `xs` from the left with the binary function `f`.
With an initial value the first call is `f(initial, xs[0])`; without one it
is `f(xs[0], xs[1])`. An empty array without an initial value panics.

### `partial(f: function, a: any): function`

Bind the first argument of `f`; answers a callable of up to three more arguments.

### `partial2(f: function, a: any, b: any): function`

Bind the first two arguments of `f`; answers a callable of up to three more arguments.

### `partial3(f: function, a: any, b: any, c: any): function`

Bind the first three arguments of `f`; answers a callable of up to three more arguments.

### `compose(f: function, g: function): function`

Compose two unary functions right-to-left: `compose(f, g)(x)` is `f(g(x))`.

### `pipe(f: function, g: function): function`

Compose two unary functions left-to-right: `pipe(f, g)(x)` is `g(f(x))`.

### `composeAll(fns: array): function`

Compose an array of unary functions right-to-left; empty answers `identity`.

### `pipeAll(fns: array): function`

Compose an array of unary functions left-to-right; empty answers `identity`.

### `memoize(f: function): function`

Memoize a one-argument function keyed by `str(arg)`.
Answers a closure that computes `f` once per distinct key.

### `lruCache(f: function, maxsize: int): function`

A least-recently-used cache around a one-argument function.
`maxsize <= 0` means unbounded; otherwise the oldest key is evicted once the
cache exceeds `maxsize` entries. Keys are `str(arg)`.

