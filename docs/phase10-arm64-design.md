# PHASE 10.3f — the arm64 macOS slice (design)

**Status: done but for the named gaps.** The arm64 slice has the encoder, the
Mach-O container, the lowering (`arm64::lowerArm64Chunk`), the runtime prelude
and `arm64::lowerArm64Program`, which composes a whole image; `arm64_runtime_test`
runs the fixtures on an arm64 macOS host and checks the words, the object and
the image on every host. The lowered surface is the portable one: scalars and
their conversions, string constants, closures and variadics, arrays, maps
(literal/index *and* method keys), ranges (`..`, `..=`, `range(n)`,
`range(a, b)`), classes with inherited methods and shared tables, the whole
bound-method surface over `member_get`/`bound_call`, `pcall`, the error surface
(`error`, `isError`/`$isError`, `$nonNull`, `assert`, `panic`, `repr`), the four
bit casts, the pointer builtins (`cstring`, `buffer`, `bufferPtrAt`, `cstr`,
`byteLen`, `loadByte`, `storeByte`, `intToPtr`, `ptrToInt`, `free`) with the
`arenaMark`/`arenaRelease` pair, every string method and `std.math`. The CLI
routes the target: `oskel build --target macos-arm64`/`aarch64-macos-aapcs64`
emits the Mach-O object and closes it with the host C compiler or `--linker
own`; an opcode the lowering cannot express throws instead of emitting a wrong
image. Still open: the struct/callback/C-variadic half of the extern thunk
(§6 item 30), a bulk-string builder for `join`/`repr` (§6 item 70), the arm64
library block (§6 item 28) and the source snippet/`stack trace:` half of the
runtime error.

## Atomic follow-ups

Each closes with its own fixture; the order is the "Order of work" list below.

- **String constants and boxed upvalues** (step 4, done): a non-scalar `LOADK`
  reaches the `__const` data section through ADRP/PAGEOFF12, and a boxed upvalue
  uses the x86-64 runtime's cell layout.
- **Class instances** (done; `§6 #50`/`#56`, closed): `$setClass` stores the
  class name and the method map in the instance header and `member_get`
  consults it, so a method read binds the receiver and `type()` names the class.
  This is what puts `std.mem` -- whose `Buffer`/`Span`/`Reader`/`Writer` are
  classes -- on an arm64 image; the pointer builtins it calls are lowered too.
- **Bound methods** (done; `§6 #56`, closed): `member_get`/`bound_call` over
  `include/native/methods.h` bind every array, map, string and range method, as
  a value and through the fused call, and a map *method* takes the type-tagged
  key (`§6 #50`, closed) while `m[1]` still canonicalises. What is left in this
  area is the bulk-string builder: `join` and `repr` concatenate per part, so a
  large join or container render is quadratic (`§6 item 70`).
- **FFI** (step 5, scalar surface done): the AAPCS64 extern thunk marshals
  every scalar and pointer class; callbacks, a struct by value and a C variadic
  are still refused by name.
- **Unwind** (step 6, done): arm64 compact unwind and `LC_FUNCTION_STARTS`.
- **The CLI** (step 7, done): `aarch64-macos-aapcs64` routes to
  `arm64::lowerArm64Program`; what is left is re-enabling the execution tests on
  the arm64 runner.
- **The library block** (`§6 #28`): the ADRP/PAGEOFF12 pair for `oskel_data`,
  which is what a `--emit-object` library needs before arm64 can build one.

## Why a slice is a backend, not a container flag

The Mach-O arm64 container is the easy half. The hard half is the machine code:
`src/frontend/native/codegen.cpp` emits x86-64 encodings, `runtime.cpp` is a
hand-written x86-64 runtime, and `lower.cpp` assumes the System V register file
(`rbp` as the Oskel register-file base, `rax`/`rdx` as the return pair, `r13`/
`r14` as the arena cursor/end, `r15` as the globals base). Re-labelling the
container would run x86-64 bytes on arm64 and fault on the first instruction.

So the slice is a **new backend**: an AArch64 `CodeGen`, an AArch64 runtime
prelude and an AAPCS64 extern thunk. The lexer, parser, bytecode compiler, value
model and standard library are unchanged.

## 1. Target and container

