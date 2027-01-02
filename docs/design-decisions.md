# Design decisions: language consistency

This file records the **decisions** behind the language surface: which
inconsistencies are corrected and which are accepted as deliberate, with the
reason for each. `docs/language.md` stays normative for *behaviour*; this file
answers *why* a shape is what it is, so a question that was already settled is
not reopened in every change.

The list was produced by auditing `docs/language.md` against the compiler, the
VM and the AOT/WASM/arm64 backends. Every entry names the phase that lands it.

## Status vocabulary

| Status | Meaning |
| --- | --- |
| **Landed** | Implemented in the compiler, the engines, the tests and the docs. |
| **In progress** | Part of the work is in; the rest is scheduled in the same phase. |
| **Planned** | Decided, not implemented yet. |
| **Accepted** | Deliberate; nothing will change. The rationale is the decision. |

## Principles

1. **The AOT backend comes first, the VM is the reference.** A feature is
   written in the lowering first and the VM in the same change; the parity
   fixtures compare the two (`AGENTS.md`, *Delivery order*). A decision that
   cannot be expressed in the lowering is not a language decision.
2. **Breaking changes go through a deprecation.** A syntax or semantic change
   warns for at least one minor release before it is removed or turned into an
   error. While the major version is `0` a minor *may* break, but the project
   still uses the warning window: a program that a warning names has a fix
   before the fix is mandatory.
3. **One spelling per concept.** Two spellings of one construct are allowed
   only when the shorter one is strictly more readable *and* both are
   documented as equivalent. A transitional alias is marked `@Deprecated` and
   carries the replacement in its message.
4. **A nominal gap must be closed or documented here.** Where the runtime is
   structural and the type checker is nominal (an `enum` is an `int` at run
   time but not in the checker, a `struct` is a `map`), either the gap is
   closed or the reason it stays is written below. Silence is not an option.
5. **Sugar adds no opcode.** A new operator or statement that lowers to
   existing opcodes is a front-end change and must run identically on the VM,
   the AOT image and WebAssembly.

## Decision log

