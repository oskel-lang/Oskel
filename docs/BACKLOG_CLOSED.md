# Oskel backlog — closed items

Everything here is finished, decided or out of scope. The active list lives in
`docs/BACKLOG.md`; an item leaves that file when its work lands, so a gap in a
section there is an item that is recorded here. Item numbers are stable and never
reused, so a `§N #M` reference resolves in this file when the item is not in the
active one.

The first part keeps the full text of the items that were closed while they were
still in the active list; the index at the end lists every closed item, including
the ones that only ever had a one-line record.

---

## Full write-ups

### 1. VM (`src/runtime/vm.cpp`)

3. **[P2]** `namespaceHint` walked every global, and descended into every map
   it reached, on each failed `GETGLOBAL`, so a typo repeated in a loop or a
   REPL re-ran the whole walk on every turn. The answer is now cached per
   queried name in `VM::hintCache_`, keyed by a `VMShared::globalsGeneration`
   counter that `defineGlobal`, `clearGlobals` and `SETGLOBAL` bump, so a
   repeated typo costs a hash lookup and any new global invalidates the answers
   that could name it. A map write (`m[k] = v`, `m.field = v` and the
   `map.set`/`delete`/`clear`/`merge` builtins) invalidates them too, because a
   namespace member can appear or disappear without a `SETGLOBAL`: the hook is
   `Runtime::noteMapMutation`, which the VM answers with one relaxed load until
   the first hint is built, so a program that never hits a typo pays nothing.
   The cache stores the empty "no hint" answer too and is bounded at 256 names
   so a long session cannot grow it without limit. The walk itself is unchanged:
   breadth-first, sorted roots, depth cap 8. `VM::hintWalkCount()` exposes the
   number of walks the cache did not serve, and
   `tests/vm_test.cpp::testNamespaceHintIsCachedAndInvalidated` pins a repeated
   hit, a different name, invalidation by both `defineGlobal` and a program
   `SETGLOBAL`, and the three map-write paths.

4. **[P2]** `callNative` always copied the arguments for reentrancy safety,
   even when the native never reenters. `CALL` now fills one argument vector per
   native call depth (`VM::nativeArgsSlot`, a `std::deque` so a growing depth
   never moves the slot a live call is reading) and `callNativeAt` borrows it
   and clears it on the way out, so a builtin in a loop allocates nothing. A
   builtin that re-enters the VM (`map`, `filter`, a comparator) runs one depth
   deeper and takes the next vector, which is what keeps the outer call's
   arguments valid -- the reason the copy existed. `len()` 5M times 1.29 s ->
   1.22 s (82 -> 67 ns per call), a mixed loop of 4M builtin calls 0.71 s ->
   0.66 s. `tests/vm_test.cpp::testNativeCallReusesOneBufferPerDepth` pins the
   arity change (a 3-argument call followed by a 1-argument one) and the nested
   depth (`map` inside `map`); without the depth loop the nested case corrupts
   the heap.

5. **[P2]** `CALL` copies the arguments into a `std::vector` before
   entering the frame, one allocation per call. Pass a view into the register
   window.

   `CALL` now reads `R[a+1 .. a+argc]` in place: `pushOskelFrameFromWindow`
   shares one `pushFrameImpl` body with the vector entry point, and the JIT's
   `jitFor`/`JitFunction::call` take a borrowed `const Value*` window, so only a
   native still takes a vector, and it no longer builds one per call (§1 #4).
   The arguments are *copied* into the new window, so the caller's
   registers keep their values. `fib` (2.7M JIT calls) 847 -> 771 ms, `classes`
   (600k interpreted calls) 1261 -> 1249 ms; `vm_test`'s
   `testCallReadsArgumentsFromTheWindow` pins the copy semantics and the
   variadic packing.

6. **[P2]** `scratchCells_` grew without bound across nested calls and was
   never reclaimed until the next `run()`: each `VM::call` kept the cell that
   carried its result, and the vector kept one slot per depth a program had
   ever reached.

   `VM::call` now clears the cell once it has read the result (the returned
   `Value` is authoritative; the cell is only the fallback for the
   implicit-return edge case) and drops every slot below the current depth,
   keeping this level's cell so a sibling call reuses it instead of allocating
   one. The unwind path does the same after `unwindFramesTo`, so a callee that
   raises does not leave a partial result alive. `VM::scratchCellCount()` and
   `VM::scratchCellValue(depth)` expose the state, and
   `tests/vm_test.cpp::testScratchCellsAreReleasedAfterNestedCall` pins the
   cleared cell after a normal return, a re-entrant `map` callback repeated 50
   times (the vector stays at one slot) and a `panic` unwind.

7. **[P3]** `Jit::get`/`getHot` keyed an entry on the `Bytecode` object alone,
   so a proto edited after it was compiled (an embedder rewriting `code` or
   `constants` and running the chunk again) was served the body compiled from
   the old content.

   `Bytecode` gained a `revision` counter and a `touch()` that bumps it. The
   cache entry records the revision it compiled, and a mismatch recompiles:
   `get` replaces the body in place (the key keeps its single place in
   `order_`, so a stale duplicate cannot evict the fresh entry) and `getHot`
   restarts the call count, so the edited proto gets the same cold calls a
   fresh one would. The compiler and the loader leave the counter at zero;
   `VM::prepareSharedMethodTables` writes `sharedMethodSlot`, which the JIT
   does not read, so it does not bump it. `tests/jit_test.cpp` rewrites
   `add`'s `ADD` into `SUB`, calls `touch()` and checks the recompiled body
   (42 -> -2), the single cache entry and the tiered reset.
8. **[P3]** The frame's register window was derived in two places: the VM's
   `pushOskelFrame` took `max(numRegisters, numParams)` and the JIT's analysis
   took the same max, so a change to the floor had to be made twice and a
   hand-built proto could make one of them disagree with the compiler.

   Both windows now come from `Bytecode::frameRegisters()`/`frameLocals()`, the
   single derivation (the register floor is `numParams`, the local count is
   clamped at zero for a corrupt image). The compiler still records a
   high-water mark that already includes the parameters
   (`maxReg_ = max(maxReg_, numParams)`), so for a compiled proto the accessor
   returns `numRegisters` unchanged; the floor only matters for a proto built
   by hand or loaded from an old image. `tests/compiler_test.cpp::
   testFrameWindowsComeFromOneDerivation` pins the floor, the local clamp and
   the compiled-proto case.

9. **[P1]** The dispatch loop re-read the current frame's chunk, its
   instruction count and its register window once per instruction, and every
   register or local access went through a bounds check that built its failure
   message in line.

   The frame's chunk, `size` and its two windows are now cached and refreshed
   only when the frame count or a shared-stack data pointer changes -- a nested
   `call()` that grows and shrinks the stack leaves the same count behind a new
   `data()`, so the pointer is compared too. The opcodes that cannot call back
   into the VM index the window directly (a debug `assert` re-checks it);
   anything that may re-enter (a native, a builtin, a closure) keeps the
   checked accessor, whose failure path moved out of line so the accessor
   inlines. The `int`/`int` case of `+ - * / %` and of the four comparisons is
   inlined and falls back to `ops::binary`/`ops::lessThan` for every other tag
   pair, so the promotions, the messages and the `INT64_MIN / -1` guards are
   untouched. `classes` 1219 -> 1047 ms, `arrays` 142 -> 122 ms, `strings`
   27 -> 24 ms, and a 20M-iteration `%` loop (which the JIT rejects) 4573 ->
   2429 ms.

10. **[P1]** Every parameter and local of an interpreted call allocated a
    `Cell` (a `makeRef`, so a `malloc` plus a GC registration).

    A finished frame now moves the cells no closure captured into `cellPool_`
    (`Ref::unique()` decides: a captured cell has another owner), and
    `DECLLOCAL` takes one from the pool instead of allocating; a loop body that
    redeclares the same slot reuses its cell in place. A call with no parameters
    ~96 -> ~80 ns, a four-parameter call ~332 -> ~260 ns; `classes` 1057 -> 991
    ms, `arrays` 120 -> 104 ms, `strings` 25 -> 23 ms, `fib` 559 -> 493 ms.

11. **[P1]** Every `GETGLOBAL`/`SETGLOBAL` took the shared-table mutex
    even in a program with no worker thread. The lock is now taken only while
    `runtimeThreadCount() > 0`: the counter is bumped before a worker starts and
    dropped after it stops, so a zero count means the main thread is the only
    one that can reach the table. A global read+write pair costs ~104 -> ~67 ns
    per iteration.

12. **[P1]** `xs.push(i)` allocated a `Function` per call: the member
    read bound a fresh closure (`makeNative` + `trackNativeCapture`), so 300 ns
    of a 300 ns call was the binding.

    The compiler now marks a member access that is only a call callee (the
    `GETTABLE` right before the argument list), and the VM resolves a marked one
    through a small cache keyed by receiver identity and member name; a member
    read as a value is not marked and still binds a fresh closure, which keeps
    `xs.push == xs.push` false, as the AOT backend already does. The cache holds
    the receiver strongly and not just its address: a string's bound method
    *copies* the text, so an entry keyed by address alone outlived the string
    and answered a later string allocated at the same address (which broke
    `padEnd`, `std.toml` and every other text module). A push costs ~296 -> ~69
    ns, a for-in loop over a built array ~120 -> ~75 ns per step, `arrays` 122
    -> 85 ms and `strings` 24 -> 20 ms.

13. **[P1]** Every `Map` carried a `std::unordered_map` name index, so a
    record, a config table or a class instance paid a hash node per key — more
    to allocate than the handful of keys cost to scan.

    A map now scans its `entries` while it holds at most
    `Map::kIndexThreshold` (8) of them and builds the index on the way past it,
    so a small map allocates its entries only and a large one keeps the O(1)
    lookup. `{x: 1, y: 2}` per iteration 233 -> 174 ns, `{}` plus one insert 172
    -> 128 ns, class construction 3843 -> 3390 ns, `classes` 994 -> 904 ms and
    `classes-shared` 867 -> 792 ms.

14. **[P1]** The VM built a method table and one closure per method for
    every instance. `Point(1, 2)` ran three calls (`$class$fields$Point`,
    `$class$methods$Point`, `$setClass`) and, for each method that captures
    `self`, a closure, its cell and a `methods` map, so a two-field class with
    one method cost 3.4 us per instance against 0.8 us without methods and the
    instance became a garbage cycle (map -> methods -> closure -> cell -> map)
    that only the collector could reclaim.

    The VM now shares one table per class, like the AOT backend (PHASE 6.8).
    `analyzeMethodBuilder` (`include/native/method_table.h`) is the single shape
    check both engines read: a `$class$methods$Name` builder with `self` in, a
    fresh map, one `CLOSURE` + `SETTABLE` pair per method and every method
    capturing exactly the builder's `self`. `VM::prepareSharedMethodTables`
    marks those protos at load, the builder's first call caches its table
    (`sharedMethodSlot`), and every later construction of the class answers from
    the cache without a frame. The stored bodies stay unbound: `memberGet` and
    the fused `boundMethodFor` bind the receiver (`ops::bindUserMethod`) and
    `pushFrameImpl` substitutes a cell holding it for upvalue 0 in *that* frame
    only, so the shared closure is never mutated and a reentrant call on another
    instance cannot see the wrong receiver. A reassigned method copies the table
    first, so the class's other instances keep the original.

    The VM shares under the same rules as the AOT, and both read them from
    `memberNamesReadAsValue`/`isShareableTable`: a method name read as a value
    anywhere keeps the class on the per-instance table (a read must answer a
    bound closure, and `p.m == p.m` answers the same one), and so does a
    `$super$Parent` entry or a method that never mentions `self`.

    Measured best of three on the development host: `cls_d` (fields and `init`,
    2M instances) 4650 -> 3190 ms, `cls_b` (plus a method that reads `self`)
    5910 -> 4190 ms, and `benchmarks/classes.oskl` 905 -> 710 ms. The WASM
    backend keeps the per-instance table: its `memberGet` is generic and has no
    per-proto flag to branch on yet (BACKLOG §6).

    Fixture: `tests/102_shared_method_table.oskl` (VM and AOT parity) pins the
    receiver binding, the reentrant `cross` call, the identity of a read, the
    copy-on-write reassignment and a loop over fresh instances.

### 2. Parser (`src/frontend/parser.cpp`)

6. **[P2]** `warn` deduped its warnings with a linear scan of
   `warnings_` per warning (O(n²) with many overflowing consts). A
   `warningKeys_` set now dedupes in O(log n) and the output order is unchanged.

7. **[P2]** The unary overflow warning read its position off the wrapping
   `Expr` while the binary case read the operator's (`BinaryExpr::opLine`/
   `opCol`), so the two agreed only because `parseUnary` happened to build the
   wrapper with the operator's position. `UnaryExpr` now carries `opLine`/
   `opCol` like `BinaryExpr`, `parseUnary` fills them, and both warnings read
   the node instead of the wrapper.
   `tests/filecheck/overflow_warning.oskl` pins the operator column in both
   shapes.

8. **[P3]** `parseRange` already rejected `1..2..3` with
   `range bounds cannot be ranges (use a variable for a chained range)`, and
   the suggested form (`let first = 1..2; let second = first..3;`) compiles, so
   the item was stale: the suggestion had shipped and nothing pinned it.
   `tests/filecheck/chained_range.oskl` pins the message, the position and the
   caret.

9. **[P3]** `atLambda` answered "is this a lambda head?" with its own scanner,
   which knew only `: Ident [?]`, so `(x: int | string) => ...`,
   `(f: fn(int): int) => ...` and `(b: Box<int>) => ...` were read as
   parenthesized expressions and failed with "expected ')' after the
   expression, found ':'". The head is now parsed with the real grammar
   (`parseParams` for the parenthesized form, `parseTypeAnnotation` for the
   bare one) and the token cursor is restored, so the lookahead cannot drift
   from what the parser accepts. A head that does not parse but is followed by
   a top-level `=>` still answers yes, so `(x: Nope) => x` reports the unknown
   type instead of a stray colon. `tests/09_lambdas.oskl` carries the union,
   callback and bare-union shapes, and
   `tests/compiler_test.cpp::testLambdaHeadIsParsedWithTheTypeGrammar` pins the
   shapes, the plain-parentheses cases and both diagnostics.

10. **[P3]** `parseTypeAnnotation` did not validate that a struct name is known
    at annotation time when the struct is declared later. The pre-scan already
    covered a *local* struct declared further down the file; what it could not
    see was a `struct` declared in another module, because a module's
    declarations are compile-time metadata and the importer never reads them.
    So the documented form `import { now, Date } from std.datetime;` bound `now`
    and failed on `Date` with `unknown type name, found 'Date'`, and the literal
    (`Date { year: 2026, month: 12, day: 11 }`), the wildcard and the qualified
    spellings failed with it. The parser now seeds an imported struct's name,
    type parameters and field names through a `StructScanner` -- the same cached
    per-module probe the enum, interface, class and annotation scanners use --
    in `seedImportedStructs`, which covers the selective, wildcard, qualified
    and aliased import forms. The compiler registers the shapes in
    `registerImportedStructs` from the root chunk and from every block, so
    `compileStructLiteral` validates an imported literal's fields against the
    declaration that lives in the other file, and a selective import accepts a
    struct name as an export (it binds nothing, exactly like an interface or an
    annotation). The FFI half of the item needed no work: those names are a
    fixed vocabulary (`isKnownTypeName`), never a declaration, so there is
    nothing to pre-scan. `tests/151_imported_struct.oskl` covers the four import
    forms, a generic instantiation, a nested literal and the run-time map
    behaviour on the VM and in a native image;
    `tests/errors/imported_struct_missing_field.oskl` pins the field
    validation.

11. **[P3]** `parseFullExpression` consumed an optional `;` before requiring
    `Eof` for every caller, so the terminator was a tolerance of the expression
    itself: string interpolation accepted `"${1;}"` (it compiled and printed
    `1`), where a `${...}` holds an expression and never a statement. The
    terminator is now the caller's decision
    (`parseFullExpression(bool allowTerminator)`): the REPL passes `true`,
    because an entry typed with its `;` (`x + 1;`) must still print its value
    instead of running as a statement that prints nothing, and interpolation
    leaves it off, which makes the `;` an error at its own position.
    `tests/filecheck/interp_semicolon.oskl` pins the message, the column and the
    caret, and `tests/repl/entries.in` gained `2 * 21;` with `42` as its
    expected output so the REPL half cannot regress silently.

### 3. Compiler (`src/frontend/compiler.cpp`)

16. **[P3]** `compileReplEntry` handles a comment-only entry (empty
    block, emits `HALT`); `repl_test`'s `testCommentOnlyEntry` pins it.

12. **[P2]** `resolveFromFrame` does not detect upvalue cycles between mutually
    recursive functions; the recursion can be deep.

    There is no cycle to detect: the chain a capture walks is the lexical
    nesting of the function being compiled, so it ends at the outermost
    function and never revisits a frame, and both guards cap the depth long
    before the walk matters (`kMaxParseDepth` = 128 levels of syntax, which is
    ~61 nested function bodies, and `kMaxCompileDepth`). The walk is a loop now
    regardless: it collects the levels, then appends one re-export per level on
    the way back, so the function no longer recurses at all. The runtime shape
    the wording hinted at -- a cell holding a closure that captures the cell
    back -- is the collector's job and was already correct: 200 000 dropped
    mutually recursive pairs stay at ~11 MiB. `tests/compiler_test.cpp` pins the
    descriptor chain (`testCaptureThreeLevelsUpReexportsAtEveryLevel`,
    `testTwoCapturesKeepTheirIndicesThroughTheChain`) and
    `tests/native_build_upvalue_capture.oskl` compares the capture shapes, the
    churn and the mutual recursion with the VM byte for byte. The `.oskc` images
    of the corpus are unchanged by the rewrite.

### 4. AST (`src/frontend/ast.h`)