- `Target::macArm64()` — `aarch64-macos-aapcs64` (done: named, rejected cleanly
  while there is no emitter).
- The object half is done: `buildRelocatableObject(Target::macArm64(), ...)`
  emits `CPU_TYPE_ARM64` and the four AArch64 relocation shapes (`BRANCH26`,
  `PAGE21`, `PAGEOFF12`, `UNSIGNED`) through `ExternalRef::kind`, pinned by
  `arm64_object_test` on every host.
- The lowering starts with `arm64::lowerEmptyMain` (`include/native/arm64_lower.h`):
  a frame record, a zero return value and `ret`. `arm64_lower_test` wraps it in
  an `MH_OBJECT` and links a structural `MH_EXECUTE`, fixing the entry
  convention before any opcode is ported.
- `arm64::lowerArm64Chunk` lowers the scalar surface over a 16-byte register
  file based at x19: `LOADK` (nil/bool/int/float/double/string), `MOVE`, the
  integer arithmetic and comparison opcodes, `UNOP`, the branches,
  `GETGLOBAL`/`SETGLOBAL`, `DECLLOCAL`/`SETLOCAL`/`GETLOCAL`,
  `ARENA_MARK`/`ARENA_RELEASE`, `CALL`, `RETURN` and `HALT`; any other opcode
  throws `LoweringError`.
- The runtime prelude and entry are done (`arm64::emitRuntimePrelude`):
  `oskel_write` and `oskel_exit` call libSystem's `write`/`exit` through
  `BRANCH26` relocations. `arm64::lowerArm64Program` composes a whole image:
  `oskel_fail`, the integer arithmetic and comparison helpers, `oskel_call`, a
  `print` over `str`/`int`/`bool`/`nil`, the globals table (seeded with
  `print`), the locals area and a `main` that preserves the callee-saved `x22`.
  `arm64_runtime_test` checks the words, the object and the image on every host
  and runs a hello, an arithmetic, a loop, a bool/nil/branch, a functions, a
  captures, a float/double arithmetic, a float/double print and a variadic
  fixture on an arm64 macOS host. Closures/user functions, float/double
  arithmetic and printing, string equality, variadic functions (a `rest...`
  parameter packed into a fixed `AotArray`) and arrays (`NEWTABLE` literal,
  indexing with negative counts, append/grow through `SETTABLE`, `for-in`
  through `ITER` and `length`), maps (`NEWTABLE` literal, string-keyed
  `GETTABLE`/`SETTABLE`, `for` key/value and `length`) and the string
  core (concatenation, ordering, `length`/`byteLength`, indexing and
  `for c in s`), `str()`/interpolation, slicing and the string methods are
  done, and so are `int`/`float`/`bool`/`isError`: the conversions follow the
  VM's own parse, so `int` takes its base from the literal prefix and `float`
  keeps a non-finite text only when it is spelled `inf`/`infinity`/`nan`, both
  parsing a trimmed, NUL-terminated copy with `strtoll`/`strtod`.
- The executable half is done structurally: `linkMachOExecutable` accepts
  `aarch64-macos-aapcs64`, writes `CPU_TYPE_ARM64`, a 12-byte
  `adrp`/`ldr`/`br` stub per import, and applies `BRANCH26`/`UNSIGNED`
  relocations (`link_macho_arm64_test`). `PAGE21`/`PAGEOFF12` and arm64 `-r`
  are rejected until the emitter needs them.
- `macho.cpp`: an `MH_EXECUTE` with `CPU_TYPE_ARM64` / `CPU_SUBTYPE_ARM64_ALL`,
  `LC_BUILD_VERSION` (platform macOS), `LC_MAIN`, `LC_LOAD_DYLINKER`,
  `LC_LOAD_DYLIB` (libSystem), `LC_SYMTAB`/`LC_DYSYMTAB`, `LC_DYLD_INFO_ONLY`,
  `LC_FUNCTION_STARTS`, `LC_UUID` and `LC_CODE_SIGNATURE`.
- `__TEXT`/`__DATA`/`__LINKEDIT`; `__stubs` entries are `adrp x16, ...;
  ldr x16, [x16, #...]; br x16`; a non-lazy `__got`; the same dyld bind stream
  (the opcodes are CPU-independent).