| ID | Topic | Decision | Phase | Status |
| --- | --- | --- | --- | --- |
| D1 | Truthiness is only `false`/`nil` | Accept | 0 | Accepted |
| D2 | `&&`/`||` return an operand | Accept | 0 | Accepted |
| D3 | A binding may shadow a builtin | Accept (lint is opt-in) | 0 | Accepted |
| D4 | Integer arithmetic wraps at run time | Accept | 0 | Accepted |
| D5 | `native fn` placement (§7.6 vs §7.7) | Correct the docs: top level **and** function bodies | 1 | Landed |
| D6 | `type()` table is incomplete | Correct the docs | 1 | Landed |
| D7 | Builtin naming convention | Correct: `byte*` prefix, `XtoY` conversions; old names deprecated | 1 | In progress |
| D8 | `parseIntAt`/`parseDoubleAt` | `At` means byte offset; add `*AtByte`, deprecate the old names | 1 | Landed |
| D9 | `unshift` takes one value | Correct: variadic like `push` | 1 | Done |
| D10 | No in-place `reverse()` | Add `reverse()` beside `reversed()` | 1 | Done |
| D11 | `allFutures` duplicates `joinAll` | Keep `joinAll`, deprecate `allFutures` | 1 | Landed |
| D12 | `for ... in` with or without parentheses | Keep both; the unparenthesized form is canonical | 2 | Accepted |
| D13 | Three `extern` spellings | Keep `extern "C" { }` and `extern fn`; deprecate `extern "C" fn` | 2 | Landed |
| D14 | The ABI string | Keep it, reserved for future ABIs; only `"C"` is accepted | 2 | Accepted |
| D15 | `trait` aliases `interface` | Deprecate `trait`, remove it in the next major | 2 | Landed |
| D16 | Four `import` forms | Keep all four; `m.*` is documented as "every public name" | 2 | Accepted |
| D17 | `;` after `fn f() => expr` | Correct: optional, like a block body | 2 | Landed |
| D18 | `case` requires a block | Correct: a single statement is allowed | 2 | Landed |
| D19 | Annotation arguments use `=` | Accept both `=` and `:`; `=` stays canonical | 2 | Landed |
| D20 | An enum value compares equal to an `int` | Correct: warn now, error in the next major | 3 | Planned |
| D21 | `nil` is assignable to a non-nullable `ptr` | Accept: it is C's `NULL` | 3 | Accepted |
| D22 | FFI integer widths are mutually assignable | Accept: the width is erased at run time | 3 | Accepted |
| D23 | `string` is not a valid FFI return type | Accept: documented with the parameter rule | 3 | Accepted |
| D24 | `type()` of a `struct` is `"map"` | Accept: a struct *is* a map at run time | 3 | Accepted |
| D25 | Overflow: literal error, folded constant wraps | Correct: the fold warns now, errors in the next major | 3 | Planned |
| D26 | `Future` is missing from the type tables | Correct the docs | 3 | Landed |
| D27 | `struct`/`enum` are not values; `class` is | Accept: metadata vs a runtime value | 4 | Accepted |
| D28 | Class identity is the class *name*, across modules | Accept, document the collision risk | 4 | Accepted |
| D29 | PascalCase files are class modules | Accept as a formal convention | 4 | Accepted |
| D30 | Generics on `struct`/`fn` only | Accept as a documented limitation | 4 | Accepted |
| D31 | Generics are not accepted inside a union | Accept as a documented limitation | 4 | Accepted |
| D32 | `self`/`super` are contextual | Accept; the pair is documented together | 4 | Accepted |
| D33 | Top-level `defer`/`spawn`/`yield` | Accept the asymmetry; `await` is allowed, the others are not | 4 | Accepted |
| D34 | `try`/`catch` have a double role | Accept: they are operators, not statements | 5 | Accepted |
| D35 | `Future.catch(cb)` shares the `catch` keyword | Correct: add `onError`, deprecate `catch` | 5 | Planned |
| D36 | `!!` is only a postfix operator | Accept; `!!x` is not double negation | 5 | Accepted |
| D37 | A top-level `fn main` runs automatically | Accept: dual model, a script without one still runs | 6 | Landed |

## Accepted decisions

### D1 — Only `false` and `nil` are falsy

`0`, `0.0`, `""`, `[]` and `{}` are truthy. `if (x)` is a nil test, never an
emptiness or zero test. Making `0` falsy would make `if (count)` a bug that
reads like a feature, and every language that tried it (JavaScript, PHP, Perl)
has a lint rule to undo it. The opt-in `truthy-condition` lint reports a
condition that tests a known non-bool, so the mistake is caught without
changing the semantics.

### D2 — `&&` and `||` return an operand

`a || b` is `a` when `a` is truthy and `b` otherwise; `a && b` is `a` when `a`
is falsy and `b` otherwise. This is the Lua/JavaScript/Python behaviour and it
makes `name || "default"` expressible without a ternary. The result is not a
`bool`, and the docs say so (§5.5). `??` is separate on purpose: it falls back
only on `nil`, so `0 ?? 5` is `0`.

### D3 — A binding may shadow a builtin

`let len = ...` is legal: builtins and program globals share one namespace, and
a program-level binding wins. This is what lets a module capture a builtin it
uses (`std.mem` captures `buffer`/`loadByte`/... at load) and keeps the rule
simple ("the innermost binding wins"). The cost is that a typo can shadow a
builtin; `oskelint`'s `builtin-shadow` rule (opt-in) reports it.

### D4 — Integer arithmetic wraps at run time

`int` is 64-bit two's complement and `+`, `-`, `*` wrap. This is the rule the
AOT inline fast path relies on (`add`/`sub`/`imul` are exact), and a checked
add would put a branch on every arithmetic instruction of every backend. A
program that needs saturation or a checked add writes it. A *literal* outside
the range is a compile error because the lexer sees it; a run-time wrap is
deliberate.

### D14 — The ABI string stays

`extern "C"` keeps its string. Only `"C"` is accepted today, and an unknown
ABI is a clear error. The string is reserved so a future ABI (`"stdcall"`,
`"sysv"`) can be named without a new keyword, and so the existing spelling does
not have to change when one lands.