1. **[P1]** The iterative teardown (`collectExprChildren` + `collectStmtChildren`
   + the destructor) needs each new node added in three places; a miss is a
   silent leak or a stack overflow. `collectNodeChildren` now names every
   expression and statement node's children in one place, and both destructors
   and `teardownAst` call it through `collectChildren`; a new variant
   alternative without a branch hits a `static_assert`. `YieldExpr` became an
   explicit leaf in the process, and `testDeepAstDestructionDoesNotRecurse`
   drops a 100k-node chain.

2. **[P1]** `TypeRef` is a bag of mutually exclusive fields (`name`,
   `alternatives`, `nullable`, `callbackParams`, `callbackReturn`). Model it as
   a variant.

   It is a class now whose payload is one `std::variant<std::monostate,
   std::string, Union, Callback>`: `TypeRef{}` is an absent annotation, a name
   is the `Named` alternative, and a union keeps its primary with its
   alternatives while a callback keeps its parameters with its return. The
   modifiers a *named* type carries stay on the side -- `nullable` (the trailing
   `?`) and `typeArgs` (`Box<int>`) -- and the readers (`name()`,
   `alternatives()`, `callbackParams()`, `callbackReturn()`, `kind()`) answer
   the empty value for a kind that does not hold them, so a caller can no longer
   observe a union's alternatives on a callback or a callback's signature on a
   name. Two invariants moved into the factories instead of every caller:
   `TypeRef::unionOf` folds `nil` into `nullable` and normalises an empty
   alternative list to the plain type (a "union" of one is not a union, which
   `unionOf`/`complementFor` in the compiler used to spell out by hand), and
   `TypeRef::callback` names the type `fn`. The mutable accessors the first
   draft exposed were removed: a non-const `alternatives()` on a named type
   answered a scratch vector, so a caller that pushed into it silently dropped
   the value -- construction goes through a factory, never a mutation.
   `substituteType` and the parser's union and callback building were rewritten
   to build the shape and hand it to the factory. `compiler_test`'s
   `testTypeRefIsAVariant` pins the three spellings, the empty-union
   normalisation and `describeType`'s rendering of each.

3. **[P1]** `MapEntry` has mutually exclusive `literalKey`/`keyExpr` with no
   type-level invariant.

   `MapEntry` is a class whose key is one `std::variant<std::string, ExprPtr>`:
   a scalar key (identifier, string literal, numeric/bool/nil literal) is the
   text the runtime Map indexes by, any other key is an expression evaluated at
   run time and normalized to its canonical `toString()` form, and
   `isComputed()` says which. `MapEntry::literal`/`MapEntry::computed` are the
   factories, so the parser no longer builds a `{"x", nullptr, value}` that a
   later edit could turn into a computed key with a stray literal beside it;
   `literalKey()`/`keyExpr()` answer the empty value for the alternative that is
   not live. The readers were converted: the async and arena analyses
   (`exprContainsAsync`, `exprContainsSuspension`, `arenaExprIsClean`), the
   lowering (`compileMap`), the async frame builder and `oskelint`'s purity and
   walk passes -- a literal key is pure and has no sub-expression, so the walker
   must not visit it. `compiler_test`'s `testMapEntryIsAVariant` pins both
   alternatives, the empty text (still a literal key, not "no key") and the null
   expression.

6. **[P2]** `LambdaExpr::body` is always a `BlockStmt` but the type does not
   guarantee it.

   `LambdaExpr::body` is a `std::shared_ptr<BlockStmt>` now: the parser's
   expression-body desugaring already built a block, so the compiler no longer
   asks `std::get_if<BlockStmt>` and no `compileStmt` fallback exists for a
   shape that could not occur -- `compileFunctionProto` and
   `compileAsyncFunctionValue` take the block and call `compileBlockBody`
   outright. `asBlock(stmt)` is the one conversion (an aliasing `shared_ptr`, so
   the block a `FnDeclStmt` owns is shared with the lambda a `class` desugaring
   builds for the same method, never copied); the iterative teardown moves a
   lambda body's statements out through it, so a deep body still frees without
   recursion, and `blockContainsAsync`/`blockContainsSuspension` answer the two
   analyses that used to go through a `Stmt`. `compiler_test`'s
   `testLambdaBodyIsAlwaysABlock` pins an expression body (one `return`), a
   block body (its statements as written) and a class method's shared block.

### 5. JIT (`src/runtime/jit/jit.cpp`)

8. **[P2]** `emitProto` computes `frameSize = 16 * (numRegs + numLocals +
   1)` and `subRegImm32` takes a signed 32-bit immediate. `analyze` now rejects a
   proto whose frame would not fit, so the interpreter runs it instead of a body
   with a wrapped displacement; `jit_test`'s `testFrameOverflowIsRejected` pins it.

9. **[P2]** `analyze` keeps `numParams <= numRegisters` via
   `numRegs = max(numRegisters, numParams)`; the site now states that invariant
   explicitly instead of leaving it to look accidental.

10. **[P2]** `successors` pushed `in.jump` even when it was negative or past the
    end; the fixpoint filtered it later, but a future caller could index the
    code vector with it. Both `successors` and `instrSuccessors` now push a jump
    target only when it lies in `[0, n]`, and `jit_test`'s
    `testInvalidJumpTargetsAreRejected` pins a negative and a past-the-end
    target.

11. **[P2]** `emitProto` for `LOADK` with `Ty::Top` would fall through to
    `tagOf(Ty::Int)`; the verifier rejects it first, and the LOADK case now
    asserts the invariant.

12. **[P3]** `copySlot` copies only the payload word and the tag byte,
    never a refcount; `copySlotValueAt` now asserts the source kind is scalar so
    a refcounted value cannot silently reach it.

### 6. AOT backend (`src/frontend/native/lower.cpp`, `src/frontend/native/runtime.cpp`)

13. **[P2]** `emitArith`'s float path depends on `emitToDouble` not
    clobbering `Rdi`/`Rdx`. The invariant is stated at the call site, together
    with what the helper may touch (its own tag/payload pair and its xmm
    target), which is what a change to it has to keep. There is nothing to
    assert at run time: the dependency is between emitted instructions, not
    between the emitter's own registers.

14. **[P2]** `emitCompare`'s `orderMixed` used `cg.ucomisd(1, 0)`; it
    now spells `cg.ucomisd(Xmm1, Xmm0)`. The arguments are the same integers, so
    the emitted encoding is unchanged.

15. **[P2]** The measurement was worse than the note: `sizeof(dtoa::Scratch)`
    is 2960 bytes and the caller's text buffer adds 400, so every Float/Double
    interpolation reserved 3360 bytes of stack at its call site -- and `print`
    and the repr builder did the same. The block is now one arena allocation
    (`oskel_dtoa_block`, cached in the hidden global `$dtoaBlock` and created
    the first time a float is formatted), so a conversion costs no stack at
    all; the slot is 16 bytes and a program that never formats a float never
    allocates the block. `tests/native_build_double_format.oskl` formats 500
    values in a loop, and `tests/freestanding_test.cpp` drives the boxed
    printer directly.

16. **[P2]** A range renders as its bounds -- `5..1`, `1..=5` -- in
    interpolation, `str` and `repr`, so a descending range has nothing to
    enumerate and both engines agree on every form.
    `tests/native_build_range_methods.oskl` now pins those three renderings
    ascending, descending, half-open and closed; the descending `toArray`,
    `contains` and `for` cases were already covered there and in
    `tests/05_collections.oskl`.

17. **[P3]** Both slots are documented where they are reserved: the
    `+ 8` alignment word above `frameBytes`, and the `self` slot (plus the mark
    slot) in `emitFunctionPrologue`.

18. **[P3]** Not a divergence. The int path special-cases the value
    because `idiv` faults on it, and it reproduces the hosted engine's answer
    (`a` for `/`, 0 for `%`), which the comment at `intDivCommon` records. A
    float division cannot fault on that operand, so the float path needs no
    guard.

38. **[P1]** AOT runtime errors publish `FILE:LINE:COL:`, the call chain
    (`stack trace:` with `at fn (line:col)` per frame), and the VM's source
    snippet with its caret. The column rides in a second hidden global; the
    chain is a 20-record shadow stack -- ten fixed outer frames plus a ring of
    the innermost ten, so a deep trace elides the middle like the VM -- that
    each lowered function pushes on entry and pops in its epilogue. `pcall`
    rewinds the depth and ring cursor when it catches an error so abandoned
    frames do not leak into a later report. The snippet embeds the source text
    once when positions are enabled, scans it at run time, and counts UTF-8
    code points for the caret; `oskel build` reads the `.oskl` named by an
    `.oskc` image so building from the image still carries the text.
    `tests/aot_runtime_error.cmake` compares the full `LINE:COL`, the whole
    trace and the whole snippet; `tests/native_build_source_snippet.oskl` puts a
    two-byte character before the failing token. The design is in
    `docs/aot-diagnostics.md` §3.2.

39. **[P2]** The WebAssembly backend bound a closure per method call,
    the shape item 35 removed from the native binary: `xs.push(i)` cost ~120 ns
    per call there against ~52 ns through a closure read once into a variable, so
    `benchmarks/arrays.oskl` spent ~30 ms of its 61.8 ms on the binding. The
    method helpers now take the receiver as a parameter instead of reading it out
    of the bound closure's captured cell, so a fused call -- the same
    `fusedMemberCalls` analysis the AOT backend uses, now shared through
    `include/native/lower.h` -- hands the body `(window, argc, recvTag,
    recvPayload)` and allocates nothing; `memberGet` reports through a third
    result whether it already called a method, and a member that is not one
    (`arr.length()`) still takes the ordinary `callValue` path with the same
    error. `methodDispatch` unpacks the cell of a closure for the value path
    (`var f = xs.push`), so a method read as a value still binds one and
    `xs.push == xs.push` stays `false`. Measured on the same host:
    `benchmarks/arrays.oskl` goes from 58.1 ms to 49.1 ms on the module (the
    binary is 12 ms, the VM 115 ms) and a module that uses all four method
    families grows by 309 bytes, because only each branch's tail is duplicated,
    never the name comparisons. `tests/native_build_bound_call.oskl` already
    walked every selector on all three engines; `oskel.build_wasm_bound_call`
    is the module half.

45. **[P3]** A struct in the fixed prefix of a C variadic. The note
    assumed both marshallers would need the eightbyte classification there, and
    that the `sret` shift would have to be folded in before the tail walker
    continues. They did not: `callDynamic` (the VM) and `collectExternThunks`
    (the AOT backend) already place a struct through their ordinary path, one
    `AotThunkParam` per eightbyte -- so the tail's `fixedGpr`/`fixedSse` counts
    were already counting eightbytes -- with a class-MEMORY one in `stackArgs`,
    and a variadic return is a scalar, so there is no `sret`. Lifting the rule in
    `validateSignature` was the whole fix. The real limit is different and older:
    the fixed prefix must stay in the registers, because the tail's outgoing area
    is reserved below the fixed frame, so a prefix that spills is refused. That
    applies to scalars too and now names the rule instead of the generic "cannot
    be resolved by the AOT backend".
    `tests/native_build_variadic_prefix.oskl` covers a one-eightbyte struct, a
    class-MEMORY struct and a scalar-then-struct prefix with an int/double tail,
    all compared with the VM through the preloaded helper
    (`oskel.build_hosted_variadic_struct_prefix`);
    `tests/errors/variadic_prefix_spill.oskl` pins the spill message as a
    build-only test, and `tests/errors/variadic_struct_prefix.oskl` is gone
    because the shape it refused now compiles. A callback in the prefix stays
    refused.

46. **[P1]** The dynamic-FFI builtins are no longer VM-only.
    `dlopen`/`dlsym` are AOT builtins in the **hosted** mode on Linux, macOS
    x86-64 and Windows (`emitDlopenBuiltin`/`emitDlsymBuiltin`, seeded by
    `lower.cpp` under `extras.dynamicLoader`), and `cfn` binds an address to a
    **literal** prototype there: the lowering collects every string constant
    that parses as a signature, builds the same marshalling thunk `extern "C"`
    uses with `AotExternThunk::indirect` set, and the builtin matches the text
    at run time and hands the address to the closure's first upvalue cell, which
    the thunk reads back into `r11` and calls. `r11`, never `rax`: a variadic
    call keeps its vector count in `al`. A prototype computed at run time has no
    thunk and keeps a dedicated message pointing at `extern "C"`; the null
    address keeps the engine's `cannot bind` error. Freestanding (Linux,
    Windows, bare metal) and WebAssembly keep the `dynamicFfiRefusal` message,
    because neither has a loader. Fixtures: `tests/native_build_dyn_ffi_loader.oskl`
    and `tests/native_build_cfn.oskl` (VM/AOT parity; two prototypes, a reuse of
    one, a callable stored in an array and a C variadic),
    `oskel.build_dyn_ffi_cfn_error` (the freestanding refusal). `std.ffi`
    inherits the limit by construction, because it captures the three names when
    it loads (`tests/native_build_std_ffi.oskl`). The original reasoning follows.

    **The dynamic-FFI builtins were VM-only, and
    that is no longer the destination.** `dlopen`, `dlsym` and `cfn` (BACKLOG
    §20 item 10) ask the host for a loader at run time, and a freestanding image
    has none — its C symbols are link-time relocations, which is what an
    `extern "C"` declaration produces. Today the AOT and WebAssembly lowerers
    reject the three names with a dedicated message (`dynamicFfiRefusal` in
    `include/native/lower.h`) instead of the generic "global 'X' is read but
    never assigned" a typo produces, and `tests/check_builtin_parity.cmake`
    lists them in `vm_only`. `std.ffi` is the named layer over the three and
    inherits the limit by construction, because it captures them when it loads
    (`tests/native_build_std_ffi.oskl`).

    A **hosted** image does have a loader, so the limit shrinks in two
    increments. Freestanding (Linux, Windows, bare metal) and WebAssembly keep
    the refusal: neither has a loader to ask.

    Both halves were the AOT backend's work alone: the bytecode, the VM and
    `std.ffi`'s source did not change.

62. **[P2]** `str(array)` was quadratic in the WebAssembly module, in
    time *and* in memory: 211 ms at n = 5 000, 927 ms at 10 000, 7.7 s at
    20 000 and out of memory at 40 000, while the VM and the AOT binary render
    60 000 elements in milliseconds. The `str`/`repr` of an array or a map
    concatenated per element, so every partial string was copied again and the
    arena kept each one.

    Both branches -- and `join`, which had its own copy of the same loop -- now
    go through one emitter, `Runtime::emitAssembleParts`: the caller renders
    each part once into a table and the assembler totals the bytes, allocates
    the result exactly once and copies. 40 000 integers render in 2 ms and the
    module no longer runs out of memory; `oskel.build_wasm_str_repr_large`
    pins a large array, a 2 000-field map, the nested shapes, the empty ones
    and a class instance against the VM.

63. **[P2] A PostgreSQL driver for `std.database`.** The driver landed as
    `std/database/postgres.oskl`, a new module over libpq rather than a change
    to the core: `bindings/postgres/libpq_subset.h` is generated by `bindgen`
    into `std/internal/postgres_bindings.oskl`, `CMakeLists.txt` finds libpq
    and links it into the development engine (`OSKEL_POSTGRES_FOUND`), and the
    driver registers the `postgres`/`postgresql` schemes on import. It maps the
    URL onto a libpq conninfo string, passes parameters as unknown types,
    rewrites `?`/`?n` to `$n` only when the statement has no `$n`, maps
    `bytea` to an array of bytes and `numeric`/date/UUID/JSON to text, and
    reports the server's SQLSTATE on `DbError`. `tests/108_std_postgres.oskl`
    is the VM fixture, `oskel.build_hosted_postgres` the VM/AOT parity run,
    and `oskel.build_postgres_{freestanding,rejects_wasm}` the exit-65
    refusals. CI installs PostgreSQL on every matrix runner and sets
    `OSKEL_TEST_POSTGRES_URL`. The WASM backend gained the AOT read-count check
    for a used `extern "C"` symbol, because an unqualified call through a `.*`
    import left no `nativeUses` entry and bound `nil`. Filed as 50, which
    collided with the closed `str(array)` item; the §20 numbering sweep records
    the two under the free numbers 62 (`str(array)`) and 63 (this item), so
    neither reuses a number the active list still answers.

61. **[P2]** `std.zstd` decoded the frame layer only: a compressed block
   (type 2) was refused with `std.zstd.decode: compressed blocks are not
   supported yet`. The block now decodes: the literals section (the Huffman
   tree description, direct or FSE-compressed weights, and the 1- or 4-stream
   backward bitstreams) and the sequences section (the three FSE distribution
   tables in predefined, RLE, compressed or repeat mode, the initial states,
   the interleaved extra bits, the repeat offsets and the sequence execution).
   The FSE and Huffman bitstreams are read backward from the last byte, and
   the sequence values are assembled most-significant-bit first (the
   `BIT_readBits` order) while the Huffman codes use the reversed-code table
   with a least-significant-bit peek; getting those two orders the wrong way
   round decodes the first sequence of every block as a huge literal length.
   A corrupt table, a corrupt stream, an out-of-range offset or a decoded size
   past 100 MB is a dedicated `std.zstd.decode` message, never a guess.
   `tests/100_std_zstd.oskl`, `tests/native_build_zstd.oskl` and
   `oskel.zstd_interop_python` cover it: the fixtures embed a 68-byte frame
   that decodes to the 2 700-byte text, and the interop test decodes Python's
   compressed frames (levels 1..19, 0..100 000 bytes, checksum and content
   size on and off) and re-encodes ours for it to read.