- `__unwind_info`: arm64 has its own compact encodings (`UNWIND_ARM64_MODE_*`).
  Every lowered proto starts with `stp x29, x30, [sp, #-16]!; mov x29, sp`, so
  it is `UNWIND_ARM64_MODE_FRAME` plus the x19/x20 pair bit when the body needs
  a register file. The frame record is always emitted, so
  `UNWIND_ARM64_MODE_FRAMELESS` never describes one of our functions; and since
  the unwinder restores `sp` from x29, the encoding carries no stack size, which
  is what lets a frame of any size be described exactly.
- The ad-hoc signature (`codesign.h`) is CPU-independent and is reused as is.

## 2. ABI (AAPCS64)

- Arguments in `x0`–`x7`, return in `x0`/`x1`, callee-saved `x19`–`x28` plus
  `x29` (fp) / `x30` (lr), `sp` 16-byte aligned at every call, `bl`/`ret`,
  `stp`/`ldp` for pairs.
- Oskel's register file keeps the same virtual convention, remapped: the
  register-file base to `x19`, the arena cursor/end to `x20`/`x21`, the globals
  base to `x22`, scratch to `x9`–`x15`.
- Extern thunk: `x0`–`x7` integer, `v0`–`v7` FP, `x8` for an indirect result
  (struct return), stack arguments from `sp + 0` (no shadow space), 16-byte
  alignment. The struct-by-value and callback surface follows AAPCS64's
  homogeneous floating-point aggregate rules.

## 3. Codegen

- `arm64::Encoder` (`include/native/arm64.h`, done in step 1): a standalone
  encoder that mirrors the x86-64 `CodeGen` API (`movImm`, loads/stores,
  arithmetic, branches, calls). The x86-64 `CodeGen` interface is x86-specific,
  so this is a parallel encoder, not a re-parameterised one; a common lowering
  interface is a later refactor.
- `lower.cpp` is mostly target-agnostic (it emits through `CodeGen`); the parts
  that hand-encode x86-64 (`divUnsigned` zeroing `rdx`, `sqrtsd`, the SSE
  rounding stubs, `mt19937_64` draws) need arm64 equivalents (`udiv`/`msub`,
  `fsqrt`, `frint*`).

## 4. Runtime

- `runtime.cpp` is a large hand-written x86-64 blob; the arm64 runtime is a
  parallel implementation of the same helpers (print, `toStr`, `repr`, the
  operators, iteration, member access, the collection methods and builtins).
- The entry prelude reaches libSystem; the C runtime supplies `_start`.

## 5. Testing

- Structural, on every host: extend `link_macho_test` for the arm64 header, load
  commands, stubs, bind stream, `LC_FUNCTION_STARTS` and `__unwind_info`. Its
  `-r` case merges two arm64 objects and follows a `BRANCH26` through the
  executable, because the merge re-emits each relocation with the type, the
  pcrel bit and the length the object carried.
- Execution, on `macos-latest` (arm64): `arm64_runtime_test` runs the prelude
  image and checks stdout; `build_hosted_own_macos` runs a real program and
  compares it with the VM once the CLI routes the target (step 7). Until then it
  only checks `file` on the arm64 runner.
- Parity: an AOT fixture (`tests/native_build_*.oskl`) compared with the VM,
  byte for byte, like the x86-64 ones.

## Order of work (each its own PR)

1. (done) `arm64::Encoder` plus encoding unit tests (no runtime yet).
2. (done) arm64 Mach-O container plus structural tests (still not executable).
3. (done) The runtime prelude and entry: `arm64::emitRuntimePrelude` emits
   `oskel_write`/`oskel_exit` over libSystem, and `arm64::lowerArm64Program`
   composes the whole image (helpers, `oskel_call`, `print`, the globals table,
   the locals area and `main`). `arm64_runtime_test` checks the words, the
   object and the image on every host and runs a hello, an arithmetic, a loop
   and a bool/nil/branch fixture on `macos-latest` (arm64).