### D16 — Four `import` forms stay

`import m;`, `import m as g;`, `import { names } from m;` and `import m.*;` are
four different bindings, not four spellings of one. The wildcard binds **every
public name** of the module unqualified, which no selective import expresses
without listing the module's exports. It is documented as exactly that, and the
conflict rule (§18.3) applies to it like any other binding.

### D21 — `nil` is C's `NULL`

A `ptr`/`cstring` annotation is not written nullable, and `nil` is assignable
to it, because the C side of the FFI uses `NULL` for both. `ptr?` is accepted
for a pointer that may be absent for a reason of the program's own, but the
non-nullable form has to accept `nil` or every C accessor becomes
`ptr?`-typed and every call site pays an unwrap. This is the one place the
nullability rule (§4.5) is relaxed, and it is relaxed only for the pointer
family.

### D22 — FFI integer widths are mutually assignable

`int`, `int8`..`int64`, `uint8`..`uint64`, `uint` and `size_t` are one numeric
family at compile time: the runtime holds an `int64` and the width/signedness
is honoured by the FFI marshalling, not by the VM. Requiring a cast between
`int` and `size_t` would add noise to every C call while changing nothing at
run time. Narrowing a value that does not fit is the C side's problem, exactly
as in C.

### D23 — `string` is not an FFI return type

A C function may return `cstring` (a NUL-terminated pointer) but not `string`,
because `string` is an owned, length-carrying value the C side cannot build.
The parameter direction accepts `string` (it is copied into a per-call buffer),
so the rule is one-directional and documented beside it (§4.5).

### D24 — `type()` of a `struct` is `"map"`

A struct literal *is* a map: it is interchangeable with a map literal, it
serializes as a map, and `map.clone()` accepts it. Giving it a runtime tag
would change equality (`type(a) == type(b)` would start distinguishing two
structs), `std.json`'s rendering and the FFI struct marshalling, for a name the
checker already knows statically. A *class* carries its name because an
instance's method table is per-instance state that a plain map does not have.
The gap is documented in §3 and §4.6.

### D27 — `struct`/`enum` are metadata, `class` is a value

A `struct` and an `enum` are compile-time metadata: they emit no bytecode, they
are exported as metadata (a probe), and an importer cannot read them from the
module table. A `class` is a runtime value (a constructor function whose
instances carry a method table). The difference is intentional: a struct is a
shape, an enum is a set of constants, and neither needs a runtime object. Making
them values would add a table entry and a `GETGLOBAL` for something no program
observes.

### D28 — Class identity is the class name

An instance carries its class **name** in the map header, and structural
equality uses it. Two modules that both declare `class Point` therefore produce
instances that compare equal when their fields match, even though the
declarations are different. A per-declaration identity would need an id in
every instance header and would break the documented "an instance is a map plus
a name" model. The risk is documented: a library prefixes its class names
(`acme.Point`) or compares a field it controls. Revisiting this needs a major
version, because `==` would change for every existing program.

### D29 — A PascalCase file is a class module

A module whose last path segment is PascalCase exports exactly one public name,
the file name, and `import std.io.StringReader` binds the class itself. This is
a formal convention, not a special case bolted onto `import`: it makes
`StringReader(...)` work while a lowercase module keeps namespace semantics, and
the compiler enforces the shape (one public name, same name as the file).

### D30/D31 — Generics are limited

Generics exist on `struct` and `fn` only, and a generic name is not accepted
inside a union. Extending them to `class` needs the method table to carry the
type arguments and every backend's `memberGet` to substitute them; extending
them to a union needs the narrowing pass to bind a type parameter per
alternative. Both are recorded as limitations, not promised features, and the
error names the restriction rather than reporting an unknown type.

### D32 — `self` and `super` are contextual