26. **[P1]** WebAssembly backend gaps (PHASE 9). Closed 2026-12-15: the
    module covers the whole language and the portable standard library. The
    last language-level gap was the file family (the 16
    `readFile`/`writeFile`/`fileExists`/`fs*` names), which the host backs
    through the `oskel.fs*` imports: `createNodeFs()`
    (`hosts/wasm/node_fs.mjs`) on the Node runner and `createWasiFs`
    (`hosts/wasm/wasi.mjs`) over a WASI preopen. The module owns the argument
    checks, the string boxing and the error wording, so
    `tests/native_build_wasm_fs.oskl` produces the VM's output byte for byte
    under both hosts (`oskel.build_wasm_fs` and `oskel.build_wasm_fs_wasi`).
    The catalogue records the family as `Files`, `isCore` includes it, and
    `builtin_catalogue` requires the module to implement those names too. What
    stays out is what a WebAssembly module cannot host, each with its own
    refusal: a native UI window (`std.ui.window`), OS threads (`std.thread`),
    a raw FFI/loader (`extern "C"`, `dlopen`, `cfn`), C `errno` and sockets
    (`std.internal.net`). `memSize` remains a host import (Node reports the
    machine's total, WASI and the browser report 0). The arm64 backend is a
    separate item (§6 item 28).

55. **[P2] An instance with no fields printed a different brace pair on every
    engine.** The VM answered `Empty {}}` (a doubled closing brace) and the
    x86-64 and WebAssembly printers answered `Empty {  }` (the empty-map
    padding) for the same class, while a plain `{}` was correct everywhere. All
    three now print `Empty {}`: the VM only appends its closing brace for a
    plain map or a non-empty instance, the x86-64 repr has a dedicated empty
    branch with its own ` {}` blob, and the WebAssembly repr selects the brace
    pair from the entry count before `emitAssembleParts`. `tests/native_build_ctor.oskl`
    (VM and AOT) and `tests/native_build_wasm_classes.oskl` (VM and WASM) print
    the empty instance, so the three engines cannot drift again.

66. **[P1]** An arm64 image that read `pcall` faulted at the end of the
    program: it printed its result and then died with SIGSEGV inside libc's
    cleanup, so `oskel.build_arm64_linux` failed on the `pcall` block
    `tests/native_build_arm64.oskl` ends with. The handler record lived in
    `x23` across `oskel_call`, which preserves only `x29`/`x30`, so the reload
    after the call read a stale pointer: the handler slot was restored from it
    and `free` released it. The record now comes back from the frame slot the
    prologue parks it in, on both paths, and the sink no longer moves it into
    `x22` -- the globals base the abandoned frame hands the resume. (closed).

50. **[P2] Non-string map *method* keys are not lowered by the arm64 backend.**
    The literal/index half has landed: `INDEX`/`SETTABLE` on a map call the
    arm64 `oskel_map_key` helper, which renders a non-string key through `str`
    (so `{1: ...}` and `{"1": ...}` name one entry) and escapes a string that
    begins with the tag byte as `\x01s`, exactly as the x86-64
    `oskel_map_key_literal` does. What is left is the method form: `has`,
    `get`, `set` and `delete` take a **type-tagged** key on x86-64 and
    WebAssembly and compare the value in the VM (`hasTyped`), so `m.has(1)` is
    false for a map whose key is the string `"1"` on every engine. The arm64
    backend binds no map method at all today, which is item 56's gap: a map
    method is only reachable once `member_get`/`bound_call` exist, and the
    tagged key is one of the bodies those helpers dispatch to. Closed when the
    method half runs on `arm64-macos-aapcs64` with the VM's answers.
    (closed). The `member_get`/`bound_call` pair item 56 asked for landed and
    the type-tagged key is one of the bodies it dispatches to: a map method now
    takes the tagged key while `m[1]` still canonicalises, on every engine.
    `tests/native_build_arm64.oskl` covers `has(1)`/`has("1")`, `get` after a
    `set` and a `set` on an empty map, so the VM, the x86-64 image and an arm64
    image are compared on the shape.

56. **[P2] The arm64 backend has no bound-method surface beyond the inlined
    string fast path.**
    `GETTABLE` in `arm64_lower.cpp` answers `length`, `byteLength`, the index
    forms and (for a map) `clone`; every other member name reaches the VM's
    `type 'array' has no member 'push'`, so `let f = xs.push` fails on
    `arm64-macos-aapcs64`. A fused `xs.push(1)` is worse: `fusedMemberCalls`
    elides the pair's `GETTABLE` and the inlined `CALL` dispatches only a
    string receiver (the nineteen string methods), a class instance (its field
    and method tables) and a plain map's own entry, so an array method -- and
    the five string names the fast path does not inline
    (`byteAt`, `byteIndexOf`, `byteSlice`, `parseIntAt`, `parseDoubleAt`) --
    reaches the same refusal. Both fail cleanly with the VM's sentence and
    exit 70, never a mis-compiled image. The target is on
    the CLI (`--target macos-arm64`), so this is a shape a user can hit today.
    Unblocked by an arm64 `member_get`/`bound_call` pair over
    `native/methods.h` -- the two runtime helpers the x86-64 backend already
    emits -- so the fast path stays a fast path and every other name falls back
    to the generic call instead of failing. Item 50's remaining half (the
    type-tagged map method keys) is one of the bodies those helpers dispatch
    to, so it closes with this item. The HTTPS fixture is therefore registered
    only on x86-64: `std.http.client` also needs `args()` and the pointer and
    socket builtins, which is the same arm64 surface gap.
    (closed). The arm64 backend emits `member_get`/`bound_call` over
    `include/native/methods.h`, so every array, map, string and range method
    binds -- as a value (`let f = xs.push`) and through the fused call -- and
    the fast paths stay fast. `tests/native_build_arm64.oskl` covers
    `sort(less)`, `sorted`, `sum`, a method read as a value, `map` with a named
    callback, the five string accessors the fast path does not inline and the
    type-tagged map methods, on the VM, the x86-64 image and an arm64 one. The
    remaining arm64 gap is the struct/callback/C-variadic extern thunk.

27. **[P2]** A `cstring` returned by `extern "C"` is copied into an owned
    handle, and the original pointer is lost. There is no way to release an
    allocation the callee made, so `std.internal.sdl.clipboardText` cannot call
    `SDL_free` on what `SDL_GetClipboardText` returns (it would free the owned
    copy instead). The clipboard allocation is therefore released with the
    process. Closing this needs an ownership distinction on the handle
    (borrowed vs owned) or a `cstrFree` that carries the source address, in the
    VM, the AOT backends and WebAssembly.
    (closed). The handle now records the source address and `cstrSource`
    returns it as an opaque `ptr`; a `cstring` built from Oskel text answers
    nil. `std.ffi.source` wraps it, `std.internal.sdl.clipboardText` releases
    SDL's allocation with `SDL_free` while the handle keeps its copy, and
    `oskel.build_hosted_cstring_source{,_windows,_macos}` compare the VM with
    the hosted image through a C helper. The VM, x86-64, arm64 and WebAssembly
    all implement it.

