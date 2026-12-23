# Coming from Python, Lua or JavaScript

The syntax is familiar, but three things are not what a Python, Lua or
JavaScript background predicts. Each one is a deliberate decision, and each one
has a diagnostic that helps when it surprises you.

## Truthiness

**Only `false` and `nil` are falsy**: `0`, `0.0`, `""`, `[]` and `{}` are
truthy. `0 == false` is `false` (there is no coercion), and `??` falls back only
on `nil`, never on a falsy value, so `0 ?? 5` is `0`.

That means `if (items)` is **not** "if `items` is non-empty" -- it is always
true. Write `if (len(items) > 0)` or `if (items != nil)` when that is what you
mean.

This is deliberate: it keeps `if (x)` a nil check and avoids turning every
value into a boolean. The opt-in `truthy-condition` lint reports a condition
that tests a known non-bool:

```sh
oskelint --enable truthy-condition src/*.oskl
```

A project can make it permanent with `[lint] enabled = ["truthy-condition"]`
in `oskel.toml`. See [Truthiness](language.md#31-truthiness) and
[oskelint](oskelint.md#truthy-condition-opt-in).

## Typed signatures

Unlike Python, Lua or JavaScript, a `fn` **must spell out its parameter and
return types** -- the compiler rejects an unannotated signature (strict by
default). Write `any` when a value really is dynamic:

```oskel
fn greet(name: string): string { return "Hello, ${name}!"; }
fn identity(x: any): any { return x; }
let double = n => n * 2;  // a lambda infers its parameter, so it needs no type
```

A lambda is not covered by the rule: it infers its parameter types from context
(a callback's callee, or the annotation on the binding it is assigned to) and is
dynamic when there is none.

A file that predates the rule can opt out with a leading `// oskel: loose-types`
comment, and `--loose-types` does the same for one run; `--strict-types`
ignores the marker so CI measures the migration. Local variables are still
inferred (`let x = 5`) or annotated (`let x: int = 5`).

## Errors are values

There is no `try`/`catch` *statement* and no catchable exception. `error(msg,
code?)` builds a first-class error value, `isError(v)` detects one, `pcall(fn,
...)` turns a raised runtime error into `{ok, value, error}`, `try expr`
propagates one to the caller (Rust's `?`) and `expr catch default` recovers
locally (Zig's `catch`). `panic()` is for unrecoverable errors. See
[Errors and diagnostics](language.md#13-errors-and-diagnostics).