`self` and `super` are not reserved words: they are recognised inside a class
body (and a method body) where they have a meaning. A program may keep using
`self` as an ordinary name outside a class. The pair is documented together
(§4.7.1) so the asymmetry ("`super` only in a child class, `self` in every
method") is one rule.

### D33 — The top level is not a function

`await` is allowed at the top level (the root chunk is drained before `HALT`),
but `spawn` and `yield` are async-only and `defer` is rejected there. A `defer`
at the top level would have to run at module teardown, which is a different
lifetime from the block it names, and `spawn`/`yield` exist to drive the
scheduler from inside a task. The asymmetry is documented in §4.9 and §6.11.

### D34 — `try`/`catch` are operators, not statements

There is no `try { } catch { }` statement. `try expr` (propagate an error
value) and `expr catch default` (recover) are prefix and infix operators over
error values, and `pcall` is the builtin that turns a *raised* error into a
value. One keyword per role: `try`/`catch` never introduce a block, so a reader
never has to decide which `catch` they are looking at. `Future.catch(cb)` is a
method name, not the keyword (D35 renames it anyway, for exactly this reason).

### D36 — `!!` is postfix only

`x!!` unwraps a non-nil value and raises otherwise. `!!` is lexed as one token,
so `!!x` is not double negation; `!(!x)` is. A language that reads `!!` as two
bangs in prefix position and one token in postfix position is a trap for both
the reader and the lexer, and the double-negation spelling is rare enough that
`!(!x)` costs nothing. Documented in §5.8.1.

### D37 — The entry point is a dual model, not C's `main`

A file with a top-level `fn main` calls it automatically after its top-level
statements; a file without one is a script and runs as written. Neither style
wins, because both are already in the corpus: a program that declares `main`
and calls it explicitly must keep working, and a script that never declared one
must not start requiring it. The call is emitted by the compiler as an ordinary
`main()` (with `args()` when the declaration takes an array), so the VM, the
AOT backend and WebAssembly agree by construction and no engine knows about an
entry point.

The automatic call is skipped in four cases, each with a reason: a top-level
expression reads or calls `main` (an explicit call must not run twice), a
top-level binding shadows the name (the call would target a non-callable
value), the file has `@Test` functions (the runner supplies the entry point),
and the build is a library (`--emit-object`/`--emit-shared` emit
`oskel_module_init`, not an entry point). Only the root chunk does it: a
module's `fn main` is an ordinary function. `native fn main`/`asm fn main` are
a compile error when the entry point would be emitted, because there is no body
to call. Documented in §1.1.

## Corrections

### D5 — `native fn` is top level only

§7.6 said a `native fn` "may only be declared at the top level of a file",
while §7.7 said `@MustUse`/`@Deprecated` are accepted on a `native fn` "at the
top level and inside a function body". The compiler settles it: a `native fn`
inside a function body is rejected with `'native fn' is only allowed at the top
level of a module` (`Parser::parseNativeDecl`), and `extern`, `asm fn`,
`export fn`, `struct`, `enum`, `class`, `interface` and `import` share the rule.
The real rule is therefore **top level only**, §7.6 was right, and §7.7 and
§7.7.1 were corrected: an annotation is accepted on a `fn` (top level or inside
a body) and on a *top-level* `native fn`. Nothing in the compiler changed; the
two sentences did.

### D6 — The type table names every type

The §3 table listed only the primitive types. It now also lists `ptr`,
`cstring`, the class name an instance reports, and it states explicitly that
`Future` is a **static** type (a future is a map at run time) and that a
`struct` reports `"map"` (D24). The table is the vocabulary `type()` can answer,
not only the primitives.

### D7 — Builtin naming convention

Two conventions, applied together:

- **A byte offset is spelled `byte*`.** `loadByte`/`storeByte` become
  `byteLoad`/`byteStore`. `byteAt`, `byteIndexOf` and `byteSlice` already
  follow it.
- **`byteLen` keeps its name.** It counts the bytes a *pointer handle* owns,
  while `byteLength` is already the *string* property (`s.byteLength`) and the
  `std.bytes.byteLength(s)` function. Renaming the pointer builtin to
  `byteLength` would give one spelling two meanings in two namespaces, so the
  docs state the distinction instead (`byteLen(p)` vs `s.byteLength`).
- **A conversion is spelled `XtoY`.** `intToPtr` and `ptrToInt` already do.
  The bit casts are renamed to match: `doubleBits`/`bitsDouble` become
  `doubleToBits`/`bitsToDouble`, and `floatBits`/`bitsFloat` become
  `floatToBits`/`bitsToFloat`.

Both spellings work and the deprecated one warns. The alias is resolved in the
**front end**, not in each engine: `include/builtin_aliases.h` is the one table,
and `Compiler::compileVariable` resolves the canonical spelling to the name the
engines implement at compile time, so the VM, the AOT image, WebAssembly and
arm64 all see one name and `include/native/builtin_catalogue.h` does not grow a
second entry per alias. The table resolves *towards* the historical spelling
for now; when the historical names are removed in the next major it is dropped
and the engines take the canonical spelling. The rewrite applies only when the
name is not bound by the program (a user global of the same name wins, D3).

The one wart of the transitional direction: a runtime error raised by the
engine still names the historical builtin, so `byteLoad(1, 0)` reports
`loadByte() expects a pointer value, got 'int'`. That goes away with the engine
rename; `tests/native_build_runtime_error_messages.oskl` and
`tests/native_build_wasm_errors.oskl` pin the historical wording until then, so
the rename cannot happen by halves.

### D8 — `At` means a byte offset

`parseIntAt`/`parseDoubleAt` scan a number starting at a **byte** offset, which
is what `At` means everywhere else (`byteAt`, `charAt`). The names are
`parseIntAtByte`/`parseDoubleAtByte`; the old spelling is an alias that warns.
The alias is resolved on a member name, before the receiver is emitted, so the
deprecated spelling reaches the same bound method and the receiver's static
type does not have to be known. The offset stays a byte offset, not a
code-point index: a string's cursor is a byte offset in all three engines
(§9.1).

### D9 — `unshift` is variadic

`push` accepts any number of values; `unshift` accepted exactly one. It now
accepts any number and inserts them in order at the front, so
`xs.unshift(a, b)` puts `a` before `b` before the old contents. The arity
message is gone rather than reworded: `push()` already accepts zero arguments
as a no-op that returns the receiver, and `unshift()` does the same, so the two
ends of the array read the same way. The change is backward compatible for
every valid program.

The x86-64 body cannot simply ask `oskel_block_ensure` for the length it
already has: an empty array's block is null, so a zero-length growth reports
"out of memory". The empty call returns before the growth instead.

### D10 — `reverse()` is the in-place pair of `reversed()`

`reversed()` returns a new array; `reverse()` reverses the receiver and returns
it, like `sort` (which sorts in place and returns the receiver) beside `sorted`
(which returns a copy). The pair makes the collection API self-consistent:
every copying method has an in-place sibling where one makes sense.

`reverse` swaps pairs from both ends of the receiver's own block, so it
allocates nothing and cannot fail on memory, on any engine. It is a new bound
method in `include/native/methods.h` (array selector 24), so the VM binder, the
x86-64 binder table and its selector table, the WebAssembly selector list and
the arm64 dispatch all carry it in the same change; a family that missed it
would answer `nil` for the name instead of failing loudly.

### D11 — One name for "await every future"

`joinAll` and `allFutures` did the same thing. `joinAll` stays (it names the
operation, "join all"), and `allFutures` becomes a front-end alias that warns
and resolves to `joinAll` (`builtin_aliases::kPreludeFunctions`). It is not an
`@Deprecated` annotation in the prelude: the prelude is compiled outside the
module body, where `registerDeprecatedDecls` returns early, so the annotation
would never be registered. `race` is unaffected: it is a different operation.

### D12 — `for ... in` keeps both spellings, one canonical

`for x in xs` is canonical; `for (x in xs)` is the same statement and stays
accepted. Removing it would break every program written in the parenthesized
style for a purely cosmetic gain, and the parenthesized form is what a reader
coming from C reaches for. The docs name the unparenthesized form as canonical
and the parenthesized one as equivalent.

### D13 — `extern` keeps two forms, not three

`extern "C" { ... }` (a block) and `extern fn ...;` (one declaration with the
implicit ABI) stay. `extern "C" fn ...;` is a third spelling of the second and
gets a deprecation warning; the next major removes it. The ABI string stays
(D14), so `extern "C" { }` is unchanged.

Implemented in the parser: the warning points at the ABI string and reads
`'extern "C" fn' is deprecated; write 'extern fn' or an 'extern "C" { }' block`.
`tests/filecheck/extern_c_fn_deprecated.oskl` pins the text and the position,
and the corpus moved to the two spellings that stay.

### D15 — `trait` is deprecated in favour of `interface`

`interface` and `trait` parse to the same declaration. `interface` is the
canonical spelling; `trait` warns and is removed in the next major, which frees
the word. A program that keeps `trait` keeps working for the deprecation
window.

Implemented as a parser branch: `trait` reports `'trait' is deprecated; write
'interface'` and then parses exactly like `interface`, so the contract, the
`implements` check and the bytecode are the same. `std/mem.oskl` and the
fixtures that used the alias moved to `interface`;
`tests/filecheck/trait_deprecated.oskl` pins the warning and
`tests/69_interfaces.oskl` keeps one live use so the alias cannot rot before it
is removed.

### D17 — `;` after an arrow body is optional

`fn f() => expr` is a declaration whose body is an expression, like a block
body. A trailing `;` after the block form is accepted and optional; the arrow
form required one, which is the same construct asking for a different
punctuation. The `;` becomes optional for the arrow form too, so both are
accepted and the formatter keeps writing one (a formatter may be stricter than
the parser, never looser).

The rule covers a class method's arrow body as well, which is the same
production. It has one trap worth stating in the reference: nothing but the `;`
ends an expression, so a program whose next line starts with `(`, `[` or a
binary operator must keep it, or the expression continues onto that line --
`fn f() => x` followed by `(1)` is the call `x(1)`.

### D18 — A `case` may be a single statement

`if`, `while`, `for` and `defer` accept a block or a single statement. A `case`
required a block. It now accepts a single statement too, so
`case RED: return "red";` is valid. A block stays valid and is what the
formatter writes when the arm has more than one statement.

`match` follows the same rule, because its statement form is the other
`case`-driven construct: an arm body is a block or one statement, and the bare
form is wrapped in a block, so the AST and the bytecode are identical. The old
"a match statement takes a '{ ... }' block per arm" error is gone with it; the
expression form of `match` is a separate grammar and is untouched.

### D19 — Annotation arguments accept `:` as well as `=`

`@Route(path: "/x")` now parses like `@Route(path = "/x")`, matching the map
literal syntax a reader already knows. `=` remains canonical (the docs and the
examples use it), and the two are equivalent. The parser normalises `:` to the
same named argument, so the annotation model is unchanged.

The separator is consumed as `=` when it is there and as `:` otherwise, so a
missing one still reports `expected '=' or ':' after the annotation field name`
instead of failing on the value. `tests/filecheck/annotation_colon.oskl` pins
both spellings against `--annotations-json`, which is the model they build.

### D20 — An enum value is not an `int` in a comparison

At run time an enum member *is* an `int`, so `Color.RED == 0` is `true`. The
type checker already rejects `let n: int = Color.RED`, so the two disagree.
The correction keeps the safety: `==`/`!=` between an enum-typed value and a
non-enum numeric value becomes a **warning** now and an **error** in the next
major, and `int(Color.RED)` is the explicit conversion. A comparison between
two values of the same enum stays valid, and so does a `switch` over the enum.
The warning names both spellings so the fix is mechanical.

### D25 — Overflow: literal and folded constant agree

A literal outside `int` range is a compile error (the lexer sees it). A
constant folded at compile time (`const X = 9223372036854775807 + 1;`) reports
`integer overflow in a constant expression; the value wraps around` as a
**warning**, and the program keeps the wrapped value. The two therefore already
agree on *detecting* the overflow; they disagree on the severity, and the next
major turns the fold into the same error the literal gets. Run-time wrapping
(D4) is unchanged: only a value the compiler computes itself is diagnosed.

### D26 — `Future` is in the type vocabulary

`Future` is a known type name (`isKnownTypeName`) and the compiler types
`await f()` from it, but §3 and §4.5 did not list it. Both do now, with the
note that it is a static type: at run time a future is a map with a `$future`
marker, so `type(f)` is `"map"` and the opacity is enforced by the checker
(`a Future is opaque; use 'await' to read its value`).

### D35 — `Future.onError` replaces `Future.catch`

`f.catch(cb)` reads like the `catch` operator and is not one. The method is
renamed `onError`, with `catch` kept as a deprecated alias for one minor
release. `then` stays: it has no keyword collision.

### D36 — Effects are annotations the compiler validates, not a type system

Oskel marks what a function body does to the world with `@Pure`, `@IO` and
`@Blocking`; the compiler propagates the two effects over the call graph and
rejects a `@Pure` function that does IO or blocks (docs/language.md §7.7.4).

**Why not a real effect system.** Koka/Frank-style rows put the effect in the
type: `fn read() : () -> io` composes, infers and is checked by the type checker.
That is the stronger design and the wrong one for this language, for three
reasons. The type surface is deliberately small — declared `int`/`double`
signatures, `any` as the only dynamic type — and an effect row is a new
kind of type, with unification, row polymorphism and error messages to match.
The value model has no room for it: a function is a closure value, so an effect
row would have to travel on the value, and the VM, the AOT backend and WASM would
each have to carry it at run time to check an indirect call. And the greatest
constraint of all: `oskel build` must emit identical bytes for a program with and
without the annotation, because the annotations are metadata (the same rule
`@MustUse`, `@Deprecated` and `@Public` follow). An effect is therefore a
*contract on a declaration*, checked where a declaration is visible, and the
honest limit is stated: a call through a value is reported as unverified rather
than proven.

**Why two effects and not one.** They answer different questions and the
scheduler needs the difference. `@IO` says the call reaches the operating system;
`@Blocking` says it can wait. `print` is IO and never blocks; a socket read is
both. Folding them would either forbid `print` in an `async fn` or hide the
blocking call the scheduler cannot survive — an `async fn` in Oskel runs on the
program's own thread, so a blocking call stops every other task with no run-time
symptom at all. That silent stall is the defect the model exists for.

**Why `@Pure` is fatal and the others are warnings.** A `@Pure` contradiction is
a lie the compiler can prove: the declaration says the body has no effect and the
body calls `print`. The other three describe a program whose shape the compiler
cannot fully see (a callback, a member call), so they are reported and the program
still runs. A `-Werror`-style switch to make them fatal is a separate decision
for every diagnostic code, not for this one (docs/BACKLOG.md §3 item 19).

**Why a host binding defaults to everything.** `extern "C"`, `native fn` and
`asm fn` have no body in this language, so nothing can be proven about them; the
default has to be "may do anything" or the check would be a fiction. The
annotation is then the author's narrowing — `@IO extern fn abs(...)` says the C
call reaches the library and does not block — and an *unannotated* binding inside
an `@Pure` function is refused, which is what catches the FFI call nobody
described.

## Scheduling

Phases are independent and each lands code, tests and `docs/language.md`
together:

| Phase | Scope | State |
| --- | --- | --- |
| 0 | This document | Landed |
| 1 | Docs corrections, builtin aliases, `unshift`, `reverse`, `allFutures` | Landed (see the entries above) |
| 2 | Deprecations: `extern "C" fn`, `trait`; relaxations: `;`, `case`, `@Ann(k: v)` | Landed |
| 3 | Type semantics: enum vs `int`, overflow in the folder, `Future` docs | Planned |
| 4 | Declarations and export: struct/enum metadata, class identity, generics | Accepted as documented |
| 5 | Errors: `Future.onError` | Planned |
| 6 | Verification: the corpus, `docs/language.md`, the changelog, the `std` grep | Every phase |

A phase that is `Planned` has its decision fixed here, so the implementation is
mechanical and reviewable. A phase that is `Accepted` will not change; its
entry is the answer to "why is it like this?".