73. **[P1] A hosted image of `tests/170_std_http_server.oskl` corrupts memory
    on a loaded host, while the VM runs the same file clean.** `oskel build
    tests/170_std_http_server.oskl --mode hosted`, then twenty-one runs of the
    image in this 4-core sandbox: five printed `http server ok`, sixteen failed
    -- twelve `SIGSEGV` (`139`), one runtime error (`70`), and three that
    printed a runtime error and *then* faulted. The error is different each
    time: `170_std_http_server.oskl:165:18: cannot cast 'h' to 'int'`,
    `257:28: cannot cast '.' to 'array'`, `571:30: type 'bool' has no member
    'limit'`. The type names are single characters, so `type()` is reading a
    scribbled `className` or tag, not a value of the wrong type: this is
    corruption, not a bad argument. The VM is green (3/3) and the two obvious
    suspects each fail to reproduce alone -- a threads-only image
    (`tests/native_build_thread.oskl`, hosted) is stable 12/12, and `setarch -R`
    (ASLR off) changes nothing. The value read is **never-written memory**, not
    a write that lands in the wrong object: `MALLOC_PERTURB_` moves the outcome
    (`=0` 0/4 green, `=42` 0/4, `=255` 3/4, each failing at a different line),
    so it is whatever libc left in the heap. `buffer(n)` is not that memory --
    `emitPtrNew` zeroes the payload with an explicit loop, in both emitters --
    so what remains is a frame or arena slot a path reads before it stores.
    That leaves the fixture's mix of sockets, `SO_RCVTIMEO` waits and worker
    threads: a path reached only when the host is slow enough for a timeout to
    fire, which is why the CI runners (faster, different glibc) report
    `oskel.build_hosted_http_server` green. It is not a regression from the
    image verifier either: the same runs fail with that work stashed and
    `oskelc`/`oskel` rebuilt from `main`. Unblocks with a Debug build of the
    image under `gdb` (a watchpoint on the arena cursor `r13`, or
    `valgrind --track-origins` on the fixture) to catch the first corrupting
    write; neither tool exists in this environment, which is where the
    isolation above stopped. Do not make the fixture skip its timeout cases in
    the meantime -- they are the only coverage of the 408 and idle-close paths.

    (closed). `b1f5847` (PR #1515) found it, and the title of this item was
    half wrong: the value was never written, but not because a shared layer
    lost it -- a `Mutex`/`Channel` keeps a fixed 64-slot table of record
    pointers in a hidden global, the table comes from `oskel_alloc` (which does
    not zero), and the free-slot scan reads a zero entry as free. The scan
    therefore read never-written memory, so every slot looked used or pointed
    at a plausible record, which is exactly the value of the wrong type with a
    scribbled `className`. Both tables are now zeroed before they are
    published. The mechanism is reproducible on demand: the commit before the
    fix, rebuilt in a worktree, fails **40 of 40** runs at
    `MALLOC_PERTURB_=42` (`0xAA` fills the un-zeroed table, so every slot reads
    as used and the fixture stops with `too many mutexes: the image holds 64`)
    and is **40 of 40 clean** at `=255` (`0x00` is the value the scan reads as
    free, which is why the knob that was supposed to tighten the reproducer
    hid it), while the same binary is 10 of 10 clean unperturbed -- the "fails
    between runs" shape this item opened with. On the current `main` the same
    fixture is 40 of 40 clean at `=42`, 15/15 plain, 3/3 through CTest, and the
    three images 12/12 each -- IR with source positions (was 2/12), IR without
    them, and `$OSKEL_BYTECODE_EMIT=1`. The address-shift table above was
    never evidence about the collector: moving the globals table moved which
    recycled bytes the un-zeroed scan read. `valgrind` separates the two things
    cleanly: the old build has a record whose origin is `created by a heap
    allocation` at `malloc` inside the image, the current one has none, and
    what both still have is the conservative stack scan -- a twelve-line
    program whose loop only allocates reproduces those, so they are expected of
    a conservative scan and documented in `docs/phase14-arena-design.md`
    instead of being tracked here. Two defects of the same family landed beside
    the fix --
    `0534191` (three races in the AOT thread handshake, each able to free a
    live block) and `3ec143c` (`definite::check` plus the async splitter
    spilling a register no path had written) -- and `std_docs` is green 3/3
    here, including the `oskeldoc` load path `b1f5847` names on macOS.
    This item was filed under §20 by mistake; it belongs to §6, which is where
    it now lives.

64. **[P2]** A range whose last value is the end of the `int` range never
    terminated.
    `for i in 9223372036854775807..=9223372036854775807` and a descending range
    that ends at `-9223372036854775808` looped forever, in the VM and in an AOT
    image alike. The cursor held the current value and stepped by ±1, so the
    turn after the last value computed `INT64_MAX + 1`, which wraps to
    `INT64_MIN` and is back inside the range.
    (closed). The cursor's slot carries the state: the turn that visits the last
    value the loop sees -- the bound itself for an inclusive range, `end - step`
    for an exclusive one -- still yields its item and leaves the cursor `Bool`,
    and every reader turns that into "done" instead of stepping. The rule is one
    place per engine (`VM::run`'s `ITER`, `emitIterNext` plus the 14.19 and
    14.20 inline steps in `lower.cpp`, `Runtime::emitIterStep` and
    `arm64::lowerArm64Chunk`), the flag still reaches the slot the same way, and a
    `for-in` over any other iterable is untouched because only a range writes
    the marker. The full range (`INT64_MIN..=INT64_MAX`) needs no special answer
    any more: it runs its 2^64 turns and then ends, because the cursor is still
    the value. `tests/native_build_range_iter.oskl` counts the turns of both
    inclusive boundaries through the normalized step and through a site whose
    iterable is `any`, `tests/native_build_wasm_range_iter.oskl` does the same on
    the module, and both AOT runs carry `TIMEOUT 300` so a regression costs a
    timeout instead of a hung runner.

75. **[P2] The arm64 backend did not bind `random`/`seed`.** The port landed. The
    generator is `mt19937_64` emitted as four arm64 helpers
    (`oskel_random_seed`, `oskel_random_twist`, `oskel_random_next` and the state
    getter) plus the two builtin bodies, and it answers the VM's stream draw for
    draw: `mul` gives the low 64 bits the seeding loop and the tempering need,
    `udiv`/`msub` give `next() % span`, and the 0-argument form is
    `(next() >> 11)` over 2^53 through `scvtf`/`fdiv`. The state is 2504 bytes in
    a C-heap block whose pointer is cached in the hidden `$randomState` global --
    the slot is reserved only when the chunk reads one of the two names, and the
    allocator import is pushed only then, so every other image keeps its table,
    its imports and its bytes. `oskel.build_arm64_linux_random` runs
    `tests/native_build_random.oskl` for `aarch64-linux-aapcs64` under
    `qemu-aarch64` and compares it with the VM, error paths included, and
    `tests/check_builtin_catalogue.cmake` no longer accepts an exception for the
    pair: its `arm64_pending` list is empty, so a `Core` builtin the destination
    stops answering fails there by name. Two comments survived the port as rules
    rather than as notes: `x22` is the globals base and is never scratch (using
    it for the two-argument form faulted before it printed), and the state getter
    answers the *pointer* -- a draw is the getter followed by `random_next`, and
    folding the two made every draw read the same block (the values repeated and
    the seed had no effect).

76. **[P3] A `pcall`-caught arity failure lost the argument count on arm64.** The
    uncaught path was right (`clock() expects 0 arguments, got 1`, the VM's
    sentence with the VM's position prefix) and the caught one was the prefix
    alone, because `emitArityFail` handed the handler record `msg`/`len` and wrote
    `, got N` only on the path that never returns. The catch path now assembles the
    whole sentence -- `strFromBuf(msg, len)`, then `concat` with the `, got `
    fragment and the decimal from `intStr` -- and leaves the record with its bytes,
    while the uncaught path keeps `x19`/`x20` (prefix and length) untouched and
    writes the tail itself. The fragment is interned as an `AotString` only for a
    program that can catch, so an image without `pcall` keeps its bytes, and the
    fix is in the one shared body, which is why a builtin's guard, a method's and a
    user function's prologue all report the count. `tests/native_build_arm64.oskl`
    drives five of them through `pcall` and compares the text with the VM's.

70. **[P2] An arm64 image rendered a large join, `str` or `repr` quadratically.**
    The x86-64 backend appends every part to an `AotStringBuilder` whose block
    doubles on growth, and the WebAssembly backend totals the parts once and
    copies into one string, but `arm64_lower.cpp` joined the pieces with
    `oskel_concat`: `xs.join(sep)` concatenated each item onto the accumulator
    and the container renderer did the same for the parts of an array or a map,
    so both reallocated and copied the whole accumulator per part. The arm64
    lowering now carries the same builder as x86-64 -- `oskel_sb_new`,
    `oskel_sb_append` (doubling block, the old one freed) and `oskel_sb_finish`
    (one exact-size `AotString`, the block and the builder freed) -- and
    `emitArrayJoin` and the array/map branches of `emitRepr` append into it
    instead of concatenating. A 20 000 -> 40 000 part join on the image is 22 ->
    37 ms under `qemu-aarch64`, linear, where the concat shape was quadratic.
    Two rules the port had to get right: the item is still rendered through
    `str()` with the one-element argument window the old join used (a builtin
    body clobbers the scratch registers), and an array method answers its
    payload in **x0**, not x1 -- the `join` dispatch sets the tag itself and
    `emitStore` reads the payload from x0, so a helper that returned the string
    in x1 shipped the tag constant as the string pointer. The map branch
    recomputes the entry from the index after each recursive `repr` rather than
    keeping it in a scratch register, because the recursion may itself be a map
    and clobber it. `tests/native_build_arm64.oskl` now covers a 5 000-part join
    (with and without a separator), a 5 000-element `str`, and a map nested in a
    map, and `oskel.build_arm64_linux` runs it under `qemu-aarch64` against the
    VM's output.

### 8. GC (`src/core/gc.cpp`)

5. **[P2]** `gcCollectIfNeeded` under `OSKEL_GC_STRESS` collected at
   every safe point but no test asserted it. `tests/gc_test.cpp` now has
   `testStressModeCollectsAtEverySafePoint` (compiled only with the option on):
   one call must reclaim a dropped cycle, which is exactly the difference
   between the stress build and the thresholded one.

6. **[P2]** `threshold` grew with `trackedCount` without bound, so a
   program that held N live objects let N garbage ones pile up before the next
   pass and the peak grew with them. The policy is now
   `gcThresholdFor(live) = clamp(live, kGcMinThreshold, kGcMaxThreshold)`
   (10 000 .. 1 048 576): below the cap the cost per allocation stays constant,
   above it a collection costs up to `live / kGcMaxThreshold` per allocation in
   exchange for a bounded peak. The policy is a pure function in `gc.h` so
   `testThresholdPolicyIsCapped` pins it without allocating a million objects.

7. **[P2]** No test drove allocation and release from several workers at
   once, so the atomic reference count and the thread-local deferred-destruction
   list were only exercised serially. `tests/89_std_thread_gc.oskl` runs four
   workers that build and drop a self-referencing array plus a closure over a
   map 200 times each, publish a map per iteration through a `Channel`, and the
   main thread keeps every message past the joins: the totals are exact
   (checksum, count, received) and the file also passes under
   `-DOSKEL_GC_STRESS=ON`, where a wrong quiescence check would collect while a
   worker runs. `oskel.build_hosted_thread_gc` runs it as a hosted image, whose
   arena has no collector, so the totals are the contract both engines share.

81. **[P2]** A map literal cost one `map.set` call per entry. `{a: 1, b: 2}`
    emitted a `NEWTABLE` and one `SETTABLE` each, and every store is
    `oskel_member_set`: a call, a key canonicalisation, a name scan and a growth
    check, 19 ns per entry against the 3 a store costs. The literal is the same
    *shape* a `$class$fields$Name` builder has -- a fresh map, then one
    `LOADK` + `SETTABLE` pair per entry with constant values -- so
    `analyzeMapLiteral` (beside `analyzeFieldBuilder`, whose `FieldBuilderShape`
    it reuses) matches it and both emitters run the one
    `emitFieldBuilderBody`: one allocation, then the entries in declaration
    order, which is exactly what the helper would insert.

    The refusals are the contract. A value that is not a constant (a variable, a
    container, an expression), a computed key, an entry count that disagrees
    with the pairs, a duplicated key -- the helper keeps the last value and the
    fill would write both entries -- and any `$class$fields$` proto (the class
    path owns those, and its counters keep their meaning) all keep their calls.
    The instruction loop records the pair indices it consumed in the set the
    concat chain already uses, and the IR skips the `MemberSet` rows by their
    bytecode position, the same set the class fill consults.
    `LoweredChunk::mapLiteralsFilled` is what `lower_test` asserts, in both
    emitters, and `tests/native_build_map_literal.oskl` pins the values, the
    entry order, the duplicate rule and every refused shape against the VM
    (PHASE 14.26).

    Measured on a 200 000-iteration loop building `{x: 1, y: 2}` and reading one
    field: 13 -> 7 ms, the IR and the bytecode emitter equal to the millisecond.

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

12. **[P2]** An abandoned chunk is never unmapped, and it is what a growing
    container's peak is made of. `oskel_arena_grow` leaves the previous chunk
    behind (`mmap` a fresh one) and the sweep can only hand its blocks back
    through the free lists, so a program whose peak comes from a few large
    blocks pays for every chunk it ever grew: the `arrays` row (200 000 `push`
    of an `int`) peaked at 7.8 MiB against 4.2 MiB of live slots, and 14.6
    against 8.4 at 400 000, because the chunk each doubling left behind stayed
    mapped.

    The sweep now counts the live blocks of each chunk first and, when a chunk
    that is not the one the allocator is filling has none, hands it back whole
    through a new `oskel_arena_free` runtime handle (`munmap` freestanding
    Linux, `free` on the hosted libc block -- never `munmap` there, the block
    belongs to malloc --, and a stub that answers 0 on both Windows preludes
    (the own PE linker does not import `VirtualFree` yet, `docs/BACKLOG.md` §9
    item 13) and on bare metal, where the arena is the `.bss` segment). Only a
    chunk whose pages are really gone is unlinked, so a target without the
    handle keeps it and sweeps it as before; and its blocks are never enqueued
    into a free list, which is what keeps a list from pointing into unmapped
    pages. `tests/native_build_arena_chunk_unmap.oskl` is the fixture at 200 000
    elements: 19 % less peak RSS on the `arrays` row (7.8 -> 6.3 MiB), 24 % at
    400 000 (14.6 -> 11.5), and `oskel.build_binary_arena_chunk_unmap_limit`
    pins the address space at 15 MiB, which the previous behaviour missed with
    "out of memory".

    Two traps, each a crash first. The sweep cannot read the chunk the
    allocator is filling out of `r14`: every register is a root, and `scan_block`
    reuses `r14` as its scan bound, so the comparison matched garbage and the
    current chunk was unmapped under the running program -- it is recorded in
    the state block at the collector's entry now (`kGcCurrentChunk`). And the
    unlink happens *after* the free answers 1: unlinking first lost the chunk
    from the collector's list when the free was refused, which leaked its
    blocks as well as its pages.

    The virtual headroom the analysis asked for as the second half was measured
    again on top of this (chunks of `2 * length` instead of the request): 400 000
    elements dropped to 9.5 MiB, but `oskel.build_binary_arena_release_limit`
    failed again -- a loop that keeps its last value grows chunks it never
    abandons, and the reservation is counted against the ceiling. It stays
    rejected; what closes the rest of the gap is the specialized `int` array
    (`docs/BACKLOG.md` §9 item 11).

### 6. AOT backend (`src/frontend/native/lower.cpp`, `src/frontend/native/runtime.cpp`)

80. **[P2]** The IR emitter did not write `push` inline. `xs.push(v)` into spare
    capacity is the store `xs[len] = v` already is, and the bytecode emitter has
    written it inline since PHASE 14.8 -- but the IR's `Call` row sent every
    fused member call to `oskel_bound_call`, the name dispatch over the
    receiver's 25 selectors. The IR is the default emitter, so the fast path was
    paid for and never used: `arrays` cost 8.00 ms under the IR against 6.33
    under the bytecode emitter on the same source.

    The store is now one free function, `emitInlinePush`, called by both rows.
    That is also what the int32 refinement needed: the old bytecode copy wrote a
    16-byte `AotValue` unconditionally and only escaped corrupting a specialized
    block because the kind bits make the capacity word negative, so the signed
    room test sent every `int` array to the helper. It tests the kind now and
    writes 4, 8 or 16 bytes, with the fit test the helper uses for `int32`;
    anything else takes the helper, which widens or converts and keeps the
    method's return value and errors (PHASE 14.25).

    Measured on `arrays` (Release, best of nine, whole process): the IR 8.00 ->
    5.39 ms, the bytecode emitter 6.33 -> 4.12, checksum unchanged.
    `LoweredChunk::inlinePushes` is what `lower_test` asserts, in both emitters.

83. **[P2] An image carried every proto the compiler produced, every module it
    imported and every builtin the standard library declares.** `print("Hola
    Mundo")` was 177 KB; the same line after `import std.math.*;` was 236 KB, and
    a file beside the entry point that nothing imported was in the image too.
    Two things were wrong, and neither was the reachability of the *program*:
    `collectProtos` gathers every proto the front end emitted, so a module body
    and its twenty functions were emitted whether or not an importer read one,
    and `collectGlobals` seeded a slot for every name in `nativeFns` -- so
    `std.math`'s ten `native fn` declarations carried the freestanding libm
    (37 KB) into an image that only called `abs`.

    Three rules now decide what is emitted, all computed in `reachableProtos`:

    - **A module body is a root only when something reads one of its exports.**
      A reachable proto reads a member through `GETTABLE` on a namespace table
      (`std.math.sqrt` is two reads, `std` then `std.math`) or through the
      hidden alias an import bound (`import std.math.*` compiles the binding to
      `GETGLOBAL $module$std.math; GETTABLE v, t, "sin"; SETGLOBAL v, "sin"`).
      The alias is a read of the *name*, so a binding nobody reads is not a use
      of the member it binds; a read of the alias is, and records the
      `(module, member)` pair the body's export table answers. A body whose code
      can reach the host (`print`, a file builtin, `extern "C"`, `native fn`, a
      thread, `input`) is a root unconditionally -- the freestanding prelude has
      no I/O, so those calls refuse the build by name -- which is what keeps
      `import std.database.sqlite;` registering its driver.
    - **An unreachable proto is a two-instruction stub** (nil in `rax`, `ret`)
      instead of its body, because `CLOSURE` still names it and the display and
      trace tables are indexed by it. The stub is what keeps those tables valid
      without a second numbering.
    - **A builtin's slot is seeded only for a name a reachable proto reads**,
      and the declaration that binds a `native fn` is not a read: `native fn
      sin` compiles to `GETGLOBAL sin; SETLOCAL slot`, and the slot is what the
      export table carries. A declaration nothing resolves is filled with `nil`
      at entry (`GlobalSlots::nilSeeded`), so a module whose body still runs
      because something reads another export does not fail at load on a binding
      it never uses. A binding the program *does* use never reaches that path:
      `collectGlobals` refuses it by name.

    A builtin body is emitted from the same set, so `sin`'s body and the libm it
    shares stay out of an image that does not read the name.

    Measured on `print("Hola Mundo")` (freestanding x86-64, this tree):
    179 570 bytes plain; +1 406 with `import std.math;`; +8 054 with
    `import std.math.*;` (the 48 bindings, which are instructions the compiler
    put in the chunk); +14 974 calling `abs` through the wildcard; +43 582
    calling `sin`, which is the libm the program now really uses. The unused
    import cost 43 KB before, and a file beside the entry point that nothing
    imports is byte-for-byte invisible: the image of the same entry point is
    identical with the file present and removed.
    `tests/aot_import_size.cmake` (`oskel.build_import_size`) pins the four
    budgets and compares every case with the VM.

    What is left is the binding a wildcard import emits, ~170 bytes per exported
    name, in the root chunk the compiler produced: removing it means the
    compiler binding only the names the file references (a full AST walk) or the
    lowering pruning a straight-line prefix and remapping the jump targets after
    it. Neither is worth the risk for 8 KB on a shape nothing uses.

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

14. **[P3]** A narrow `int` array: the 8-byte slots of item 11 were still twice
    what the values need. `benchmarks/arrays.oskl` pushes `int`s below 200 000,
    so every one of them fits an `int32`, and the block was `capacity * 8` for
    values that need 4 bytes. The header's `capacity` gained a second kind bit
    (bit 62, `kAotArrayInt32Flag`, only meaningful under the int bit) and the
    slot is now 4, 8 or 16 bytes by kind (`aotArrayItemSizeOf`, PHASE 14.24).

    The ladder is monotone and never narrows: a generic array becomes `int32`
    when its first value fits and `int64` when it does not, an `int32` array
    becomes `int64` when a later value does not fit, and either becomes generic
    when a non-`int` arrives or when an `int32` array takes a wide value.
    Widening `int32` to `int64` would need a bigger block for the same slot
    count, and converting to the generic slots is the path that already existed
    -- so the 4-byte kind adds no allocator case. Promoting an array that is
    empty but has a block scales the capacity by 4 (2 for `int64`): the same
    bytes hold four times the slots and the block never moves.
    `oskel_block_ensure` keeps *both* kind bits through every count it compares
    or sizes, and `oskel_array_degeneralize` widens with a second loop that
    reads 4 bytes at a time.

    Sign extension is what the kind needs everywhere: `oskel_table_get`, `pop`
    and the `for-in` step (the helper *and* the bytecode emitter's inline walk)
    read a slot with `movsxd`, which is why `CodeGen` gained
    `movsxFromMem32`/`movsxReg32`. The same instruction tests "does this value
    fit": sign-extend the payload and compare it with itself, in `push` and in
    both `table_set` store paths. The collector needed no change: `scan_block`
    walks whole 8-byte words inside the block, so a 4-byte block is read as
    pairs of items -- integers, never pointers -- and the worst a crafted pair
    can do is conservatively keep a block alive, as an `int64` array's own
    payloads already can.

    Measured on the `arrays` row (`python3 benchmarks/run.py --only arrays`,
    Release, whole process): peak RSS 3.6 -> 1.9 MiB, against C's 3.0-3.2 on the
    same row, with the checksum and the printed trace unchanged.
    `tests/native_build_int_array.oskl` covers both range ends, sign extension
    through every reader, a value one past each end widening the block, a wide
    first value starting at 8 bytes, an in-range store widening, and `clear()`
    then reuse in both kinds.

11. **[P2]** A specialized `int` array: a block of 8-byte elements plus a kind
    word in the header, instead of 16-byte `AotValue` slots. It was the one
    memory item the 16-byte value model left on the table, and the numbers said
    where: after PHASE 14.19 and item 12 the `arrays` row peaked at 6.2 MiB
    against C's 3.0, and 4.19 MiB of that was the 262 144-slot block
    (capacity x 16). 8-bit elements were rejected because promotion has to be
    monotone, so an array that ever held a large value would stay generic and
    pay the branch for nothing.

    The kind bit is the top bit of the array header's `capacity` (PHASE 14.20):
    a capacity is a positive count and its top bit is free, so the three-word
    header, the literal layout and `.oskc`'s view of it are untouched, and the
    slot is `kAotArrayIntItemSize` (8) instead of `kAotValueSize` (16).
    Promotion is monotone and needs no scan: a store of an `int` into an array
    that is empty or already `int` makes it (or keeps it) `int`, and a store of
    anything else into an `int` array converts the block back to 16-byte slots
    (`oskel_array_degeneralize`) and leaves it generic for good. Promoting an
    array that is already empty but has a block doubles its capacity, because
    the same bytes hold twice the 8-byte slots -- the block never moves and the
    array keeps its room. `oskel_block_ensure` masks the bit out of every count
    it compares or sizes and puts it back on whatever capacity it stores.

    `oskel_table_get`, `oskel_table_set`, `push`, `pop` and the `for-in` step
    are the only paths that read a bare payload; every other helper calls the
    converter first, which is what keeps the two representations from meeting.
    That is sixteen bound methods (`shift`, `unshift`, `insert`, `removeAt`,
    `contains`, `indexOf`, `clone`, `reversed`, `reverse`, `map`/`filter`/
    `each`/`find`/`any`/`all`, `reduce`, `sum`, `join`, `sort`/`sorted`,
    `concat`, `slice`), the `==` walk, the `in` operator, the `$slice` builtin
    and `repr` -- the last one through the array branch, where `r12` is the
    digit-buffer scratch and the header only arrives in it after the opening
    bracket is appended. The converter preserves every register but `rax`, so a
    body's argument window and count survive the call; it is the reason
    `oskel_alloc`'s "clobbers only rax and r10/r11" contract is worth keeping.

    The collector needed no change: its mark phase hands every 8-byte word of a
    block to `mark_word` and marks only a word that resolves to an arena block,
    so an `int` payload is either ignored or conservatively retains a block it
    happens to name, and the sweep advances by the size word `block_ensure`
    already writes. `clear()` writes a zero capacity, which drops the kind with
    it, and a cleared array promotes again on its next `int` store.

    Numbers on the `arrays` row (200 000 `push` of an `int`, Release, peak RSS
    of the whole process): 7564 -> 4992 KiB, -34 %, with the checksum and the
    printed trace unchanged. `tests/native_build_int_array.oskl` is the fixture
    -- both representations, the promotion on `push` and on the index store, the
    widening by `push`, by an in-range store and by `concat`, `clear()` then
    reuse, 1000 pushes across several block sizes, nesting, and the whole method
    surface -- and it runs on the VM, the IR image and the bytecode image
    (`oskel.build_binary_int_array` and its twin).

    Two traps, each a crash first. The receiver converter takes its array in
    `rdi`, which is also the method's argument window, so
    `emitLoadGenericArrayReceiver` parks the window across the call: without it
    `join` read the array's length as the separator's tag and rendered every
    separator as an `int` (`a.join("-")` printed `a2b`). And the degeneralizing
    store needs the normalized index back after the call, because the converter
    clobbers the scratch registers the index was living in.

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

2. **[P2]** `Map::erase` calls `rebuildIndex()` (O(n)), O(n²) for many
   deletions. Maintain the index incrementally.

   `eraseCanonical` repairs the index in place: the erased key is dropped from
   the map and every position above the hole is decremented, because the entry
   vector shifts down and nothing is swapped. That is the same O(n) as the
   shift it follows, but it is one pass over a small hash table instead of
   `rebuildIndex`'s clear, `reserve` and one rehash per surviving key -- the
   allocation, not the comparison, is what made a loop draining a large map
   quadratic. The map still drops back to a scan (`index.clear()`) the moment it
   shrinks to `kIndexThreshold`, and the insertion order is untouched, so a
   deletion never reorders what `for k, v in m` yields. `value_test`'s
   `testMapEraseKeepsTheIndexConsistent` erases from the front, the middle and
   the back, checks every surviving position against `entries`, keeps a key
   inserted after the deletions, and drains the map under the threshold to pin
   the scan fallback.

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

- #2 — `Map::erase` repairs the key -> position index in place instead of rebuilding it, so draining a large map is one shift plus one decrement pass per deletion. (closed).

### 10. Errors and diagnostics (`src/core/errors.h`, `src/frontend/diagnostic.cpp`)

3. **[P2]** `Warning` carried no code, so a tool could not suppress one warning
   without matching its prose. Every warning now carries a `code` from the
   closed `diag::` vocabulary in `src/core/errors.h` -- `unused-must-use`,
   `deprecated`, `no-such-field`, `duplicate-case` and `int-overflow` --
   assigned at the funnel that builds it (`Compiler::warn`, `Parser::warn`), so
   a new call site has to choose one.

4. **[P2]** `CompileError` carried no code either, so callers matched strings to
   classify an error. Every error now carries one. The default is
   `diag::kSyntax`: the large majority of the throw sites live in the parser, and
   a new site is most likely a syntax error. `Compiler::fail` defaults to
   `semantic`, the lexer passes `lex`, and the families a tool acts on are named
   at the site -- `unknown-name`, `unknown-type`, `arity`, `not-assignable`,
   `duplicate-declaration`, `unsupported`, `constant`, `internal`. The
   vocabulary is coarse on purpose (one code per kind of problem, not per
   message) so it stays stable while messages are reworded, and adding a code is
   additive. `tests/run_check_json_case.cmake` pins a `syntax`, an
   `unknown-type` and a `deprecated` code through `oskel -c --json`.

2. **[P2]** `printSnippet` counts the caret column from the **code
   points** of the prefix (`displayColumns` counts non-continuation bytes) while
   `col` is in bytes, so a multibyte character before the token lands the caret
   on the right column. `testDiagnosticSnippetUtf8Caret` pins a two-byte `é`
   before the offending `;`: the caret sits one byte before it, not two past it.

5. **[P3]** `printRuntimeError` elides frames after 10+10; the boundary
   is verified: a 20-frame stack prints whole and a 21-frame stack reports
   `... 1 more ...` with the same 20 frame lines.
   `testRuntimeTraceElision` pins both sides of it.

49. **[P1]** The AOT arena never reclaimed a value that a long-running loop
    allocates and drops. It does now, in four layers: the frame rewind, the
    implicit loop mark (`ARENA_MARK`/`ARENA_RELEASE` around a body whose
    allocations provably stay inside it), the explicit
    `arenaMark()`/`arenaRelease()` pair behind `std.mem.scoped`, and a
    mark-and-sweep collector reached from `oskel_alloc`'s failure path and
    enabled on every target. A streaming 1M-line JSON scan went from 1.08 GB to
    ~10 MB, and a loop that builds ~1.4 MB per iteration and keeps a length from
    258.8 MB to 5.2 MB. The design record -- the chunk footer, the page table,
    the free lists and the twenty-odd rules each crash or mis-compile taught --
    is `docs/phase14-arena-design.md`. The two "still open" cases the item
    carried are closed: `tests/118_std_fs.oskl` builds and prints `std.fs ok`
    (a zero-byte request indexed a size class before the table), and a 20 000
    part interpolation inside `mem.scoped` returns the same 40 000 bytes on the
    VM and in the image.

### 11. Lexer (`src/frontend/lexer.cpp`)

2. **[P2]** `skipQuoted` for an interpolated string is not fragile: a
   `${...}` calls `scanInterpolation`, which calls `skipQuoted` again on a
   nested `"`, so a string inside an interpolation that itself contains `${...}`
   stays balanced. `testNestedInterpolation` in `lexer_test` pins it.

5. **[P2]** `lex` validates that the source is UTF-8 before lexing:
   an invalid lead byte, an overlong form, a surrogate half, a code point above
   U+10FFFF or a truncated sequence is `source is not valid UTF-8` at the byte's
   line and column. `tests/lexer_test.cpp` pins every shape and the position;
   an escaped `\xFF` stays valid because it is not a source byte.

4. **[P2]** `readEscape` for `\xHH` did not validate the byte in UTF-8. A
   `\xHH` escape is a **raw byte**, not a code point, so a byte that does not
   form a valid sequence (`"\xFF"`) is legal and kept as that byte: the source
   is validated (item 5), the bytes an escape names are not, because that is
   how a program builds binary data. `docs/language.md` §2.4 states the rule
   with the `"\xC3\xA9"` and `"\xFF"` shapes.

8. **[P3]** `operatorToken` did not handle `....`: the lexer matched `...` and
   left a stray `.`, so the parser reported a token the program never wrote.
   A run of four or more dots is now
   `'....' is not an operator; use '...' for a variadic parameter and '..'/'..='
   for a range`, pinned by `tests/errors/four_dots.oskl`.

### 16. ELF and PE emitters (`src/frontend/native/elf.cpp`, `src/frontend/native/pe.cpp`)

4. **[P2]** `buildStaticPe` took an `rdata` block it never used (the
   backend emits its data islands inside `.text`); the parameter is gone and
   every caller is updated, so the signature no longer promises a section the
   emitter cannot produce. `.pdata`/`.xdata` are still generated from
   `FunctionUnwind`.

### 20. Tooling and project

18. **[P2]** `oskel check --json` for editors. `oskel -c --json` prints one
    object -- `{ok, file, diagnostics:[{file, line, column, severity, code,
    message}]}` -- to stdout, with the text mode's exit codes (0 clean, 65
    compile error) and a usage error (64) when `--json` comes without `--check`.
    `checkResultJson` sits beside the text printers in
    `src/frontend/diagnostic.cpp`, `jsonEscape` moved to `src/core/util.h` so the
    CLI and the C ABI share one escaper, and the document and the whole `diag::`
    vocabulary are documented in `docs/language.md`. The VS Code extension runs
    `-c --json` and reads the document (`parseCheckJson` in
    `editors/vscode/src/diagnostics.js`), falling back to the stderr parser when
    the output is not one -- an engine that predates the flag answers "unknown
    option" on stderr and prints nothing. The code reaches the editor as
    `Diagnostic.code`, so a suppression or a quick fix can select it.
    `tests/run_check_json_case.cmake` pins a parse error, a compile error, a
    warning, a clean file, an escaped message and the usage error, and the
    extension tests assert the code arrives. The C ABI and `oskel-lsp` keep
    their own schema for now: carrying the code through them is BACKLOG §20 #23.

23. **[P2]** `oskeldoc` renders Markdown, a semantic HTML page and the JSON
    model. Remaining: a generated `docs/std/` tree checked in by a test, so the
    standard library stays documented; the HTML renderer's Markdown subset
    (tables and nested lists are left as text); and a `.oskc` mode, which needs
    the model serialized in the image -- doc comments are compile-time metadata
    and the bytecode contract deliberately does not carry them.

    All three landed. `docs/std` is generated from the modules' own doc comments
    and checked in; the `std_docs` test re-renders the tree and compares it page
    by page, so an edited comment that was not regenerated fails, and so does a
    page no module produces any more. The HTML renderer now turns a pipe table
    into `<table>`/`<thead>`/`<tbody>` and a deeper `-` item into a nested
    `<ul>` inside the item above it; a construct outside the subset (a heading,
    a block quote, a numbered list) still stays in its paragraph. The image mode
    is opt-in on the *writer*: `oskelc -c file.oskl --emit-docs` embeds the model
    after the chunk (`.oskc` version 11) and `--docs-json`/`oskeldoc` read it
    back without the source, while a plain image keeps the erasure contract
    (`docs_erasure`) and is refused by name, with exit 65, instead of printing
    `{}`. Generating the tree exposed a real defect on the way: `len(s)` and
    `s[i]` rescanned the text per access, so `oskeldoc`'s own JSON path took
    minutes on one module. The VM now caches the code-point count and the
    byte-offset table on the immutable string body
    (`StringObj::length`/`charAt`), which took a 43 KB model from 3m13s to
    0.14 s; the AOT and WebAssembly backends still rescan (§6 #51), and
    `tests/json_large.oskl` is the fixture that fails when the VM regresses.
    `tests/run_oskeldoc_case.cmake` drives the table, the nested list, the
    first-sentence index summary and the image round trip;
    `bytecode_io_test` pins that a plain image carries no model.

24. **[P3]** Annotation processing was **one round per invocation**: `oskelp`
    collected the model of the sources that exist when the command starts, ran
    the processors once, and compiled. A processor therefore could not generate
    a module whose own annotations feed a later processor in the same run; the
    generated module's uses were read on the next command, and a processor that
    needed two passes had to say so in its own output.

    The pass now runs in **rounds** (`kMaxRounds = 8`). Each round re-collects
    the model, so a module one processor generated is an ordinary module of the
    next round, and the document a processor receives leaves out the modules it
    wrote itself -- the `generated` list (`{module, processor}`) names who wrote
    each one, which is both the marker and the filter. A round whose processors
    leave the output directory byte for byte unchanged ends the pass, so a
    processor that regenerates identical output does not restart it; a processor
    that keeps generating new modules is stopped after eight rounds with
    `annotation processing did not settle after 8 rounds: a processor keeps
    generating new modules` and exit 1, never an endless loop.
    `tests/run_oskelp_case.cmake` drives a two-stage chain (a generated module's
    `@Next` use feeds a second processor, which generates the module the program
    imports) and the runaway processor that hits the cap.

---

### 20. Tooling and project

17. **[P2]** `oskel fmt` is the gate the corpus needed. The formatter core
    landed earlier as `oskel-fmt`, with `oskel fmt` handing it the same command
    line; what was missing was the ability to point it at a tree. A directory
    argument now stands for every `.oskl` below it, recursively and in sorted
    order (the sort is what makes the report identical on Linux, macOS and
    Windows, whose iteration orders differ), skipping `.git`, `.oskel`, `build`,
    `node_modules` and `target` -- generated trees whose reformat the next build
    throws away. A directory with no `.oskl` is not an error (exit `0`) while a
    path that does not exist is (exit `2`). The same change fixed a crash: an
    `ifstream` on a directory opens on Linux and throws on the first read, and
    the uncaught `std::ios_base::failure` reached `main`, so the documented
    `oskel-fmt --check src/` aborted with `terminate called ... Is a directory`.
    The corpus was then reformatted in one commit (whitespace only) and the gate
    is `oskel.fmt_corpus`, a CTest test that runs
    `oskel-fmt --check std examples tools/oskelp/src` from the source root, so it
    covers every platform the matrix builds instead of one workflow step.
    `.gitattributes` pins `*.oskl` to `eol=lf`, because a checkout that
    materialises CRLF would report every file as unformatted. The full suite is
    green over the reformatted tree, which is the evidence that the layout rules
    change no program. `tests/run_fmt_case.cmake` covers the walk, the skipped
    `build/`, the empty directory and the missing path.

20. **[P3]** The single build profile is stated where a Cargo user looks for
    `--release`. `docs/oskelp.md` gained a **Build profiles** section, the
    `oskelp build` section links to it, and `oskelp --help` says it outright:
    there is no `--release` and no `--debug`, because the AOT backend has no
    optimization level to select and `target/<name>` is the same image either
    way. `tests/run_oskelp_case.cmake` pins the help wording, so the sentence
    cannot disappear while the flag stays absent.

22. **[P2]** The editor server surface is complete, and this item was its
    status record rather than a gap. Every capability it lists -- the
    `initialize`/`shutdown`/`exit` lifecycle, incremental sync (`change: 2`,
    including the UTF-16 range application), `publishDiagnostics`,
    `textDocument/formatting` over the formatter's own token stream, completion,
    signature help, hover, definition, prepare-rename/rename, references,
    document highlights, document symbols, folding ranges and
    `workspace/symbol` -- is implemented in both servers and pinned by
    `tests/lsp_session.py`, which runs the same session against
    `oskel-lsp` (C++) and `oskel-lsp-oskl` (the Oskel image), so a capability
    that only one of them answered would fail the suite. The C++ server is the
    arm64 fallback by design, not a pending port: the hosted image cannot
    execute there. `docs/oskel-lsp.md` records the conservative refusals of
    rename and the roots the ABI receives.

16. **[P2]** `oskelint` is finished as specified: `builtin-shadow`,
    `unused-declaration` and `var-never-reassigned` are the three rules, the
    `[lint]` table of the nearest `oskel.toml` turns one off per project with
    `--disable`/`--enable` overriding it, and `--fix` rewrites a
    never-reassigned `var` as `let` and removes a provably unused declaration
    whose initializer has no observable effect when it occupies its line alone.
    The ~300 `var`s the rule found in `std`, `examples` and `tools/oskelp/src`
    are `let`, and `oskelint.clean_tree` fails the suite on a new
    `var-never-reassigned` or `unused-declaration` anywhere in those trees.
    `@MustUse` stays a compiler warning on purpose: `oskel` already reports a
    discarded call, and a second copy could disagree with it.

8. **[P3]** The UI tutorial exists: `docs/tutorial-ui.md` builds
    `examples/ui/hello.oskl` -- a 42-line window with a heading, two lines of
    text and a button that counts its clicks -- line by line, in the shape
    `docs/tutorial-cli.md` established (one complete program, explained section
    by section, with what not to do and where to go next). It covers the three
    layers (`std.ui` portable, `std.ui.window` presentation, the SDL3/Skia
    bindings internal), why a handler rebuilds `root.child` and when to reach
    for `ui.bind` instead, how to run the window on an installed SDK and as a
    native binary, and how `--dump` renders the display list with no display --
    the path `tools/capture_ui_screenshots.py --only hello` paints into the
    screenshot the page opens with. The example is registered in that script
    and in a new gate, `oskel.check_ui_examples`, which compiles every program
    under `examples/ui/` with `oskel -c` on every platform: those programs are
    outside the `examples/*.oskl` glob (they need SDL3 to run and cannot be
    built freestanding), so nothing compiled them and an example could stop
    parsing unnoticed.
21. **[P2]** The §6 design diaries were split out. The arena and collector
    record is `docs/phase14-arena-design.md` and the library build is
    `docs/phase10-library-design.md`; §6 keeps only atomic items with closure
    criteria, and `§6 #49` closed with the split because its two "still open"
    cases no longer reproduce. The async and arm64 records already lived in
    `docs/phase11-async-design.md` and `docs/phase10-arm64-design.md`, and each
    of the four essays now opens with an **Atomic follow-ups** list, so a
    contributor can act without reading the history. `AGENTS.md`'s arena note
    was corrected in the same change: it still said the arena had no
    reclamation.

50. **[P3]** The backlog's item numbers collided between the active list and
    this file, so a `§N #M` reference was ambiguous: `docs/BACKLOG.md` §6 still
    answers 27, 28, 42, 43, 50 and 51 and this file's index used the same six
    for the stored callback, the callback struct return, the register file, the
    thread-handle value, `std.zstd` and the PostgreSQL driver; §20 collided on
    19, and its index also carried two items numbered 18 and two numbered 32.
    The active list keeps its numbers (a reference resolves there first), so the
    closed side moved to free ones: §6 57 (stored callback), 58 (callback
    struct return), 59 (register file / `arith`), 60 (handle value), 61
    (`std.zstd`), 62 (`str`/`repr` quadratic) and 63 (PostgreSQL), §20 51
    (unknown type name), 52 (`oskelp bench`) and 53 (Windows `cxxbind.skia`).
    §6 56 went to an active item that landed while the sweep was in review, so
    the closed block moved one up rather than take the number back.
    Every reference that meant a closed item was repointed in the same change --
    `AGENTS.md`, `DEVELOPMENT.md`, `docs/linker.md`, `docs/sdl.md`, the comments
    in `src/main.cpp`, `src/runtime/ffi.cpp`, `src/runtime/runtime.h`,
    `src/frontend/native/wasm.cpp` and the fixtures -- while a reference to an
    active item was left alone (the hundred-odd `BACKLOG item 43` markers mean
    the signature rule, which is still §6 #43). Two stale references were fixed
    on the way: `AGENTS.md` cited section 14's item 42 for loop register
    promotion (a section that has no 42), and
    `tests/native_build_unset_global.oskl` cited item 30 for the
    read-before-assigned divergence, which is §6 #31. `CHANGELOG.md` keeps its
    historical references untouched. `tools/backlog_numbers.py` -- CTest
    `backlog_numbers` -- now fails the suite when an active number reappears
    here, when one section repeats a number, or when a reference names an item
    neither file has, so the sweep cannot silently regress.

68. **[P2] Lowering a `std.ui` program took 35 s and emitted 6.9 MB.**
    `oskel build --mode hosted --emit-object tests/native_build_ui.oskl` spent
    35.3 s of CPU in `oskelc` for a 6 933 104-byte object, while running the same
    file on the VM takes 1.3 s. It was not the link (the host `cc` adds under a
    second) and not one fixture: fifty `native_build_ui*` programs cost the same
    order of magnitude each, which is why the sanitizer job could not run them
    inside the 1500 s CTest timeout at all (they carry the `asan-slow` label in
    `CMakeLists.txt`) and why the Release matrix spent most of its wall clock
    there. The suspicion was that something in the lowering is superlinear in
    the program size, and it was -- twice.

    `gprof` on a `-pg` build named both. First, `CodeGen::resolveFixups` was
    57% of the CPU and the fixup vector's reallocation another 20%:
    `CodeGen::bind` rescanned every pending rel32 reference on every label, so a
    function with many labels was quadratic. `fixups_` is append-only now and
    each label owns a chain through it (`fixupHead_`, `PendingFixup::next`), so
    binding a label patches only its own references, and a backward reference is
    patched when it is recorded. Second, `checkedGlobalReads` was 26% of what
    was left plus 22% in `unordered_set<std::string>` assignment: the "may be
    unset" dataflow kept one string set per instruction and copied it per step.
    The state is a bitset over the candidate names now, so a copy and a union are
    a word copy and an OR.

    Measured on the same fixture and host, Release: **35 847 ms -> 1 722 ms**,
    and the object is byte for byte the same (`sha256 dfa89ac4...` before and
    after both changes). The remaining profile is flat. A regression here is
    visible as the `native_build_ui*` fixtures exceeding their CTest timeout on
    a slow runner, which is what the `asan-slow` label records.

55. **[P3]** Move the last `tools/*.py` development script to Oskel.
    `backlog_numbers`, `backlog_dashboard`, `gen_unicode_case`,
    `prepare_ui_deps` and `capture_ui_screenshots` already were
    (`docs/tooling-migration.md`). `capture_browser_screenshot.py` started
    Xvfb, openbox and Chromium as long-lived child processes, found the window
    and killed the process group; `std.os.process` had no spawn/kill primitive.
    `std.http.server` covered the static-server half. It is now an `oskelp`
    project under `tools/capture_browser_screenshot`: `std.os.process` gained
    `spawnProcess`/`spawnArgs`, `isAlive`, `wait` and `terminate`, and
    `std.fs.readBytes` serves the `.wasm` module through the standard library's
    HTTP server. `tools/capture_browser_screenshot.py` is deleted, so no
    `tools/*.py` development script remains. The POSIX child runs under
    `setsid -w` when the host provides it, which is what lets `terminate`
    signal the whole process group; Windows uses `Start-Process` and
    `taskkill /T`. The hosted AOT image and the VM agree on the fixture
    (`oskel.build_process_spawn_hosted`), and the browser tool's parser is
    pinned by `capture_browser_screenshot.plan`.
65. **[P2]** A fused member call named the *call*'s position when the member
    did not resolve: `[1].nope()` reported `1:9` in an image while the VM
    reported the member read's own `1:2`, and `print(xs.nope())` reported
    `7:14` against the VM's `7:7`. The refusal happens inside the shared
    `oskel_bound_call` body, which cannot know where the member was written, and
    the sink's PC lookup named the `CALL`, which is the instruction that stored
    the position last. The fix is a hidden `memberPositionSlot` global, reserved
    only when a proto has a fused call (`hasFusedMemberCall`), plus the site
    publishing the member read's line and column: the bytecode path finds the
    partner `GETTABLE` by the receiver register (`passMemberPosition`) and the
    IR path reads the pair off the defining `MemberGet` inst. The helper
    publishes it at `failMember` and sets the flag, and `emitFailDynamic` skips
    its PC lookup once, clearing the flag so the next error looks up normally; a
    member that exists but is not callable keeps the call's position, which is
    what the VM names there. `tests/aot_member_refusal.oskl` (top level) and
    `tests/aot_member_refusal_fn.oskl` (inside a function body) pin it, and
    `tests/aot_runtime_error.cmake` compares the image's `FILE:LINE:COL` with
    the VM's, so a refusal that reports the call fails the suite.
57. **[P2]** `oskelc -c` wrote images whose `asm fn` bodies the backend
    refuses. The assembler's rules (`ret`, `leave`, a write to `rbp`/`rsp`, an
    operand shape the x86-64 encoder does not have, an unknown or duplicate
    label) are checked in `emitAsmFunction`, which `oskel build` reaches and
    `oskelc -c` did not: a sweep of all 510 `tests/*.oskl` fixtures through
    `oskelc -c` found 22 -- every deliberately-invalid `asm_*` fixture --
    writing an image that exited 0 and then failed `oskel build <image>` with
    exit 65, a distributable artifact that cannot be built. The writer now
    assembles every body before it writes one, through
    `native_asm::validateAsmBody` (the same function `oskelv` uses, so the rule
    and the mnemonic vocabulary keep one owner), and refuses with exit 65 and
    `<file>: asm function 'bad' at 6:5: the compiler emits the epilogue; omit
    'ret'`. `oskelc.refuses_asm_body` pins the refusal, the message and the
    absence of an output file, over `tests/verify/asm_ret.oskl`. The 22
    fixtures needed no change: they drive `oskel build`, which refuses at the
    lowering as it always did, so the layering they encode ("the front end
    accepts, the backend rejects") still holds for the source path while the
    artifact path stopped producing the landmine. `oskelv` keeps its half of
    the check for an image from anywhere else, over an in-process image in
    `tests/unit/verify_test.cpp`. (closed).

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

1. **[P2]** `Value::equalsImpl` kept the `(container, container)` pairs it had
    already compared in a vector and linear-scanned it on every container, so
    comparing heavily nested arrays or maps was O(n^2) in the number of
    containers -- the scan ran even without a cycle. The pairs live in an
    `EqualityVisited` (`std::unordered_set` over the two `RefCounted*`, with a
    hash that mixes both), so each check is O(1) and the comparison is linear.
    Semantics are unchanged: a cyclic structure still compares coinductively,
    and `tests/vm_test.cpp` pins a self-referential array equal to itself and to
    an isomorphic cycle. (commit `8305a837`).

## Closed item index

The one-line record of every closed item, decided or out of scope. They keep
their original numbers so `§N #M` references resolve; the longer write-ups of
the recently closed ones are above, and the rest is in the git history. Item
numbers are stable and never reused.

### 1. VM (`src/runtime/vm.cpp`)

- #1 — `ITER` over a map yielded only the key; `for k, v` then did a `$mapValue` lookup per iteration. (closed).
- #2 — `ITER` (and `compileForIn`) used `instruction.jump` as the output register. (closed).
- #6 — `scratchCells_` grew without bound across nested calls and was never reclaimed until the next `run()`; `VM::call` now clears its cell and drops the slots of calls that already returned. (closed).
- #7 — `Jit::get`/`getHot` keyed on the `Bytecode` object alone; `Bytecode::revision`/`touch()` now makes an edited proto recompile (and restart the tier). (closed).
- #8 — the frame window was derived in the VM and in the JIT's analysis; `Bytecode::frameRegisters()`/`frameLocals()` is now the one derivation. (closed).

### 2. Parser (`src/frontend/parser.cpp`)

- #1 — `resolveTopLevelConsts` builds `reordered` but it is identical to the input: the hoisting the comment promises is not implemented, and the inline... (closed).
- #2 — `parseStructLiteralBody` does not support the shorthand `Point { x, y }`. (closed).
- #3 — `parseSwitch` accepts only literals and ranges as `case` labels; a `const` label (`case FOO:`) fails. (closed).
- #4 — `parseImport` did not reject `from` being a user variable, so `import { x } from from;` was ambiguous, and `import m.from;` silently resolved a... (closed).
- #5 — `parseProgram` pre-scanned `structNames_` without requiring `struct` to be followed by `{`, so a malformed declaration was either registered... (closed).
- #7 — the unary overflow warning read the wrapper's position while the binary case read the operator's; `UnaryExpr` now carries `opLine`/`opCol` like `BinaryExpr`, and a FileCheck case pins both columns. (closed).
- #8 — `parseRange` already suggested the alternative ("use a variable for a chained range") and the suggested form compiles; the item was stale, and `tests/filecheck/chained_range.oskl` pins the message. (closed).
- #17 — User-defined annotations landed (`@interface`, docs/language.md §7.8): named fields with an optional type and default, validated against each use (unknown field, duplicate, missing required field, non-constant value, wrong type), compile-time metadata only so the bytecode is identical with and without them. (closed).
- #10 — An imported `struct` is a type name and a literal in the importing module: the parser seeds its shape through the module probe and the compiler validates the literal's fields against the declaration, so `import { Date } from std.datetime;` plus `Date { year: 2026, month: 12, day: 11 }` works in all four import forms. (closed).
- #11 — `parseFullExpression` swallowed an optional `;` for every caller, so `"${1;}"` compiled; the terminator is now the caller's choice (the REPL keeps it, interpolation does not), pinned by `tests/filecheck/interp_semicolon.oskl` and `tests/repl/entries.in`. (closed).

### 3. Compiler (`src/frontend/compiler.cpp`)

- #2 — `compileBlockBody` split into `registerBlockMetadata`, `hoistBlockFunctions` and `compileBlockStatements`. (closed).
- #3 — the predeclared local slot now lives on `LetStmt`/`FnDeclStmt` (`predeclaredSlot`) instead of two `unordered_map`s keyed by node address. (closed).
- #4 — `compileWhile`/`compileDoWhile`/`compileFor`/`compileForIn` now use one `LoopScope` guard for `loops_.push_back`, `deferMinDepth`, body compilation and `pop`. (closed).
- #1 — `checkAssignable` and `assignError` duplicate logic; a change in one can be missed in the other. (closed).
- #5 — `compileImport` does not reject an alias that collides with a declared struct (an alias `Point` and a `struct Point` coexist; the winner is... (closed).
- #6 — `compileTry`/`compileReturn` emit `emitDeferredBlocks(1)` before `RETURN`; the interaction of `try` inside a block with a `defer` was untested. (closed).
- #7 — `compileCatch` does not emit `emitDeferredBlocks` on the fallback path; whether a fallback block's `defer` runs was undefined. (closed).
- #8 — `compileExternBlock` does not reject a symbol that collides with a builtin (`print`, `len`, ...), which then shadows it silently. (closed).
- #18 — Unions have no consumer: flow-sensitive narrowing landed on `type`/`isError`/`nil` checks in an `if`, so a union alternative can be used where a single type is required (docs/language.md §4.5). (closed).
- #14 — `@Public` exports a top-level `_`-prefixed name: the module table, the symbol list a selective import validates and the `@Deprecated` propagation all honour it (docs/language.md §7.7.2). (closed).
- #15 — The `compileStructLiteral` comment now says the map follows the declaration order, not the literal's order. (closed).
- #17 — The REPL entry split is structural (try an expression, fall back to a program) instead of the `isStatementStart` keyword heuristic; `repl.entries` covers declarations and expressions. (closed).
- #12 — `resolveFromFrame` does not detect "upvalue cycles": the enclosing chain is acyclic by lexical scoping and nesting is capped at 128 by the parser, so the walk is a loop now rather than a recursion, and the mutual-recursion shapes are compared with the VM in `native_build_upvalue_capture`. (closed).

### 4. AST (`src/frontend/ast.h`)

- #1 — The iterative teardown names every node's children in one place (`collectNodeChildren`), and a new variant alternative without a branch hits a `static_assert`. (closed).
- #2 — `TypeRef` is a variant (absent | name | union | callback) with `nullable`/`typeArgs` as modifiers; `unionOf` folds `nil` and normalises an empty alternative list, and `testTypeRefIsAVariant` pins the three spellings. (closed).
- #3 — `MapEntry`'s key is a variant of literal text and computed expression, built through `MapEntry::literal`/`computed`; a literal key is pure and carries no sub-expression. (closed).
- #6 — `LambdaExpr::body` is a `BlockStmt` by type; `asBlock` is the one conversion and the compiler has no "is it a block?" branch left. (closed).

### 5. JIT (`src/runtime/jit/jit.cpp`)

- #2 — `Jit::get` cached failures (a null function) with no size cap, so a long REPL session held every entry's `Bytecode` and executable mapping alive... (closed).
- #3 — `JitFunction::call` did not validate `args.size() == numParams`; `jitFor` checks first, but a direct `call` did not, so a shorter vector was an... (closed).
- #4 — `Jit::get` keys on `proto.get()`; if a `Bytecode` is freed and another lands at the same address the cache returns the wrong JIT. (closed).
- #5 — `jitHostSupported()` does not cover macOS. (closed).
- #6 — On Windows `JitCode::assign` always returns false; the user gets no JIT and no message. (closed).
- #10 — `successors` pushed a negative or past-the-end jump target; filtered later in the fixpoint, but fragile. (closed).

### 6. AOT backend (`src/frontend/native/lower.cpp`, `src/frontend/native/runtime.cpp`)

- #65 — A fused member call reported the call's position on a member refusal while the VM named the member read's; a hidden flag global plus the position the site publishes make the image match, pinned by `aot_member_refusal`/`aot_member_refusal_fn` through the harness's position comparison. (closed).
- #1 — VM/AOT divergence in collection methods: the array methods bind in AOT (`push`/`pop` in PHASE 7c.3c, `shift`/`unshift`/`insert`/... (closed).
- #2 — VM/AOT divergence in structural equality: `[1,2] == [1,2]` is true in the VM (content) and false in AOT (identity). (closed).
- #3 — VM/AOT divergence in `try`/`catch`: `$isError` in AOT used to always return false, so `try`/`catch` never caught. (closed).
- #4 — `pcall` is implemented in AOT (BACKLOG §6 item 4): the builtin calls the callee and turns a raised runtime error into a value, so `pcall` returns... (closed).
- #5 — `error()`/`makeError` is now implemented in AOT (PHASE 7c.5c): `error(message, code?)` builds a real error value, and `type(err)`, `isError`,... (closed).
- #6 — The AOT map has a lazy hash index; `map.get` is O(1) like the VM. (closed).
- #7 — VM/AOT divergence in string iteration: AOT allocates one `AotString` per character; a 1M-char string means 1M arena allocations. (closed).
- #8 — `emitContains` for arrays uses `AotCompareOp::Eq`, which used to be identity for arrays/maps; now that equality is structural, `in` over an array... (closed).
- #9 — `emitMemberGet` for a string binds every string method the VM exposes (`upper`, `lower`, `trim`, `trimStart`, `trimEnd`, `split`, `lines`,... (closed).
- #10 — `emitIterNext` for `str` allocates a string per character — same as item 7, and blocked on the same arena limit. (closed).
- #11 — `collectGlobals` does not detect name-resolution cycles: a `GETGLOBAL` of a name assigned only inside a never-called function is accepted and... (closed).
- #12 — `collectGlobals` pre-assigns builtin slots in first-read order; a `var print` then overwrites the builtin. (closed).
- #19 — AOT FFI landed for scalars, `cstring`, `ptr`, structs by value and callbacks; callbacks now also cross the boundary on Windows (Microsoft x64) and x86-64 macOS (System V), in both engines. (closed).
- #20 — VM/AOT divergence in string iteration: `emitIterNext`'s `str` branch built the character but fell through into the `range` block, which overwrote... (closed).
- #21 — VM/AOT divergence in negative string indexing: `"abc"[-1]` is `"c"` in the VM (`ops::normalizeIndex` rebases a negative index against the... (closed).
- #22 — VM/AOT divergence in a function's text representation: `repr`/`str` of a named function is `<fn name>` in the VM (`<native fn name>` for a host... (closed).
- #23 — VM/AOT divergence in the value of a returned `cstring` (PHASE 7f.6). (closed).
- #24 — Silent memory corruption when a rendered collection crossed the string builder's 64-byte initial capacity. (closed).
- #25 — The fourteen host-dependent builtins were seeded in AOT; no builtin is VM-only. (closed).
- #27 — A returned `cstring` lost the C allocation it was copied from, so an API's own `free` had nothing to release. `cstrSource` exposes the address as an opaque `ptr` (nil when the handle owns only its copy), on the VM, x86-64, arm64 and WebAssembly; `std.ffi.source` wraps it and `std.internal.sdl.clipboardText` releases SDL's allocation with `SDL_free`. (closed).
- #57 — A callback stored by C for a later call worked in AOT but not in the VM. (closed).
- #58 — A callback returning a struct by value was supported by the VM (the descriptor/closure stub) and rejected by the AOT backend. (closed).
- #55 — An empty class instance prints `Empty {}` on the VM, the x86-64 image and WebAssembly; the VM doubled the closing brace and both native printers padded the empty map. `native_build_ctor` and `native_build_wasm_classes` pin it. (closed).
- #29 — A callback stub occupied one `mmap` page per registration. Both engines now fill 512-byte slots in a shared page (eight per 4096-byte page), make the page writable only while a slot is copied, and keep it executable afterwards; the page still lives for the process lifetime because C may store the pointer. `tests/native_build_extern_callback_pool.oskl` checks that twelve registrations share at most two pages and that the first and last callbacks still run. (closed).
- #31 — VM/AOT divergence in reading a global before it is assigned: the VM fails with `runtime error: undefined variable '<name>'` and exit 70, while the... (decision).
- #33 — The emitted arena was one fixed 1 MiB region, mapped at entry and never grown, so a program that allocated more -- 10 000 `arr.push` calls, a 20... (closed).
- #35 — A bound method read no longer allocates; the AOT fuses the call. (closed).
- #36 — `join` is linear in AOT and WASM. (closed).
- #70 — An arm64 image appends `join`/`str`/`repr` into an `AotStringBuilder` (the x86-64 shape) instead of concatenating per part, so a large join or container render is linear; the fixture adds a 5 000-part join, a 5 000-element `str` and a nested map. (closed).
- #37 — The WASM host harness truncated a linear-memory address above 2 GiB: the JS API passes an `i32` parameter as a *signed* number, so the `ptr` the... (closed).
- #41 — `std.thread` has a hosted AOT thread entry (PHASE 15.2a) and a hosted
  AOT `Mutex` (PHASE 15.2b): `threadStart`/`threadJoin`/`threadIsAlive`/
  `threadCurrentId`/`threadSleep`/`threadYield` run on real OS threads, each
  worker gets its own arena and the global table stays shared, and `Mutex` is a
  `pthread_mutex_t`/`SRWLOCK` behind a 64-slot handle table whose ids are
  1-based indices, so a forged id is a clean error and never a wild read. Two
  threads calling `Mutex()` for the first time at the same instant can race on
  the table (the VM serializes its registry), so create mutexes before starting
  workers; the table holds 64 mutexes. `Channel` (PHASE 15.2c) is a real OS
  queue behind the same kind of handle table: a record holds the host mutex and
  condition variable plus head/tail/count/capacity/closed, the queue is a
  singly-linked list of 24-byte arena nodes recycled through a per-channel
  free-list, `send` parks while a bounded channel is full and `receive` parks
  while it is empty, and every mutation broadcasts so the opposite waiter
  wakes. `send` on a closed channel raises and `receive` returns an error value
  once the queue drains, which is the VM's asymmetry. The table holds 64
  channels and its first-use allocation races the same way the mutex table
  does. Freestanding and WASM keep rejecting the module with exit 65. The
  VM-side GC is quiescent while workers run, so worker-created cycles are
  reclaimed after the last join.
- #60 — VM/AOT divergence in the *value* of a thread, mutex or channel handle:
  the VM numbers all three surfaces from one `nextId_` counter, while a
  compiled image keeps one table per surface, so `thread.start(...)` followed
  by `Mutex()` yields `2` for the mutex in the VM and `1` in the image. The
  handle is still usable on both engines and every operation behaves
  identically; only the printed number differs. A fixture must therefore never
  print a handle, and the error messages that name one (`channel 3 does not
  exist`) are only comparable by their tail. Unifying the numbering would mean
  one shared counter in the image across three tables; (open, deliberate).
- #59 — the AOT register file lives in the frame, so a pure integer loop
  reloads and stores every operand per operation. `arith` (20 000 000
  iterations of `s = s + i * 2`, no allocation) takes 173.8 ms in the
  freestanding image against 13.9 ms in the VM with the JIT and 47.8 ms on
  Node, the one row of the suite where the JIT beats the binary. `emitIntArith`
  already inlines the `int op int` case, so the gap is the memory traffic and
  the tag checks per operation, not a helper call; `fib`, `arrays` and
  `strings` stay ahead of the JIT because their per-item cost is a call or an
  allocation, which dominates. The loop itself is the cost: a variant that
  only increments `i` still takes 125.1 ms (6.3 ns per iteration, ~19 cycles),
  and `s = s + i` adds 24.7 ms. The emitted loop moves every operand through
  16-byte frame slots -- load into `-0x10`, compare, store the `Bool` result,
  reload it, convert to truthiness -- so each iteration is a chain of
  store-to-load forwards (~5 cycles each) instead of `inc`/`cmp`/`jl` on a
  register. (open: register allocation for hot loops).
- #44 — A Windows freestanding image that raised a runtime error from inside an
  async step exited with an access violation (`0xC0000005`) instead of 70. The
  `$wait` builtin's descriptor frame was 536 bytes (8 mod 16), so its calls ran
  misaligned for the Win64 ABI and the fail sink's `ExitProcess` faulted inside
  kernel32; the frame is 528 bytes and `sbAppendEscaped` is 48. The reproducer
  was `awaitReady` on a file handle, which the Windows prelude refused; the
  Windows descriptor binding (item 32) now waits on kernel handles, so
  `tests/73_async_event_loop.oskl` passes there and is registered in
  `oskel_aot_parity_fixtures`. Bare metal still has no descriptor source;
  item 32 tracks that capability gap. (closed).
- `std.clib` is portable across the three hosted destinations (was open §6 item
  41, a number that collided with the closed `std.thread` entry above): the
  `cErrno()`/`cSetErrno()` builtins bind the accessor the target's C library
  names -- `__errno_location` on glibc and musl, `__error` on macOS, `_errno` on
  the UCRT -- so `std/clib.oskl` is a thin wrapper with no `extern "C"`
  declaration of an accessor, no `buffer(4)`/`memcpy` dance, and no Linux-only
  refusal. `oskel build` still refuses a freestanding image and WebAssembly,
  which have no C library, and `oskel.build_clib_hosted` runs the fixture on the
  VM and as a hosted image on Linux, macOS and Windows. The `E*` constants that
  differ per C library (`EAGAIN`, the socket and name errors) are resolved when
  the module loads through `platform()`, so a macOS or Windows program compares
  `errno()` against the right number; a constant the target does not define
  keeps the Linux value. `tests/native_build_clib.oskl` pins all 50 on the three
  hosted platforms. (closed).

- #46 — The dynamic-FFI builtins are no longer VM-only: a hosted image seeds `dlopen`/`dlsym`, and `cfn` binds an address to a literal prototype through a per-signature thunk, so `std.ffi`'s `bind`/`bindNamed`/`resolve` work; freestanding and WebAssembly keep the loader refusal. (closed).

- #63 — A PostgreSQL driver for `std.database`: `std.database.postgres` over libpq, `bindgen`-generated bindings, `?`/`$n` rewrite, SQLSTATE, hosted parity and the two exit-65 refusals; CI installs PostgreSQL on every runner. (closed).

- #61 — `std.zstd` decodes compressed blocks: Huffman literals (direct and FSE-compressed weights, 1 and 4 streams) and FSE sequences (predefined/RLE/compressed/repeat tables, repeat offsets), with the frame layer and the interop test. (closed).

- #26 — WebAssembly backend gaps: the file family landed through the host's
  `oskel.fs*` imports (Node and WASI), so the module covers the whole language
  and the portable standard library; a native UI window, threads, a raw
  FFI/loader, `errno` and sockets stay out by design. (closed).
- #49 — The AOT arena reclaims: the frame rewind, the implicit loop mark, `arenaMark()`/`arenaRelease()` behind `std.mem.scoped` and a mark-and-sweep collector on every target (1.08 GB -> ~10 MB on a 1M-line scan); design record in `docs/phase14-arena-design.md`. (closed).
- #66 — An arm64 image that read `pcall` faulted at the end of the program: the handler record lived in `x23` across `oskel_call`, which preserves only `x29`/`x30`, so `free` released a stale pointer; it is reloaded from its frame slot now. (closed).
- #47 — An undefined global is a build error under `oskel build` and a
  catchable runtime error in the VM; the difference is documented in
  `docs/language.md` §16 and `docs/architecture.md` and is kept so a
  misspelled builtin fails the build. (decision).
- #68 — Lowering `native_build_ui.oskl` took 35 s: `CodeGen::bind` rescanned every pending fixup (now a per-label chain) and `checkedGlobalReads` kept a string set per instruction (now a bitset); 35 847 ms -> 1 722 ms with a byte-identical object. (closed).
- #50 — Non-string map *method* keys: the arm64 `member_get`/`bound_call` pair landed and a map method takes the x86-64/WebAssembly type-tagged key (`m.has(1)` is false for the key `"1"`, and `m[1]` still canonicalises), compared with the VM in `native_build_arm64`. (closed).
- #56 — The arm64 backend's bound-method surface: `member_get`/`bound_call` over `native/methods.h` bind every array, map, string and range method, as a value and fused, so `sort`/`sorted`/`sum`, the string accessors the fast path skips and the tagged map keys all answer the VM's values; the struct/callback/variadic thunk is the remaining gap. (closed).
- #73 — A hosted image of `tests/170_std_http_server.oskl` read never-written memory: the AOT `Mutex`/`Channel` 64-slot table came from the arena un-zeroed and the free-slot scan treated the garbage as used. `b1f5847` zeroes both tables before they are published, and 30 fixture runs (15 plain, 12 under `MALLOC_PERTURB_`, 3 through CTest) plus 12 runs of each of the three images are clean; the `valgrind` records that remain are the collector's conservative stack scan, reproduced by a twelve-line allocation loop. It was filed under §20 by mistake. (closed).

- #64 — A range whose last value is the end of the `int` range (`MAX..=MAX`, or a descending one ending at `MIN`) looped forever: the cursor stepped past the bound and `INT64_MAX + 1` wrapped back into the range. The turn that visits the last value now leaves the cursor `Bool`, which every reader treats as done, in the VM, the x86-64 helper and both inline steps, WebAssembly and arm64. (closed).
- #83 — An image carried every proto, every imported module body and every builtin the standard library declares: a module body is now a root only when a reachable proto reads one of its exports, an unreachable proto is a nil stub, and a builtin's slot is seeded only for a name a reachable proto reads (a `native fn` declaration is not a read). `print("Hola Mundo")` after `import std.math.*;` went 236 KB -> 188 KB, and a file beside the entry point that nothing imports leaves the image byte for byte. (closed).
### 7. FFI (`src/runtime/ffi.cpp`)

- #1 — `extern "C"` does not support variadics; `printf` cannot be declared. (closed).
- #2 — `extern "C"` does not support structs larger than 16 bytes by value (System V passes them via a hidden pointer / `sret`). (closed).
- #3 — `extern "C"` does not support callbacks returning structs (scalars only). (closed).
- #4 — `extern "C"` does not support nested callbacks (a callback that takes another callback). (out of scope).
- #5 — `extern "C"` does not support `long double`. (out of scope).
- #6 — `extern "C"` does not support `__int128`. (out of scope).
- #7 — `extern "C"` does not support arrays by value. (out of scope).
- #8 — `extern "C"` does not support C unions. (out of scope).
- #9 — `extern "C"` does not support bitfields. (out of scope).
- #10 — `extern "C"` does not support C enums (only `int`). (not a bug).
- #11 — `installExtern` does not detect two `extern "C"` declarations of the same name in different modules; the last wins silently. (closed).
- #12 — `wrapPointerValue` for `cstring` calls `strlen`, which reads past the buffer if the pointer is not NUL-terminated — UB from a host that returns a... (closed).
- #13 — `oskellCallbackTrampoline` catches `std::exception` with a generic message; a non-`RuntimeError` type is lost. (closed).
- #14 — `CallbackObj::pendingError` is not reset between invocations; a second call sees the first call's pending error. (not a bug).
- #15 — `makeExternNative` does not validate `address != nullptr` (the caller does). (closed).
- #16 — `makeCallback` does not validate that the value is a `Func` before building the `CallbackObj` (the caller does). (closed).
- #17 — `dispatch` for callbacks is limited to `kMaxExternArgs = 6`; the error message does not say so. (not a bug).
- #18 — `pointerAddress` for a `str` used `asStr().c_str()`, so a C function that
  wrote through a `cstring`/`ptr` argument could mutate the Oskel string. The
  VM now copies each string into a per-call buffer, matching the AOT backend's
  arena copy; the mutation is visible only through the returned handle. (closed).
- #19 — `installExterns` recurses over children; make it iterative for deep module trees. (closed).
- #20 — FFI under `oskel build` is hosted-only. (decision).
- #21 — A callback returning a `cstring`/`ptr` stored a pointer into the
  temporary `Value` the callback returned; C could keep it after the callback
  returned. The development engine now retains the value in the `CallbackObj`,
  matching the AOT arena. (closed).
- #22 — A callback with a struct parameter was rejected by both engines. The
  VM and the AOT backend now rebuild the map from the register eightbytes or
  the incoming stack area (class MEMORY), and `bindgen` emits the declaration
  instead of skipping it. Nested struct fields followed in PHASE 7f.18: the
  layout is recursive, so a callback, argument or return may carry one. (closed).

- #75 — the arm64 backend did not bind `random`/`seed`: `mt19937_64` is emitted
  as four arm64 helpers plus the two builtin bodies, over a 2504-byte state block
  whose pointer lives in a hidden global, so a draw matches the VM's line for
  line. `oskel.build_arm64_linux_random` compares the fixture under
  `qemu-aarch64` and the catalogue check's arm64 exception list is empty.
  (closed).
- #76 — a `pcall`-caught arity failure lost its `, got N` tail on arm64: the catch
  path now builds the whole sentence before it hands it to the handler record,
  and the uncaught path keeps writing the tail itself. (closed).

### 8. GC (`src/core/gc.cpp`)

- #1 — `gcCollect` did not run at `SETTABLE`/`GETTABLE` safe points, only at `CLOSURE` and `NEWTABLE`, so a loop that only mutated self-referencing... (closed).
- #2 — `gcCollect` is not reentrant; the `collecting` flag silently ignored a nested call. (closed).
- #3 — `GcNode::track()` does not validate that the object is not already tracked (`link()` does). (not a bug).
- #4 — `gcCollect` does not handle objects created during collection: a `clear` that creates an object moves `registryHead` and can invalidate the... (closed).

### 9. Value (`src/core/value.cpp`, `src/core/value.h`)

- #1 — `Value::equals` scanned a vector of visited container pairs per container, so a nested comparison was O(n^2); the pairs live in an `EqualityVisited` set now and the comparison is linear, pinned by `vm_test`'s cyclic-equality cases. (closed).
- #11 — An array of `int`s stores bare 8-byte payloads, with the kind in the top bit of the header's `capacity` and a monotone promotion; 7564 -> 4992 KiB (-34 %) on the `arrays` row, `native_build_int_array` pins both representations. (closed).
- #12 — An abandoned arena chunk was never unmapped, so a growing container paid for every chunk it ever grew; the sweep counts live blocks per chunk and hands an empty one back (`oskel_arena_free`), 7.8 -> 6.3 MiB on the `arrays` row. (closed).

### 10. Errors and diagnostics (`src/core/errors.h`, `src/frontend/diagnostic.cpp`)

- #3 — `Warning` carries a `code` (`unused-must-use`, `deprecated`, `no-such-field`,
  `duplicate-case`, `int-overflow`), assigned where the warning is built. (closed).
- #4 — `CompileError` carries a `code` from the closed `diag::` vocabulary; the
  default is `syntax` for the parser, `semantic` for the compiler and `lex` for the
  lexer, with the actionable families named at the site. (closed).

### 11. Lexer (`src/frontend/lexer.cpp`)

- #1 — `normalizeNewlines` rewrites the whole source before lexing, so `col` counts the normalized source, not the original (`\r\n` is 2 bytes but 1 column). (not a bug).
- #3 — `readEscape` for `\uXXXX` does not handle surrogates (`\uD800` becomes invalid UTF-8). (closed).
- #4 — `readEscape` for `\xHH` did not validate the byte in UTF-8; a `\xHH` is a raw byte by design, and `docs/language.md` §2.4 says so. (decision).
- #8 — `operatorToken` did not handle `....`; the lexer now rejects the run with a message naming `...`, `..` and `..=`. (closed).

### 12. Builtins (`src/runtime/builtins.cpp`)

1. **[P3]** `random`/`seed` share one generator per process, so two programs in
   one process share state. Documented rather than changed: `docs/language.md`
   §12.5 says the generator is one engine per process and that separate streams
   need separate processes. The engine is `std::mt19937_64`, whose stream the
   standard specifies; the reduction is a stated formula in `builtins.cpp`, so
   it matches the AOT backend bit for bit.

### 12. Builtins (`src/runtime/builtins.cpp`)

- #1 — `random`/`seed` share one generator per process; documented in `docs/language.md` §12.5 rather than changed. (decision).

### 13. Ops (`src/runtime/ops.cpp`)

- #1 — Integer arithmetic wraps; the overflow warning is compile-time only. (decision).
- #2 — `binary` `StarStar` with an int base and a negative exponent falls to `std::pow` and yields a double, not an int. (closed).
- #3 — Shift counts outside 0..63 raise the same message in the VM and AOT. (closed).
- #4 — `indexGet` for a map with a missing key returns `nil` (JS-style) while Python raises; the language rule is now settled: a *map* read of a missing... (closed).
- #5 — `indexSet` for an array with `index == length` pushes (Lua-style); the rule is kept and pinned: `a[len] = v` appends, anything beyond raises... (closed).
- #6 — `memberGet` for a map with a missing non-method member returns `nil`; the AOT path matches, and so does writing through a member (`m.c = 3` adds... (closed).
- #7 — `binary` `Plus` on two arrays concatenates; done in PHASE 7c.3b (`oskel_array_concat`); the VM is the reference and the AOT path matches it. (closed).
- #8 — `lessThan` for bool (`!left && right`) is correct but subtle. (closed).

### 14. dtoa (`src/frontend/native/dtoa.cpp`)

- #1 — No NaN/Inf tests; the special path in `emitFormatDouble` is uncovered. (closed).
- #2 — No explicit subnormal tests; the `fSub` path (`(2^52 + frac52) >> (926 - be)`) is delicate. (closed).
- #3 — No stability test across invocations; if the scratch is not cleaned the second call can return garbage. (closed).
- #5 — The fixed-vs-scientific rule in `emitFormatDouble` is undocumented (`1e6 -> 1e+06`, `1e4 -> 10000`, `1e-4 -> 1e-04`). (closed).
- #6 — `emitFormatDouble` returns `-0` for `-0.0`; matches `std::to_chars`. (closed).

### 16. ELF and PE emitters (`src/frontend/native/elf.cpp`, `src/frontend/native/pe.cpp`)

- #1 — `buildStaticElf` never received `rodata` (always `{}`); either use it or drop the parameter. (closed).
- #2 — `buildStaticElf` did not set `p_memsz` for `.rodata` when its size is not a page multiple. (closed).
- #3 — `buildStaticElf` error paths (`text.empty()`, `entryOffset` out of range) throw `std::runtime_error` but had no tests. (closed).

### 17. Arena (`src/frontend/native/arena.cpp`)

- #1 — Arena allocation returns null on invalid alignment; that is the error signal by design. (decision).
- #2 — A zero-size arena allocation consumes one aligned slot so live pointers stay distinct. (decision).
- #3 — `Arena` has no `reset()` that keeps the block (`PlatformFreestanding` does); add one for symmetry. (closed).

### 18. Platform

- #1 — `PlatformPosix::lookupSymbol` on Windows did not search `kernel32.dll`, so an `extern "C"` to the Win32 API (`GetTickCount`, `Sleep`, ...) failed... (closed).
- #2 — `PlatformPosix::lookupSymbol` on POSIX relies on `dlsym(RTLD_DEFAULT)`, which needs the executable's symbols in its dynamic symbol table. (closed).
- #7 — `PlatformPosix::lookupSymbol` on Windows does not search the other DLLs the process has loaded, so a `std.internal.sdl` program linked against... (closed).
- #3 — `PlatformFreestanding::alloc` rejects a zero or non-power-of-two
  alignment instead of rounding to a wrong address; `tests/freestanding_test.cpp`
  pins both refusals and a 64-byte request. (closed).
- #4 — `Platform::open` takes the creation mode (default `0644`);
  `PlatformPosix` passes it to `::open` and maps the write bit to `_S_IWRITE`
  on Windows, and `PlatformFreestanding` passes it to `openat`. `vm_test`
  creates a `0600` file and reads the mode back. (closed).
- #5 — verified: `print`, `writeErr` and the diagnostics flush after every
  write, so a later error cannot overtake buffered output;
  `PlatformPosix::flush` forwards to the stream. (closed).
- #6 — noted at `rawSyscall`: MSVC does not accept the inline asm, so the path
  is GCC/Clang on Linux x86-64 and every other host uses the stub. (closed).
- #8 — `input()` was bare-metal only in AOT. `emitLineReader` binds `entry.read`
  on every prelude (fd 0 on POSIX and hosted Windows, `GetStdHandle` +
  `ReadFile` freestanding Windows, the keyboard bare metal), the builtin maps a
  negative read to `nil`, and `tests/build_binary.cmake` feeds
  `native_build_input.stdin` to both engines through `OSKEL_STDIN`;
  `oskel.build_binary_input` and `oskel.build_hosted_input` are the coverage.
  (closed).

### 19. Tests

12. **[P2] `repl_test.cpp` did not prove that a failed entry leaves an import
    unbound and that the module body runs once.** `testFailedEntryDoesNotPoisonSession`
    now loads a module whose top-level code increments `runs`, fails the entry
    that imports it, then imports it again: the failed entry runs no body, the
    second import runs it exactly once and a third import does not run it
    again. (closed).

13. **[P2] `elf_test.cpp` had no coverage for non-empty `rodata`, a non-zero
    `entryOffset` or the emitter's error paths.** It now checks the second
    read-only `PT_LOAD` (`0x600000`, page-aligned after `.text`, bytes
    preserved), an `e_entry` of `0x401002` for `entryOffset = 2`, and the
    `text section is empty` / `entry offset out of range` exceptions. The test
    is registered as `elf_test` and green on every runner. (closed).

- #1 — Widen the curated AOT parity list. A sweep of the 108 `tests/*.oskl` scripts no CMake target named found 96 that already agreed with the VM and three that did not (`44_range_length`: `len(range)` overflowed where `.length` saturated; `58_classes` and `61_class_field_typo`: the class-field error was a fixed "class instance has no such field"). All three are fixed, and all 96 are registered through `oskel_aot_parity_fixtures` in `CMakeLists.txt`, which is what makes the sweep a gate instead of an exercise. The thirteen scripts that stay unregistered, and why: `29_extern_c`, `31_ffi_struct`, `32_ffi_callback`, `33_extern_single`, `53_ffi_variadic`, `54_extern_float_args` and `114_ffi_win32` are freestanding `extern "C"` programs (their hosted counterparts are `native_build_extern_*`, and `oskel.build_extern_error` pins the refusal); `134_net_async` and `133_http_client_roundtrip` import modules that need a hosted binary, and `87_std_thread` does too; `import_short_name_conflict` is a compile-error fixture with no program to run; `std_test_failure` exits 1 on purpose (it drives the framework's failure path); and `23_pcall` reads a never-assigned global, which the AOT backend rejects at compile time instead of raising at run time, so `pcall` cannot catch it -- a deliberate static check, documented in `DEVELOPMENT.md`. `73_async_event_loop` is registered now that Windows waits on real descriptors.
  `export_fn` is unregistered too: the AOT backend has no C entry point for it
  yet, and `oskel.build_rejects_export_fn` pins that refusal instead. (closed).
- #2 — Add an AOT test that `try`/`catch` catches an error, `pcall` recovers, `error()` works and structural equality matches the VM. (closed).
- #4 — Add `map`/`filter`/`reduce` tests with a VM closure callback. (closed).
- #5 — Add an `ITER`-over-a-non-iterable test. (closed).
- #6 — Add dtoa NaN/Inf, explicit subnormal and cross-invocation stability tests. (closed).
- #7 — Add an `OSKEL_GC_STRESS` test run. (closed).
- #8 — Add `lower_test.cpp` cases for `RETURN` in the root chunk and for a `JMP` to exactly `size`. (closed).
- #9 — Add `vm_test.cpp` cases for `GETUPVAL`/`SETUPVAL` with a null cell, `runFrames` with `fail()` outside `call()`, and `RETURN` in the root chunk. (closed).
- #10 — Add `compiler_test.cpp` cases for a `Point` alias plus a `struct Point`, `try` inside a block with a `defer`, and `catch` with a fallback block... (closed).
- #11 — Add `module_test.cpp` cases for two `extern "C"` of the same name in different modules and for `import` with `from` as a user variable. (closed).
- #12 — `repl_test` proves a failed entry leaves an import unbound and the module body runs once across two imports. (closed).
- #13 — `elf_test` covers non-empty `rodata`, a non-zero `entryOffset` and the emitter error paths. (closed).
- #15 — Add `codegen_test.cpp` coverage for `callRel`, `emitBytes`, `ucomisd`, all-register `push`/`pop` and the x87 ops. The byte-exact halves already existed (`test_callrel_bytes`, `test_emitbytes_bytes`, `test_ucomisd_bytes`, `test_push_pop_all_registers`, `test_x87`); what was missing is execution, and the three added cases run the emitted code: `ucomisd` + `setp` reports a NaN through PF and clears it for an ordered value and for negative zero, `push`/`pop` of `rbx`, `rdi`, `rsi` and `r12`-`r15` writes and restores every saved register (127, and an unbalanced stack would fault on the `ret`), and the `%` body for doubles -- `fld`/`fprem`/`fnstsw ax`/`test ah, 4`/`jne` -- is compared against `std::fmod` over one reduction, an exact multiple, a negative dividend, pairs that need several `fprem`s and a 1e300 dividend. The last one is what pins `finalize()`: emitting without it leaves the backward `jcc` unpatched, so the loop runs once and returns the partial remainder. (closed).
- #16 — Remove the debug `printf`s from the C++ test binaries. `testRegisterCount` (`vm_test.cpp`) and `testLeftAssociativePrecedence` (`compiler_test.cpp`) had already lost theirs; the one left was `pe_test.cpp`'s `check()`, which printed `ok: <name>` for every passing assertion. It now prints only the failure, so a green run says nothing beyond the skip line and `all pe tests passed`, and a failure still names the check it broke. (closed).
- #18 — Add `pe_test.cpp` error-path tests. (closed).
- #19 — `native_build_blocking_collections` hung once under `ctest --parallel 6`
  with the VM parked at 0:00 CPU, and it did not reproduce (three runs alone and
  six concurrently, then 5 000 runs over the VM with and without the JIT, as a
  hosted image and pinned to one CPU, all clean). The targeted stress fixture
  the item asked for found the defect one layer up: `Condition.broadcast` lost
  a wake-up once a waiter had woken and parked again before the rest consumed
  their tokens. The queue was a single `Channel` shared by every waiter, so a
  broadcast posted `_waiters` generation tokens and the first waiter to wake and
  find its predicate false could take a token meant for another; the generation
  then made it *drop* that token, and the waiter it belonged to stayed parked
  with its predicate true. `tests/stress_thread_wakeup.oskl` reproduces it
  deterministically (`broadcastAll`: four waiters, 100 rounds, every waiter
  parked before each broadcast and awake before the next) and hangs the old
  implementation in under a second. A waiter is now woken through its own
  mailbox -- one unbounded `Channel` per thread, shared by every condition -- so
  `signal`/`broadcast` post to the thread they picked and nobody consumes
  another waiter's token; a token nobody took wakes the next `wait` spuriously,
  which the predicate loop absorbs. `native_build_thread_sync.oskl` grew the
  same shape for the hosted image (four waiters, 50 rounds, VM and image
  byte-identical), and the three thread fixtures carry `TIMEOUT 60` so a
  regression fails in a minute instead of sitting on the 1500-second cap.
  (closed).

### 20. Tooling and project


74. **[P1] A `WebView` embeds a real page on every platform the window ships
    for.** All three engines are in `bindings/webview/webview_shim.c`, behind
    the one contract `std/internal/webview.oskl` drives from `ui.webviews` once
    per frame, and `std.ui` and the display list are unchanged by any of them:
    - **Linux**: WebKitGTK 4.1 through `dlopen` (GTK3 + WebKitGTK), a
      `GtkWindow` positioned over the SDL window's X11 id, cropped by a
      `GtkScrolledWindow` adjustment.
    - **Windows**: WebView2, reached through the Evergreen runtime's loader
      (`LoadLibraryW("WebView2Loader.dll")`, then the version directory the
      runtime's own client key names) and driven through COM with the four
      interfaces the engine needs declared locally -- the bridge is built
      without the SDK. The controller is a child of the SDL window's `HWND`,
      `put_Bounds` lays the page out in the widget's box and a window region on
      the controller's own window crops it. Creation is asynchronous, so the
      environment and controller calls are waited on by pumping the message
      loop the runtime needs anyway.
    - **macOS**: `WKWebView` in an `NSView` container added to the window's
      `contentView`, every message an `objc_msgSend` cast to the signature it
      declares -- the bridge is C and links neither AppKit nor WebKit. The
      container clips, so the crop is the container's frame; the page zoom is
      `setPageZoom:` where the OS has it.

    Every backend is DPI-correct through one call the window loop makes once a
    frame (`oskel_webview_window`: origin, client size and pixel ratio), because
    `oskel_webview_place` already carries the eight register-sized values the
    FFI accepts. `oskel_webview_test`'s recording sink and
    `native_build_webview` pin the reconciliation, and
    `oskel.build_hosted_webview_window` is the toolkit half on all three
    platforms: a real window, a real embedding, the VM and the hosted image
    printing the same facts, and a machine with no display or no toolkit
    printing the same "engine 0" the VM does. The three refusals
    (freestanding, WebAssembly and `--linker own`) are unchanged.

    The engines were written from the published headers rather than by
    guesswork -- the COM vtable order from `WebView2.h` (SDK 1.0.622) and the
    selectors from WebKit's documentation -- and both branches are compiled on
    every host with a cross toolchain as part of the same change, which is all
    that can be checked without a Windows or macOS machine. Runtime evidence
    there comes from the CI matrix: `windows-latest` has the Evergreen runtime
    preinstalled and `macos-15-intel` has WebKit in the system, so
    `oskel.build_hosted_webview_window` runs the real code path on both.
    (closed).

- #55 — Every `tools/*.py` development script is Oskel; `std.os.process`
  gained `spawnProcess`/`spawnArgs`, `isAlive`, `wait` and `terminate`, and
  `tools/capture_browser_screenshot` is an `oskelp` project over
  `std.http.server` and `std.fs.readBytes`. (closed).
- #21 — The §6 design diaries moved to `docs/phase14-arena-design.md` and `docs/phase10-library-design.md`; §6 keeps atomic items, and every essay opens with an **Atomic follow-ups** list. (closed).
- #20 — `oskelp build` has no `--release`/`--debug`; the one profile is
  documented in `docs/oskelp.md` (**Build profiles**) and in `oskelp --help`,
  and pinned by `tests/run_oskelp_case.cmake`. (closed).

- #22 — `oskel-lsp` implements the editor surface the item listed (lifecycle,
  incremental sync, diagnostics, formatting, completion, signature help,
  hover, definition, rename, references, highlights, symbols, folding,
  `workspace/symbol`) in both servers, pinned by `tests/lsp_session.py`;
  the C++ server stays the arm64 fallback by design. (closed).
- #16 — `oskelint` carries the three rules, the `[lint]` config and `--fix`,
  the corpus is clean and `oskelint.clean_tree` keeps it that way; `@MustUse`
  stays a compiler warning. (closed).
- #8 — `docs/tutorial-ui.md` walks `examples/ui/hello.oskl` from an empty
  file to a clickable window, and `oskel.check_ui_examples` compiles every
  `examples/ui/*.oskl` on every platform. (closed).
- #18 — `oskel -c --json` prints `{ok, file, diagnostics:[{file, line, column,
  severity, code, message}]}`; the VS Code extension consumes it and sets
  `Diagnostic.code`. (closed).
- #32 — `oskel fmt` walks a directory, never aborts on a read error, and the
  corpus is reformatted; `oskel.fmt_corpus` gates it on every platform. (closed).
- #23 — `oskel_frontend_check` now carries the file name and the diagnostic
  `code` (`{ok, file, diagnostics:[{file, severity, line, col, code, message}]}`),
  and both LSP servers (`tools/lsp/src/oskel_lsp`'s `_diagnostic` and the C++
  `tools/oskel_lsp_main.cpp`) set `Diagnostic.code`, so an editor on the
  language server and one on `oskel -c --json` agree. (closed).
- #1 — Add `clang-format` with a committed config and a check in CI. (closed).
- #3 — `Env` was deleted; the VM keeps locals in reference-counted `Cell`s. (closed).
- #4 — The JIT stays on by default in the development engine and is never in `oskelc` or `oskel build`. (decision).
- #5 — `CHANGELOG.md` exists and follows Keep a Changelog; keep it updated before each tag (see `docs/RELEASING.md`). (closed).
- #6 — Add `CONTRIBUTING.md` (the rules now live only in `DEVELOPMENT.md`/`AGENTS.md`). (closed).
- #7 — Add an `oskel.toml` for native dependencies. (closed).
- #10 — `dlopen`, `dlsym` and `cfn` landed as builtins: a shared library is
  opened at run time, a symbol is resolved in it, and `cfn(address, signature)`
  binds the address as an ordinary function value. The signature is the C
  prototype the compiler reads from a declaration (`"double(double,double)"`,
  with `...`, `"(int)"` for a `void` return and `"int(void)"` for no
  parameters), so it goes through `validateSignature` and the same marshalling
  thunks a declared symbol does; `dlopen(nil)` is C's `dlopen(NULL)`, the
  running process. A failure raises with the loader's own message, so `pcall`
  can recover. `oskel build` rejects the three names on every target: a native
  image has no loader, and its C symbols are link-time relocations.
  `tests/90_dyn_ffi.oskl` covers the calls and the rejections.
- #11 — `oskelp`: the local registry (`$OSKEL_REGISTRY`) landed with semver requirements (exact, `^`, `~`, comparators, wildcards and a conjunction), so a... (closed).
- #12 — `oskelp`: `add`, `remove`, `publish`, `update` and `outdated` landed. (closed).
- #14 — `oskelp`: multi-member workspaces landed. (closed).
- #15 — `oskelp`: the built-in `@Test` attribute landed; `oskelp test` discovers the marked functions through `oskelc --list-tests` and runs each in its own process, while a file without `@Test` keeps the whole-program contract. (closed).
- #17 — `oskelp test <filter>` landed: a case-sensitive substring selects tests by file path or `@Test` name, the summary counts the filtered-out tests, a no-match filter succeeds, and `--native` follows the same selection. (closed).
- #52 — `oskelp bench [<filter>]` landed: the ordinary programs under `benches/` are timed over `--iterations` runs, the filter selects by path, `--native` times the compiled binary, a failure exits `101`, and the workspace root covers every member. There is no `@Bench` annotation and no compiler change. (closed).
- #51 — An unknown type name names what the import pre-scan probed
  (`this file imports: mod.Dog`), and the three module probes keep the
  `CompileError` they used to swallow, so a type a *broken* module should have
  declared is reported with that module's own file, line and reason instead of
  `unknown type name`. `tests/run_import_diagnostic_case.cmake` pins both
  messages and the import that works. `installModuleProbes` installs the probes
  and their failure log in one call. (closed).
- #30 — `oskelp metadata` landed: a stable JSON view of the workspace root, target directory, packages, `bin`/`test`/`bench` targets and resolved graph. `--no-deps` reads only manifests, `--package` narrows to one member and its closure, `--format-version` accepts `1`, and the full form refreshes `oskel.lock` without materialising `.oskel/deps`. (closed).
- #31 — **macOS x86-64**: a hosted image that starts and joins threads dies
  with `SIGBUS` *after* printing its whole, correct output, so
  `oskel.build_hosted_thread_mutex`, `_channel`, `_sync`, `_pcall` and
  `oskel.build_hosted_sqlite` fail on `macos-15-intel` while every one of them
  passes on Linux. The crash is at process exit: the last line the fixture
  prints is present, `pthread_join` has returned, and nothing of the program is
  left to run. The same set is red on `develop` (PR #662's macOS job failed on
  it, 13 tests red, before the branch that found it existed), so it is not a
  regression from the loader work. Ruled out locally on Linux: valgrind reports
  no invalid access, and the binary still passes with `ulimit -s 512`, so a
  shallow worker stack is not it. Next step needs a macOS host: run
  `tests/native_build_thread_mutex.oskl` as a hosted image under `lldb` and
  read the faulting frame, which the CI log cannot show. `build_hosted_thread`
  (start/join only, no primitive to create or destroy) passes, so the search
  starts at what the failing fixtures do on top of it.
- #53 — **Windows**: `cxxbind.skia` failed `measureText` (the assertion read 0)
  while drawing worked, the signature of a null platform font manager:
  `SkFontMgr_New_DirectWrite()` returned nothing, `SkTypeface::MakeEmpty()`
  took over and every advance read 0. The vcpkg port is built with its `core`
  feature, which drops the port's defaults, so the DirectWrite manager can be
  absent even though COM is initialized. The shim now falls back to
  `SkFontMgr_New_GDI()` (compiled on every Windows target) when DirectWrite
  returns null, and the fixture names the advance it measured. Linux and macOS
  measure text correctly. (closed).

- #48 — The Oskel `oskelp` matches the reference on the command line and on the
  manifest surface. `arguments.parse` takes the valued options and the flags a
  command declares and rejects anything else with
  `oskelp <command>: unknown option '<arg>'` and exit 64 (`outdated` keeps
  "unexpected argument", as its reference does). The manifest loader collects
  the reference's warnings (`[package] unknown key`, `dependency '<n>' unknown
  key`, `unknown section`) and `workspace.reportWarnings` prints them from the
  same commands (not `tree` or `clean`); `authors` is validated and kept; a
  package or dependency name must be an Oskel identifier; `entry` defaults to
  `src/<name>/main.oskl`; a path dependency's `version` is validated and
  compared; a dependency is loaded from `<dir>/oskel.toml` exactly, with its
  `dependency '<n>':` prefix, name check and version check; and a missing
  manifest reports `cannot read '<file>'`. A dependency whose `src/<name>/` is
  missing reports `cannot read '<dir>': No such file or directory` and exit 1
  (a path that exists but is not a directory keeps the package-shaped message
  and exit 1). The rest of the command line matches too: a valued option with
  no value is `oskelp: option '--target' needs an argument`, a positional
  argument a command does not take is an unexpected argument, a second name or
  filter is rejected, `--` is an unknown option to the hand-written commands, an
  unexpected argument to the project ones and forwarded by `run`, and `-h`
  prints the help and stops (the reference's project commands printed it and
  then ran the command, which they no longer do). `--name=value` is accepted
  here and rejected by the reference, which spells only `--name value`: a
  deliberate superset. `oskelp.oskl_suite` and `oskelp.end_to_end` replay one
  fixture per message.
- #50 — The backlog's item numbers collided between the active list and the
  closed index (`§6` 27, 28, 42, 43, 50, 51 and `§20` 19, plus two closed `§20`
  18s and 32s), so a `§N #M` reference was ambiguous. The closed side moved to
  §6 57-63 and §20 51-53, every reference meaning a closed item was repointed,
  `CHANGELOG.md` was left as history, and `tools/backlog_numbers.py` now fails
  the suite on a collision, a repeated number or a dangling reference. (closed).