4. (done, apart from the bulk-string builder) The rest of the language: a
   string constant reaches `__const`, a boxed upvalue uses the x86-64 cell
   layout, a map key that is not a string canonicalises through `oskel_map_key`,
   and the string methods, float/double printing and the parity fixtures are in
   `tests/native_build_arm64.oskl`. `join`/`repr` still concatenate per part
   (`§6 item 70`). The numeric builtins landed here:
   `sqrt`/`floor`/`ceil`/`round` (`fsqrt`, `frintm`/`frintp`/`frinta`), the
   six libSystem primitives, `double()` over every type it accepts and
   `panic()`, which is what makes `std.math` run in an arm64 image.
5. (done) The AAPCS64 `extern "C"` thunk for the scalar surface:
   `collectExternThunks`/`emitExternThunk` in `arm64_lower.cpp` classify the
   parameters (x0-x7 integer and pointer, v0-v7 floating, stack from `sp + 0`
   for whatever does not fit), stage every argument in the frame and load the
   ABI registers last, call the symbol through one `bl`, and box the result per
   return class (`cstring` as an `AotPtr` of kind `CString`, `ptr` as `Void`,
   NULL as `nil`). Still open: a struct by value (the <=16-byte x0/x1 pair and
   the larger one through memory or x8), HFA rules, callbacks through a
   `MAP_JIT` page (`pthread_jit_write_protect_np`) and a C variadic -- each is
   refused by name today, which is what keeps the wrong registers unreachable.
6. (done) Unwind and function starts for arm64: every lowered function becomes a
   local `__text` symbol (rebuilt into `LC_FUNCTION_STARTS`) and a
   `__compact_unwind` entry (`UNWIND_ARM64_MODE_FRAME`), which `oskelld` and
   `ld64` close into `__TEXT,__unwind_info`. `arm64_object_test` and
   `link_macho_arm64_test` pin the entries, the encodings and the start table.
7. (in progress) Container rendering: `oskel_repr` answers the whole text of an
   array or a map as one `AotString`, and `print`/`str` both call it. A string
   inside a container is quoted (the VM's `repr` form) while a bare `print` of
   one is not, and a value past depth 8 renders `...`, which is the VM's rule
   for a nest too deep to walk. The pieces are joined with `oskel_concat`, so a
   large container is quadratic until the backend grows a string builder; the
   map key is the entry's canonical key, which is the text itself for the only
   key type the lowering accepts (a string). With this the acceptance fixture
   `tests/native_build_arm64.oskl` runs end to end on an arm64 image.
8. Re-enable execution on the arm64 runner.
9. (done) Ranges and the error surface: `..`/`..=` build the 16-byte
   `AotRange` (`oskel_range_new`/`oskel_range_fn`), `len`/`length` answer the
   saturated distance, `==` compares the bounds (a fresh header per `..` makes
   identity useless) and `str`/`print` render `a..b`/`a..=b` through
   `oskel_range_str`. `error(message[, code])` builds the 16-byte `AotError`,
   `isError`/`$isError` read its tag, `$nonNull` (`a!!`) answers its argument
   or raises the VM's sentence, `.message`/`.code` are the two members,
   `str`/`print` render the message bare and `repr` renders `error("x")` /
   `error("x", 3)`, `assert` reports its string argument (or `assertion
   failed`) and `panic` reports `str(value)` -- an error's message included --
   through `oskel_fail` with exit 70, the VM's wording.

10. (done) Source positions: `arm64::lowerArm64Program` takes a `DebugSource`
    and, when it names a path, reserves two hidden globals after every user
    global. The lowering publishes `(line, column)` into them before an
    instruction whose position changed and at every jump target -- a
    deduplicated store is stale on a path that reached the instruction from
    somewhere else -- and `oskel_fail` prints `oskel: FILE:LINE:COL: ` before
    the message, the x86-64 prefix and the VM's position. The blobs and the
    slots exist only when a path does, so `--no-source-positions` keeps the
    image byte for byte. Still missing are the snippet (`--source-snippet`) and
    the bounded `stack trace:`, which need the source text and the function
    range table the x86-64 backend carries.

## Invariants

- The x86-64 paths stay byte-identical; the arm64 work is additive and gated by
  `Arch::Aarch64`.
- Never emit an arm64 container around x86-64 bytes. An opcode the lowering
  cannot express raises (exit 65, no output), never a mis-compiled image.
