# Start here

One page to get from "I cloned it" to "I can change it". The reference is
[`architecture.md`](architecture.md); this is the route into it, the commands
that work on a fresh checkout and the five mistakes that cost a session each.

If you only read one more thing, read the value model and the runtime contract
chapters of [`architecture.md`](architecture.md#3-the-value-model). Everything
else in the engine is downstream of those two.

---

## The model in one screen

```text
 .oskl ──lexer──► tokens ──parser──► AST ──compiler──► Bytecode ──write──► .oskc
                                                          │
          ┌───────────────────────────────────────────────┼──────────────────────────────┐
          ▼                                               ▼                              ▼
   VM (`oskel`)                               AOT (`oskelc`)                        WASM
   the reference engine                       x86-64 and arm64,                     wasm32 module
   + a JIT for hot protos                     freestanding or hosted                + a JS/WASI host
```

Three engines, one language, and one rule: **the VM's answer is the right
answer**. When two engines disagree, the other one has a bug.

What they share is the front end — lexer, parser, compiler, the `Bytecode`, its
`.oskc` form, the value vocabulary, the target model and the FFI classes. What
each one re-implements is the execution loop, the allocator and its collector,
the builtin bodies, the error text and the entry prelude. That split is why
every test compares **output**, never internals.

---

## The five files to open first

| File | What it decides |
| --- | --- |
| `include/bytecode.h` | what an opcode is; the instruction set is the contract between the front end and all three engines |
| `src/core/value.h` | what a value is in the hosted engine (`VType`, 16 bytes: a tag plus a union) |
| `include/native/value.h` | what a value is in a compiled image (`AotTag`, two 64-bit words passed in two registers) |
| `src/frontend/compiler.cpp` | how an AST becomes bytecode: scopes, slots, the loop and defer stacks |
| `src/runtime/vm.cpp` | the dispatch loop, frames, calls, errors — the behaviour every backend must match |

Two more, once you know which side you are on: `include/native/target.h` (what
a destination can do, and which `LinkMode` it has) and
`src/frontend/native/lower.cpp` (how bytecode becomes machine code).

---

## Run it, build it, see it

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
```

```sh
# run a program on the VM (the reference)
./build/oskel examples/fibonacci.oskl

# compile it to a self-contained native binary and run that
./build/oskel build examples/fibonacci.oskl -o /tmp/fib && /tmp/fib

# write the .oskc image, then run the image instead of the source
./build/oskelc -c examples/fibonacci.oskl -o /tmp/fib.oskc
./build/oskel /tmp/fib.oskc

# look at the bytecode: one line per instruction, with its liveness
./build/oskelc --dump-register-plan examples/fibonacci.oskl

# the suite (the configure step globs the fixtures, so re-run it after adding one)
(cd build && env -u OSKEL_MODULE_ROOT ctest --parallel 4)
```

A `build/` directory that was configured somewhere else — copied from another
machine, or left behind by a moved tree — keeps the old baked standard-library
path and every `import std.*` fails. Point the shell at the tree instead of
reconfiguring: `export OSKEL_STDLIB=$PWD/std`.

The build produces `oskel` (VM + JIT + builtins), `oskelc` (front end + AOT
backend + linkers), `oskelld` (the linker), `oskelp` (the project manager),
`bindgen` (C bindings), `oskeldoc` (documentation) and `oskelint` (the linter).
The first two are deliberately disjoint: `oskel` links no AOT backend and
`oskelc` links no interpreter, and two tests fail the build when that slips.

Exit codes you will meet: `64` usage, `65` compile or lowering refusal, `66`
unreadable file, `70` runtime error.

---

## The four ideas, one paragraph each

### Values

A value is a tagged 16-byte word: `nil`, `bool`, `int`, `float`, `double`,
`string`, `array`, `map`, `range`, `error`, `ptr`, a closure, and two internal
tags that must never reach a program (`Unset` for an unassigned global,
`Unbound` for a method body in a shared class table). The hosted engine
refcounts its objects and runs a cycle collector; a compiled image allocates
from a bump arena and reclaims with rewind scopes plus an emitted mark/sweep
collector. Full detail: [the value model](architecture.md#3-the-value-model).

### The runtime contract

A frame owns a register window, a cell array for locals and the proto it runs;
`CALL` reads its arguments out of the **caller's** window, so a call allocates
nothing. Emitted helpers agree on which registers survive (only `rbx` and `r12`
across a runtime call; `r13`/`r14` are the arena cursor and end and `r15` is
the global table), on 16-byte stack alignment at every call, and on the shape
of a raised error. Full detail: [the runtime contract](architecture.md#4-the-runtime-contract).

### The module ABI

An import is resolved at compile time against the provider's source, so what a
module exports is decided once and recorded: public top-level names, the class
shape of a PascalCase module, host requirements (`kOskcNeeds*`) and annotation
declarations. The compiled form is the `.oskc` image, versioned, and the same
front end is exposed to tools as a C ABI. Full detail: [the module ABI](architecture.md#5-the-module-abi)
and [the image](architecture.md#54-the-oskc-image).

### Portability

Supported means Linux, Windows and macOS, on every engine and backend that
applies: the VM, the AOT image (freestanding and hosted) and WebAssembly. A
target that cannot host a capability **refuses it by name** with exit 65 — it
never emits a mis-compiled image and never falls back to different semantics —
and a fixture pins the refusal. Parity is proved by running the same source on
the VM and on the backend and comparing the output byte for byte. Full detail:
[portability](architecture.md#6-portability).

---

## How a change travels

| You change | It also touches | What proves it |
| --- | --- | --- |
| an opcode | the compiler's emit, the VM dispatch, **every** JIT table, the AOT lowerer, the WASM emitter, `.oskc` if serialised | `compiler_test`, `jit_test`, a parity fixture |
| a builtin | `addNative`, the AOT `builtins` map, the WASM binding, the VS Code grammar | `check_builtin_parity`, `tests/native_build_*` |
| a keyword or type name | lexer, parser/AST, and the editors' grammars, snippets and templates in `oskel-lang/oskel-vscode` and `oskel-lang/oskel-netbeans` | their CI (checks the vocabulary against this tree) |
| a standard-library module | the portable primitive surface, a `kOskcNeeds*` bit if it is hosted-only | a VM fixture and its AOT/WASM twin |
| a target | `Target`/`LinkMode`, the prelude, the object writer, the linker | a structural unit test and an execution or refusal fixture |

---

## Five traps

1. **The VM is the reference, not the AOT backend.** A divergence is a bug in
   the other engine, even when the binary looks faster or more sensible.
2. **`OSKEL_MODULE_ROOT` leaks into CTest.** Export it in a shell to run one
   script and every module test fails in 0.01 s afterwards. Pass it per command,
   and run the suite with `env -u OSKEL_MODULE_ROOT ctest`.
3. **Fixtures are globbed at configure time.** A new `tests/*.oskl` is invisible
   until `cmake -S . -B build` runs again; the build alone will not pick it up.
4. **`oskel` has no AOT backend and `oskelc` has no VM.** A reference from
   `cli.cpp` to the lowering pulls the whole backend into the engine, and a
   reference from the front end to `VM::` pulls the interpreter into the
   compiler. Both are caught by tests, but only after a full build.
5. **A feature is not done on one engine.** It lands with the AOT (or WASM)
   path in the same change, a fixture that compares the output, the grammar
   entry if it is syntax, and the packaging change if it ships a new binary.

---

## Where to go next

| You want | Read |
| --- | --- |
| the whole design in depth | [`architecture.md`](architecture.md) |
| the shortest route for your job | [reading paths](architecture.md#11-reading-paths) |
| the rules, the phases and the conventions | [`../DEVELOPMENT.md`](../DEVELOPMENT.md) |
| which test layer to extend | [`testing.md`](testing.md) |
| the traps behind each invariant | [`../AGENTS.md`](../AGENTS.md) |
| what is still missing | [`BACKLOG.md`](BACKLOG.md) |
| how a phase was designed | [`phase6-design.md`](phase6-design.md), [`phase10-arm64-design.md`](phase10-arm64-design.md), [`phase11-async-design.md`](phase11-async-design.md), [`phase14-arena-design.md`](phase14-arena-design.md) |
| the language itself | [`language.md`](language.md) |