- #49 — The C++ `oskelp` reference implementation was deleted. The Oskel
  program in `tools/oskelp` is now the only implementation: `oskelp` is a
  launcher that runs it on the VM, the installed package ships the source under
  `share/oskelp/src`, and `oskelp.oskl_suite`, `oskelp.oskl_native` and
  `oskelp.end_to_end` replace `oskelp.oskl_parity` and `tests/oskelp_test.cpp`.
- #57 — `oskelc -c` refused every `asm fn` body the assembler would reject
  before writing an image, and `oskelv` keeps the check for an image from
  elsewhere; 22 deliberately-invalid fixtures had been writing images that
  failed their own build. (closed).

### Documentation

These were spec/compiler contradictions rather than numbered backlog items, so
they have no `§N #M` reference; they are recorded here so the close is
traceable.

- `docs/language.md` §4.3 assigned `2` to a `let` binding, which the compiler
  rejects (`cannot assign to immutable variable 'x'`), and §4.5's union example
  used `try` at the top level, where it is also rejected. Both examples now use
  `var` and a function body, and §4.5 states that a union is not narrowed
  (superseded: unions narrow along an `if` now; see §4.5).
- `DEVELOPMENT.md` PHASE 6.8 said two instances compare unequal; the
  implemented rule (and `docs/language.md` §3.2) is structural over the declared
  fields, with the class name in the identity. The development note is corrected
  and the decision is recorded there.

79. **[P3] `compiler/` still carried the old two-space indentation.** The
    formatter's canonical width became four spaces per brace level (PR #1609),
    and the corpus `oskel.fmt_corpus` owns (`std`, `examples`, `tools`,
    `benchmarks`) was reformatted with it -- but `compiler/`, the self-hosted
    front end, was outside that gate and stayed at two spaces, so
    `oskel-fmt --check compiler` failed on the whole package and a contributor
    who ran the formatter there got an unrelated diff. It was left out of that
    change because `compiler/src/oskelc/ast.oskl` and `parser.oskl` were being
    rewritten by an open pull request, and reformatting them underneath it would
    have turned it `dirty`. That pull request landed, and this one reformats the
    nine files of the package, adds `compiler` to the `oskel.fmt_corpus`
    command and checks `oskel-fmt --check compiler` in the same change. The diff
    is whitespace only (`git diff -w` is empty) and the two differential gates
    over the package -- `selfhost_lexer_parity` and `selfhost_ast_parity` --
    compare both parsers over the reformatted corpus, so a width change cannot
    hide a divergence. (closed).
