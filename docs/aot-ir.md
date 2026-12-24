# The AOT intermediate representation

Status: design record, no code yet. This document is the artifact the
`AGENTS.md` checklist asks for before a feature is written: it fixes what the
IR is, what it is allowed to assume, and how it is inspected. It amends nothing
until phase 1 starts.

## 1. The decision in one page

The backend gets **its own** SSA IR. It is internal, it is never serialized,
and no external compiler or library takes part in it.

| Option | What it means | What it buys | What it costs |
|---|---|---|---|
| **Today** | Eleven ad-hoc passes over bytecode, each with its own opcode whitelist and its own analysis | Nothing to port | Every new optimization re-derives liveness, types and effects; the invariants live in prose |
| **Own IR** (chosen) | `Module -> Function -> BasicBlock -> Instruction`, SSA values, `phi`, explicit `box`/`unbox`, a verifier. The emitters stay ours. | The optimizations of §12; one pipeline for x86-64, arm64 and WASM; a mis-compile becomes a verifier error instead of a wrong image | Porting the eleven passes, one at a time, with the parity suite as the gate |

**LLVM is not a dependency and never becomes one.** `DEVELOPMENT.md` §5.1/§6
already evaluated and rejected LLVM and AsmJit as external code generators, and
nothing here reopens that: a `clang`/`llc` step on the build path would break
the zero-dependency rule, byte-for-byte determinism (the output would be pinned
to a compiler version), the own linker of PHASE 10 and the freestanding image
that needs no toolchain. The IR uses the conventional SSA vocabulary -- blocks,
values, `phi` -- because that is what the passes of §12 are written against; it
is a naming convention every SSA compiler shares, not a dependency on one.

`oskelc --emit-ir` dumps **this** IR as text (§14). It is a debugging and
testing aid, like `--dump-liveness` and `--dump-register-plan`: it is read by a
human and by the suite, never fed to another compiler, and it has no stability
contract beyond the version that printed it.

## 2. Why an IR at all

The backend already contains a partial SSA written by hand over bytecode:
`RegisterPlan` (one interval per definition, because "a virtual register is not
a value"), `slotTypes` (a dataflow lattice per program point), `PromotedLoop`
(local renaming for one straight-line shape), and a dozen whole-proto scans
that each carry their own opcode whitelist. Three consequences are recorded in
`docs/BACKLOG.md` §6:

* compare-branch fusion was implemented and **reverted** because it "needs the
  JIT's real liveness", and a merge point "needs phis";
* a single promoted value does not pay: "the register file has to be assigned
  for the whole proto";
* a `slot -> type` map is wrong because "a slot is reused by sibling scopes".

Those are SSA problems expressed in bytecode terms. The same structure is also
why every slice in `AGENTS.md` ends with "three traps, each a mis-compile
first": the invariants live in prose instead of in a representation a verifier
can check.

The IR does not replace the bytecode. `Bytecode` remains the VM's contract, the
`.oskc` format and the parity reference. The IR is a backend-private stage
between `Bytecode` and the emitters, and the VM never sees it.

## 3. Shape

```
Module      one program: the root proto and every reachable child proto
  Function  one Bytecode proto (name, params, blocks, source path)
    Block   a list of Instructions, ended by exactly one Terminator
      Value an SSA result: id, type, defining instruction
```

The vocabulary is the conventional one for SSA -- `Function`, `BasicBlock`,
`Value`, `phi` -- because it is the shape every compiler engineer already knows
and because it is the one the passes of §12 are written against.

Two properties are Oskel's own and a pass must never drop them:

* **Every instruction carries effect flags** (`mayRaise`, `allocates`,
  `writesMemory`, `readsGlobals`) and an ordering rule (§7). A runtime error is
  observable through `pcall`, so the order of two effectful instructions is
  part of the semantics, not an implementation detail.
* **Every instruction carries a source position** when it may raise (§8). The
  image prints `FILE:LINE:COL` from the program's own bytes; there is no debug
  information to recover it from later.

## 4. Types

The type of a *value*, not of a slot. This is the item that closes BACKLOG §6
item 42(a): a slot reused by sibling scopes no longer needs a per-point table
because each definition is its own value.

| IR type | Representation in the image | Notes |
|---|---|---|
| `nil`, `bool`, `int` | `i64` payload | `int` wraps, as the VM's `uint64_t` arithmetic does |
| `float` | `f64` holding a binary32-rounded value | `float` is binary32 widened, as in all three engines |
| `double` | `f64` | |
| `str`, `array`, `map`, `fn`, `range`, `error` | `ptr` into the arena | immutable strings; insertion-ordered maps |
| `ptr`, `cstring` | `ptr` | an `AotPtr` handle, not a raw address |
| `dyn` | `AotValue` = `{i64 tag, i64 payload}` | the boxed baseline |
| `void` | none | terminators and calls that answer nothing |

`Unknown` is not a type: it is `dyn`. The rule the repo already states for
annotations applies to the IR: **an absent annotation is unknown, never `any`**,
and `dyn` is the explicit spelling. A pass may narrow `dyn` to a concrete type
only by proving it from the IR (a `const`, a proven `arith`, a dominated
`unbox`), never by trusting `TypeDesc`.

## 5. Instructions

One instruction per bytecode operation, on values instead of slots.

| IR instruction | Comes from | Effect |
|---|---|---|
| `const` | `LOADK` | pure |
| `arith(op, lhs, rhs)` | `ADD`–`POW` | pure when both operands are `int`/`double`; otherwise calls a helper and may raise |
| `unop(op, v)` | `UNOP` | pure |
| `cmp(op, lhs, rhs)` | `EQ`–`GTE` | pure; NaN rules explicit, as `ucomisd` + parity |
| `bitop(op, lhs, rhs)` | `BAND`–`SHR` | pure, `int` only; a shift count outside `0..63` is the VM's error |
| `br`, `condbr`, `ret` | `JMP`, `JMP_IF_*`, `RETURN` | terminator; a `condbr` may carry a fused comparison (§12.8), and then its two operands are the comparison's |
| `phi` | a merge point | pure |
| `global.get`, `global.set` | `GETGLOBAL`, `SETGLOBAL` | reads/writes globals; `set` is ordered against a call |
| `cell.new`, `cell.get`, `cell.set` | `DECLLOCAL`, `GETLOCAL`, `SETLOCAL` | only for a local a closure captures (§9) |
| `call`, `call.direct` | `CALL` | may raise; `call.direct` carries the callee and its signature |
| `closure` | `CLOSURE` | allocates |
| `upval.get`, `upval.set` | `GETUPVAL`, `SETUPVAL` | reads/writes a cell |
| `table.new`, `index.get`, `index.set`, `member.get`, `member.set` | `NEWTABLE`, `GETTABLE`, `SETTABLE` | allocate/raise; a constant member name is folded into the instruction |
| `in`, `iter` | `IN`, `ITER` | may raise |
| `arena.mark`, `arena.release` | `ARENA_MARK`, `ARENA_RELEASE` | memory hint (§10) |
| `box`, `unbox` | — | pure; `unbox` requires a proof (§11) |

A `MOVE` does not survive: it becomes a copy the allocator coalesces, or nothing
at all. `DECLLOCAL`/`GETLOCAL`/`SETLOCAL` survive as `cell.*` only when the
local is captured (`capturedLocalSlots` already answers that question); every
other local becomes SSA values, which is the `mem2reg` step of §12.

## 6. Values, not registers

A `Bytecode` register is a slot the compiler reuses; the IR ends with values.
The lift itself is *memory SSA* -- one address value per register and per local
cell, and the traffic through it is an explicit `load`/`store` -- because that
is the form the promotion can be checked against: `mem2reg` (§12) proves which
slots are single-definition and dominated, and only then does the slot
disappear. Building the promotion into the lift would hide the reuse the
analysis exists to prove, and a wrong promotion would be indistinguishable from
a wrong lift.

Once promoted (§12.1), the frame's 16-byte register file stops being the model
and becomes one possible allocation: a value the allocator cannot colour keeps a
slot, exactly as `RegisterPlan` does today, and a value it can colour lives in a
machine register or an XMM register. `oskelc --emit-ir` prints the memory form
and `--emit-ir --promote` the promoted one, so the two are diffable.

### Unreachable blocks

The compiler emits a dead epilogue after a `return` (`const.nil; store; load;
ret`) that no edge reaches, so a function's block list routinely holds a block
the CFG cannot enter. The verifier does not reject it: an unreachable block has
no `idom`, every definition dominates it vacuously, and the pass that allocates
**drops** it before it does anything else. Tightening the dominance rule here
was tried and rejects 433 of the corpus's 538 files -- the rule is not the
place to catch a dead block.

## 7. Effects and ordering

A runtime error is a value the program can observe through `pcall`, and its
text and position are compared byte for byte by the fixtures. The IR therefore
makes the order of effectful instructions part of its semantics:

1. An instruction with `mayRaise` is never moved across another one with
   `mayRaise`, across an `allocates`, or across an `arena.release`.
2. `global.set` is never moved across a `call` that reads globals unless the
   call is in the proven-pure set (`kPureBuiltins`, already the rule for the
   frame rewind).
3. `arena.release` is a barrier in both directions: a value allocated before it
   cannot be read after it, and a value allocated after it cannot be released
   by it.
4. `iter` writes the done flag and the paired value; it is ordered like a call.

The verifier enforces all four (§11). An optimization that would reorder two of
these instructions is not an optimization; the constraint is what keeps
`native_build_runtime_error_messages.oskl`, the arena fixtures and the `pcall`
fixtures meaningful.

## 8. Source positions

Each instruction that may raise carries `(line, col)`. The emitter publishes
them exactly as today: deduplicated per change, and **always republished at a
jump target**, because a fall-through path can skip the store. `--no-source-positions`
still drops the stores, the path, the text and the trace, and the image stays
byte for byte what it was.

## 9. Captured locals, cells and closures

A local a closure captures is shared by reference, so it stays a slot in
memory: the lift gives it a `local.addr` value and the traffic through it stays
an explicit `load`/`store`, which is what `promote` (§12.1) leaves alone because
`Function::capturedLocals` names it. Every other local is promoted to SSA. An
async body boxes its locals in a one-element array, which is one more reason the
cell is not promoted: the closure holds the array, not the value. The suspension
point is an effect barrier.

## 10. The arena

`arena.mark` answers an opaque token, `arena.release` takes one. Allocation is
a side effect; the chunk-growth rule (`oskel_arena_grow`, the footer at
`kAotArenaEnd`, the "mark outside the current chunk restarts it from its base"
fallback) is the emitter's, unchanged. The IR must not introduce a rewind the
current backend would not emit: `arenaLoopIsEligible`'s three rules (plain
scalar variable only, no allocation-free loop pair, release after the
`continue` target) become the pass that inserts the pair.

## 11. The verifier

The verifier is the deliverable that turns "a mis-compiled binary is worse than
a slow one" from discipline into a build error. It checks:

1. Single definition per value; every use dominated by its definition, or a
   `phi` operand that corresponds to its predecessor edge.
2. Every block ends in exactly one terminator; every terminator's successors
   exist; a `phi` has one operand per predecessor, all of the same type.
3. Type consistency: `arith`/`bitop`/`cmp` operands agree with the instruction's
   declared types; `unbox` requires the source's proven type; `member.get` with
   a constant name requires a receiver type that can carry members, or `dyn`.
4. The ordering rules of §7.
5. A captured local is a cell; no `cell.*` names a missing cell.
6. Every instruction that may raise carries a position.
7. A function's `ret` type matches every `ret`.

A failure is a `LoweringError` (exit 65) naming the value, the block and the
instruction, never an image.

## 12. Passes

In order; each one lands with its own fixtures, and none is allowed to change
observable behaviour.

| Pass | Replaces today | Notes |
|---|---|---|
| `mem2reg` | `slotTypes` for locals | **done** (§12.1): every slot nothing outside the function can observe becomes a value, with `phi` where the value depends on the path |
| constant folding + copy propagation + DCE | `foldedConstants`, `keepsCarryPair` | **done** (§12.2), in the emitter's pipeline |
| compare-branch fusion | reverted attempt | **done** (§12.8): a `Cmp` whose only reader is the branch right after it becomes one `condbr <op> a, b`, and the emitter takes the branch on the comparison's own flags -- `arith` 48.2 -> 25.0 ms |
| constant operands | `foldedConstants` | **done** (§12.9): a `ConstInt` operand is an immediate, and the emitter takes the tag out of a proven body whose destination is a register (§12.10) |
| whole-function register allocation | `RegisterPlan`, `PromotedLoop`, `planValueRegisters` | **started** (§12.6): the block half -- a proven `int`/`bool` in one caller-saved register while its block emits no call, which is `arith` 95.9 -> 55.9 ms; a whole-function allocator still needs the `Home` seam and spilling, and §12.5's two-slot homes stay parked |
| LICM | — | **started** (§12.3): the operand-free half -- a constant or a global read moves into the loop's preheader (`arith` 132.8 -> 98.0 ms). An invariant *computation*, a member read and a tag check need the operands hoisted first, so they are the next round |
| tag-check elimination | `provenInt` per operand pair | **done** for `int` (§12.4): an operand pair the proof types reaches the inline body without its tag compares |
| unboxed `double` parameters | `provenScalarParams` | **done**: the scalar entry carries a `double` as its bit pattern, and `refineTypes` proves `Int` and `Double` -- the `int` fixed point first, then a `double` one for what it left `Dyn`, so the two cannot disagree. The parameter proof is applied *before* it, so a recursive call and a call with an arithmetic argument (`f(a * b)`, `fib(n - 1)`) reach the scalar entry |
| promotion-slot homes | `PromotedLoop`'s register file | `planSlotHomes` answers which two slots could live in `rbx`/`r12`; the emitter does not use it yet -- measured, it loses once §12.3 hoists (§12.5) |
| concat chain formation | `concatChains` | one `oskel_concat_parts` allocation |
| arena loop scopes | `arenaLoopIsEligible` | same three rules |
| unboxed scalar locals, then params/returns | PHASE 14.5 scalar entry | `int`/`double` in a GPR/XMM |
| typed instance layout | — | needs the type system (BACKLOG §6 item 42), separate |

The allocator's pool is the constraint nobody should discover late: SysV leaves
`rbx` and `r12` free today (`rbp` is the frame pointer, `r13`/`r14` the arena
cursor and end, `r15` the globals). Unboxed locals run out of registers quickly,
so the design must choose between a frame-pointer-free layout and spilling to
the 16-byte slot, and it must say which.

### 12.1 `mem2reg` (`promote`)

The promotion is the classic Cytron construction over the dominance frontier,
and it is the pass that proves what the lift deliberately left open.

**What is promoted.** A slot is promoted when it has at least one store, and
-- for a local -- no child proto captures it (`Function::capturedLocals`, read
from the children's upvalue tables at lift time). A captured local is a cell the
closure holds: promoting it would leave the closure reading storage nothing
writes. A register slot is never captured -- the VM hands a callee its
arguments, not its register file -- so every register the function writes is
promoted, which is where most of the traffic is. A parameter register counts as
stored even when the body never writes it, because the caller did, and it
becomes `Param(i)`.

**Where a phi goes.** The iterated dominance frontier of the slot's defs. Phis
are created in slot order and inserted at the top of their block, so a block's
phi run is deterministic; `verify` enforces that no phi follows a non-phi, and
that a phi carries one operand per predecessor, each one available at the *end*
of the predecessor it came from (a weaker "dominates this block" test accepts a
value from the wrong edge).

**The value before the first store.** The VM zeroes a frame, so a slot nothing
has stored yet holds `nil` -- `DECLLOCAL` stores nil too. A load no store
reaches, and an edge a phi reads that no store reaches, therefore get a
`ConstNil` at the top of the entry block rather than keeping the slot. That is a
must-analysis ("definitely assigned at entry", "definitely assigned at exit"),
not a guess: the constant exists only for a slot that needs it, which keeps the
dump of a straight-line function down to its real instructions.

**Unreachable blocks go first.** The compiler emits a dead epilogue after a
`return`, and a load there would lose the slot the pass takes away. `promote`
drops every block no edge from the entry reaches (`dropUnreachableBlocks`), which
is also what makes the dump readable; nothing in such a block can execute.

**What the pass leaves behind.** `compactValues` renumbers the value table so a
removed instruction's value is gone rather than dangling, and `reindex` rebuilds
every definition site. A function comes out verifiable, and the dump says
`; form: promoted ssa` so a reader knows which half of the pipeline it is
looking at.

`fn add(a: int, b: int): int { return a + b; }` is the smallest witness: four
slots, fifteen instructions, two blocks in memory SSA, and `param 0; param 1;
bin add; ret` in one block after the promotion.

### 12.2 Folding, copy propagation and dead code (`optimize`)

The first clean-up pass, and the one whose rules are the runtime's own: nothing
here may turn a runtime error into a value or a value into a different one.

**What folds.** `Bin` over two `ConstInt` for `+`, `-`, `*`, `&`, `|`, `^` and
the two divisions, with the *wrapping* arithmetic the VM uses (`ops::binary`
goes through `uint64_t`, so the fold computes the same bits). `Div`/`Mod` fold
only when the divisor is non-zero and the pair is not `INT64_MIN / -1`: those
two cases are the runtime's guard and its error, and a fold would replace an
error `pcall` can observe with a constant. `Pow` stays (a floating operation) and
so do `Shl`/`Shr` (the count's semantics belong to the helper).

`Cmp` folds on two `ConstInt` for all six operators, and `Eq`/`Ne` additionally
on a bool pair, a nil pair, a string pair (compared by content, as the VM does)
and a double pair. `Un` folds `-` on an int and a double (a sign flip is exact),
`~` on an int, and `!` on every constant kind: only `false` and `nil` are falsy
(`Value::truthy`), so `!` of any other constant is `false` without asking the
runtime.

**What a copy becomes.** A `Move` is replaced by the value it copies, through the
operand lists (phi operands included) and removed. The chain is acyclic because
SSA defines a value before the move that reads it, but the walk is bounded so a
malformed module cannot loop. This is where most of the pass's effect is: a
member or index write leaves the compiler's result register holding the assigned
value, and every one of those is a `Move`.

**What may disappear.** An instruction is dropped only when nothing reads its
results, it carries `mayRaise == false`, and its op is on a short pure list: a
constant, a `Move`, a `Cmp`, a `Un` or a `Phi`. The list is deliberately not
"everything without a result": a string concatenation allocates in the arena, a
`Call` runs the program, and dropping either would change what the program
observes. Dead-code elimination repeats to a fixed point, because dropping one
definition can strand another.

The pass closes with `compactValues` and `reindex`, so a function comes out
verifiable, and the dump says `; form: promoted ssa, optimized`.

Over the corpus (`tests/*.oskl`, `examples/*.oskl`, `std/**/*.oskl`: 712 files,
8 071 192 instructions after the promotion) the pass removes 1 492 701
instructions -- 18.5% -- of which 527 484 are propagated copies. Every file still
verifies.

**The emitter lowers the optimized form.** `ProgramImage::irFunctionOf` builds,
promotes, optimizes and demotes, and only then hands the function to
`emitIrFunctionBody`: a value the bytecode produced with a `MOVE` is not a slot
the emitter stores and reloads any more, and the pipeline every later
optimization attaches to is in place. Measured on the benchmark harness
(`fusion measurement` method: 7 runs, median of the image's wall clock, against
the same image built from the unoptimized form):

| Fixture | unoptimized | optimized | |
|---|---|---|---|
| `arith` | 201.7 ms | **132.8 ms** | 1.52x |
| `arrays` | 13.8 ms | 11.7 ms | 1.18x |
| `classes-shared` | 51.1 ms | 48.7 ms | 1.05x |
| `fib` | 21.1 ms | 21.5 ms | -- |
| `strings` | 15.1 ms | 15.0 ms | -- |
| `classes` | 62.3 ms | 60.8 ms | -- |

`arith` is the row that moves because the loop body is the shape this pass is
about (`y = x * 2 + 1` leaves two result registers holding copies); the
call-dominated rows do not, and image sizes barely change (1 KiB on `classes`).
That 1.5x is the *enabler*, not the payoff: the remaining gap to the bytecode
image is the 1:1 frame traffic of §13.2 -- ~40 slots per `arith` iteration, of
which the two arithmetic operations are two -- and closing it needs the
allocator of phase 3, not another tree pass. Say this out loud before reading
the benchmark table: `arith` is 21x the bytecode image here and 1.5x better than
it was.

The corpus gate is what made the change shippable, and it found two defects that
the pass-on-the-dump path had never exercised: `propagateCopies` erased the
moves without reindexing (so a later fold read a value's definition out of the
wrong instruction and a `"a" + "b"` became a `const.int`), and `Op::Iter`
recovered the key/value form from "is the paired value read" (so an optimizer
that removed an unused `v` turned a `for k, v in 0..2`, which must raise, into
the value-only form). Both are fixed in this change, each with its `ir_test`
case; 156 twins are green with the pass in the pipeline.

### 12.3 Loop-invariant hoisting (`hoistLoopInvariants`)

The first pass that moves an instruction, and it moves only the ones that cannot
be wrong: an instruction with **no operand**. A constant has no input, and a
global read has none either -- it is hoisted only when nothing inside the loop
can write a global, which is why the loop is scanned for a `Call` first (a callee
may store one) and for `StoreGlobal`. Everything else that is invariant (a
`bin add` of two hoisted constants, a member read of an invariant receiver, a
tag check) needs the operands hoisted before it, so the pass repeats until a
round hoists nothing and the next round can build on it.

**Where it puts the instruction.** A natural loop is found by its back edge
(`latch -> header` where the header dominates the latch), its members are the
blocks that reach the latch without passing the header, and the instruction
moves to the end of the loop's single preheader -- before its terminator, so it
runs on every path into the loop. A loop with several entries, or none, is
skipped: with no single preheader there is nowhere to put an instruction that
dominates every iteration. The header's dominance over each member is checked
before anything moves out of it, which is what keeps the hoist safe on a shape
that is not reducible.

**Why it pays more than it looks.** `while (i < n)` with `n` a constant
re-materialized the constant on every iteration, and a constant is not one
instruction: the emitter writes its tag and its payload into the value's slot.
`arith` went from 132.8 ms to 98.0 ms (1.35x, the same harness and 7-run
median) for three hoisted constants, and the rest of the suite does not move.


The type proof (§12.4) runs on top of that pipeline and answers what a value
*is*; §12.5 records the slot homes it enables, which are measured and parked.

### 12.4 The type proof (`refineTypes`)

`Type` says what a value *is*; the lift only proves a constant, a `cmp` and the
form's addresses. Everything else -- a `param`, a helper's answer, a member read
-- is `Dyn`, and `Dyn` means "not proven", never "any" (the language's own rule:
an unannotated parameter is a parameter nobody wrote a type for).

The pass narrows `Dyn` to a concrete type when the value's **definitions** prove
it, and it never widens one:

| Value | Proven type |
|---|---|
| `const.int`, `const.bool`, `const.nil`, `const.double`, `const.str` | the lift's own answer, kept |
| `move v`, `phi` of one type | the operand's, when every operand agrees |
| `bin` `+ - * / % & \| ^ << >>` of two `int` | `int` (`pow` answers a double, so it is not) |
| `bin` `+ - * / %` (and `pow`) of two `double` | `double`; the bitwise operators and the shifts have no `double` form |
| `un` `-`/`~` of an `int` | `int`; `!` is always `bool` |
| `un` `-` of a `double` | `double` |
| `cmp` | `bool` |
| `load` through a promotion slot | the slot's type |

The slot row is the one that needs care, because it closes a cycle: `x = x + 1`
stores a value that reads the slot it writes, so the slot's type depends on the
store and the store on the slot. It is a must-analysis, so the pass starts every
slot at `int` -- the optimistic answer -- and narrows: a slot is `int` only when
it has at least one store and *every* value stored through it is `int` under the
current answers. Each round can only withdraw a proof, so the loop settles; a
slot that holds a string, a `nil` from the entry's materialization, or anything
else ends up `Dyn` and keeps its frame slot.

`double` is the same analysis run a second time, on what the `int` pass left
`Dyn` and over the slots the `int` pass did not take, so a `double` accumulator
(`x = x * 2.0`) proves itself exactly as an `int` one does and the two answers
can never disagree about a value. The order matters: the `int` answer is the one
the inline arithmetic and the promoted loops read, so it is computed first and
kept byte for byte.

**A proof, not a hint.** The table is a property of the value, so an emitter may
specialize on it: `bin` and `cmp` take `emitIntArith`/`emitIntCompare`'s
`provenInt` row, which drops the two tag compares and the helper behind them
(the inline body is the helper's own wrapping arithmetic, §13.2). It is also
what makes a slot *homeable*: a register cannot hold a boxed value whose tag
nobody knows.

### 12.5 The promotion-slot homes (`planSlotHomes`, parked)

The slot form gives every phi a frame slot, and a loop-carried `int` is exactly
that: `acc` and `i` in `arith` are read at the header and written at the back
edge, so without a home each turn costs two loads for the read and two stores for
the write. `planSlotHomes` answers, per address value, the index of a
callee-saved register (0 for `rbx`, 1 for `r12`) or -1: the slot has at least one
store, some `load` reads it, every store and every load is proven `int`
(§12.4), and at most `kMaxHomedSlots` slots are chosen -- in slot order, so two
builds of one source decide the same way.

**The emitter does not consume the answer, because it was measured and it
loses.** An emitter that homes a slot emits a homed `load` as `mov rax, Int; mov
rdx, <reg>` and a homed `store` as `mov <reg>, rdx`, and a body that homes one
saves and restores the pair in its own frame. Before §12.3's hoisting that was a
win: `arith` 130.9 -> 107.8 ms, `classes` 66.0 -> 61.3, `arrays` 12.6 -> 12.1
(median of 9, the two images differing only in the decision). With the hoisting
in the pipeline the same emitter measures `arith` **107.7 against 95.7 ms without
it**, while `classes` (63.5/63.0), `arrays` (12.1/12.3), `fib` (20.6/20.5) and
`strings` (15.2/15.3) do not move -- so the homed image keeps paying the slot
form's cost while the un-homed one collects `arith`'s hoisting win in full. The
mechanism is not understood yet: the two images differ by 24 bytes and `arith`
is placement-bound (BACKLOG §6 item 59), but a 12% gap on one fixture and nothing
on the other four is not a placement story on its own. What unblocks it is the
`bin` operand half of §12.3 -- once `bin` reads its operands from registers
instead of slots, a home stops competing with the frame traffic it was meant to
remove. BACKLOG §6 item 69 records it.

**The placement hypothesis was tested and did not hold.** Aligning every IR loop
header to 16 bytes (`nop` padding in front of a label a backward branch targets)
measures `arith` **95.7 -> 95.9 ms** over 9 repetitions, i.e. nothing, and the
image keeps its size. The bytes do differ by a one-byte shift the experiment
could not account for, which is reason enough to revert it rather than keep an
effect nobody can name. So the 24-byte difference is not the story either, and
what makes the homed image slower is still open. The remaining candidate is the
one this section already names -- `bin` staging its operands out of slots -- and
testing it needs the homing emitter built behind a flag, so that both variants
come from one tree and one placement.

What is left of the gap to the bytecode image is the per-*value* frame traffic
(`bin` still reads both operands from their slots), which is the
"whole-function register allocation" row above: a scan that homes *values*
rather than slots.
### 12.6 The value register plan (`planValueRegisters`)

Every value in the slot form has a 16-byte frame slot, so `bin`/`cmp` read their
operands out of memory: a value costs two stores at its definition and two loads
at every use. The bytecode path pays neither (its `RegisterPlan` keeps two slots
in `rbx`/`r12` across a whole proto), and that is most of the gap between the two
images -- `arith` was 95.9 ms against 6.6.

`planValueRegisters` homes a value in a register when the type proof types it
`Int` or `Bool` -- so the register carries the payload and the tag is the
constant the proof implies -- and when its whole **live range** is quiet.
Liveness (`computeLiveness`) is the SSA fixpoint over the CFG; the range of a
value is the blocks it is live at the entry or exit of, plus the one that defines
it. A block is quiet when every instruction in it is:

| op | why it is quiet |
|---|---|
| `const`, `move`, `load`, `store`, `param`, `*addr`, `br`, `ret` | they touch `rax`/`rdx`/`rdi`/`rsi`/`rcx` at most |
| `bin add`/`sub`/`mul` on two proven `int` | the inline body, which emits no call |
| `cmp` on two proven `int` | the same |
| `condbr` that tests a value | the truthiness rule, no call |
| `condbr` with a fused comparison (§12.8) | only when both operands are proven `int`; otherwise it calls the compare helper |

Everything else may call a runtime helper, and a call clobbers every
caller-saved register; `div`/`mod` are their selector helper even when both
operands are proven. So the rule is *not* "the value's own block is quiet" as it
was in the first slice: a value defined in a loop header and read in the body is
homed as long as no block of its range is load-bearing. That is what `arith`'s
carried pair needs, and it is what a block-local rule cannot express.

**The pool is five registers**, and the tiers cost different things:

| homes | register | saved by |
|---|---|---|
| 0-2 | `r9`, `r10`, `r11` | nothing -- caller-saved |
| 3-4 | `rbx`, `r12` | the prologue's two frame words (`FrameInfo::savesLoopRegs`) |

`rax`/`rdx` are the result pair every arithmetic body writes, `rdi`/`rsi`/`rcx`
the operand pairs, `r8` a helper selector and a third argument, and
`rbp`/`r13`/`r14`/`r15` the frame, the arena and the globals. The root chunk
pushes `rbx`/`r12` at the process boundary, so it never pays for the upper tier;
a child function that reaches it reserves and fills the two words the shared
`emitFunctionPrologue`/`emitFunctionEpilogue` pair already describe, `.xdata`
included.

**Assignment** is a greedy colouring: candidates in order of the frame traffic
they remove (two per use, two per definition, times ten inside a cycle), each
taking the lowest register no interfering value holds, where interference is
"both live in one block" -- coarse on purpose, because a value that loses keeps
its slot and that is always correct. The loop weighting is not cosmetic: without
it the `arith` loop handed its registers to the three constants that live across
it and spilled the temporaries the body rebuilds every turn (55.9 -> 72.3 ms);
with it the body keeps a register and the loop is 48.2 ms.

Two emit paths follow from the place being a register, because the memory form
of a value is not needed at all: a `Load` into a home is one payload load (the
tag is the proof), and a `Store` of a home is the constant tag plus the payload
straight from the register.

Two mis-compiles the corpus caught, both fixed here and pinned by
`tests/ir_emitter_registers.oskl` and `ir_test`:

- the home register must never be passed as the **result** pair
  (`emitIntArith`'s `lhsPair` is the destination, so the payload was written
  where the tag belongs: `37_do_while` printed `[true, 2]` for `[1, 2]`, and
  `std/ini` raised `cannot compare 'bool' with 'int'`);
- `Halt` must read its operand through `placeOf`, not `loadSlotRaw`: `promote`
  turns `R0` into SSA, so the chunk's result travels its own place
  (`lower_test`'s countdown loop returned nil).

Measured on x86-64 Linux Release, median of 11 whole-process runs:

| fixture | slot form | value registers | |
|---|---|---|---|
| `arith` | 95.9 ms | **48.2 ms** | 1.99x, image 178 082 -> 177 986 bytes (49.3 on a later run) |
| `classes` | 62.5 ms | 60.0 ms | small: its hot blocks call (63.9 on a later run) |
| `arrays` | 12.5 ms | 12.5 ms | byte-identical image |
| `fib` | 20.7 ms | 20.5 ms | byte-identical |
| `strings` | 15.4 ms | 15.1 ms | byte-identical |

The remaining gap to the bytecode image is the *call*: `rt.call` plus the
argument window copy and the callee's arity check. A value live across one is
outside the pool on purpose -- it would need a spill, and a register the caller
does not save is not one the emitter can hand a value that outlives a call.

### 12.7 The call-free region rule, measured: it loses

At the time of this measurement §12.6 was the block rule, so the loop-carried
pair stayed in its slots: `arith`'s `%7`/`%8` were loaded in the header block and
read in the body block, and each iteration loaded them twice.
The obvious next round is the same plan with the block boundary replaced by "no
call on any path from the definition to the use", so a value could cross an edge.
It was implemented (`planRegionRegisters`, regions = connected components of the
CFG with the call blocks removed, greedy assignment over block-set liveness) and
it **measures worse than §12.6**:

| `arith`, median of 11 | AOT |
|---|---|
| §12.6, block rule | **56.1 ms** |
| call-free region rule | 73.7 ms |

The reason is the size of the pool. With three registers, `arith`'s loop cannot
hold both sets at once: the body chain (`%10`/`%11`/`%12`) and the loop-carried
pair (`%7`/`%8`) are live in the same block, so whoever gets the registers wins
and the other keeps its slots. The region rule spends all three on the pair and
saves two loads per turn; the block rule spends them on the chain and saves six
memory operations per turn. The chain is worth more.

So the next round is **not** a bigger eligibility rule over the same three
registers -- it is a **benefit-ordered allocator over a bigger pool**: rank the
candidates (uses x loop depth), then give the ones that lose their slots to a
register, using `rbx`/`r12` for the values that span a call-free region (a region
has no call to clobber them, so they need a save only at the region boundary,
which is what makes them affordable) and `r9`-`r11` for the rest. That is a real
allocation problem, not a one-line change to `blockKeepsRegisters`, and it is
where the remaining gap to the bytecode image lived.

§12.6 is that step, and it is what this section is the record of: the pool grew
to five registers with two saved ones, the unit became the value's whole live
range instead of its block, and the carried pair is homed whenever no block of
its range is load-bearing. Widening *eligibility* alone -- this region rule --
was measured and lost, which is why the range came with a bigger pool rather
than on its own.

### 12.8 Compare-branch fusion (`fuseCompareBranches`)

A condition is a *value* in this IR: `cmp lt %7, %8` produces a tagged boolean
and `condbr %9, b1, b2` tests it, which is the truthiness rule -- only `false`
and `nil` are falsy, so `0` is true. The bytecode emitter does the same thing,
but it folds the two rows into one `LESS` + `JUMP_IF_FALSE` pair, and a
comparison in a loop is where the difference shows: the IR built the boolean in
`rax:rdx` (`cmp`, `setcc`, `movzx`, a move, the tag), stored it to the value's
slot, and then ran six instructions of tag dispatch to decide whether it was
false. Twenty instructions for what a `cmp` and a `jcc` answer.

`fuseCompareBranches` runs at the end of `optimize`, after dead-code
elimination, and rewrites

```
%9 = cmp lt %7, %8          condbr lt %7, %8, b1, b2
condbr %9, b1, b2      ->   (one row, Inst::cmp names the comparison)
```

The `Cmp` row is removed, so `compactValues` drops its value. The rules:

* **The branch is the comparison's only reader.** A second use -- `let t = a < b;
  print(t); if (t) ...` -- keeps the `Cmp`, because the boolean is a value
  somebody can observe.
* **The branch is the row right after it.** Two instructions in one block have
  no control flow between them, so the operands the comparison could read are
  exactly the operands the branch can read: the fusion needs **no dominance
  proof**, which is what sank the attempt the bytecode emitter's notes record.
  A comparison in one block and its branch in another keeps both rows.
* **The branch inherits the comparison's position and `mayRaise`.** Comparing an
  `int` with a `string` is a runtime error a program can catch through `pcall`,
  and the emitter must publish the position before the comparison runs.

The emitter's row (`emitCompareBranch`) is `emitIntCompare`'s body with the
branch in place of the boolean:

| operands | what is emitted |
|---|---|
| both proven `int` | one `cmp` and one `jcc` -- a homed operand is compared where it stands, a slot operand is loaded into `rsi`/`rcx`, a constant becomes `cmp $imm` |
| anything else | the same two tag checks `emitIntCompare` does, then the same `cmp`/`jcc`; the helper behind them answers the pairs the inline path cannot and raises the VM's sentence, and its tagged boolean is tested through its payload |

`blockQuiet` follows: a fused branch is quiet only when both operands are proven
`int`, because the other half calls the compare helper and a call clobbers the
value pool.

Measured on x86-64 Linux Release, median of 9 whole-process runs, IR image
against the bytecode image of the same tree:

| fixture | before | after | bytecode image |
|---|---|---|---|
| `arith` | 48.2 ms | **25.0 ms** | 12.3 ms |
| `fib` | 12.7 ms | **11.1 ms** | 15.9 ms |
| `arrays` | 12.8 ms | **11.8 ms** | 8.5 ms |
| `strings` | 15.4 ms | 15.4 ms | 14.6 ms |
| `classes` | 16.5 ms | 16.6 ms | 17.0 ms |

The loop of `benchmarks/arith.oskl` is 22 instructions per iteration now (it was
98 before §12.6, whose disassembly §13.12 keeps), and the comparison was about
twenty of them. `fib` -- whose hot path is `if (n < 2)` -- gains too. The image
is 104 bytes smaller: the win is instructions, not bytes.

Fixtures: `tests/ir_emitter_cmpbr.oskl` runs on the VM, the bytecode image and
the IR image (`ir_emitter.ir_emitter_cmpbr`) and joins
`oskel_aot_parity_fixtures`, so `oskel.build_binary_ir_emitter_cmpbr` covers it
in both emitters. It pins the six comparisons, a loop condition per comparison,
an `any` operand (the tag-check half and the helper's fallback), a comparison
kept as a value, and the sentence a fused branch still raises through `pcall`.
`ir_test` pins the pass itself: the fused shape, the two-reader refusal, the
"not the next row" refusal, the verifier's operand-count rule and the dump.

### 12.9 Constant operands

The lift keeps every constant in a value of its own -- `%3 = const int 1` -- and
the slot form gives it a frame slot, so `i + 1` loaded the tag and the payload of
`1` on every iteration. In SSA the value is immutable, so a consumer can take it
as an immediate at every use without removing the row that defines it; the
bytecode path's `foldedConstants` does the same for a `LOADK`, and
`emitIntArith`/`emitIntCompare`/`emitCompareBranch` already take a
`FoldedOperand`.

The emitter asks `constantOperand(value)` -- the defining row is `ConstInt` -- and
passes the immediate. Three details:

* a constant that does not fit `imm32` goes through the payload register, as the
  bytecode path's fold does, so a 64-bit constant still works;
* a folded operand is never also a *homed* one: the home register is not read,
  and `rhsHomed` is cleared so the body cannot write through it;
* the row that defines the constant still runs, so a second use of the same
  constant is unaffected -- there is no "remove the `LOADK`" half, and none is
  needed.

### 12.10 The tag of a proven body (`loadPayload`)

`refineTypes` proves an operand `int`, and §12.4 uses that proof to skip the tag
*checks*; the body still wrote a tag, because the result of `bin add` is a boxed
value in `rax:rdx` that `storeValue` copies to the destination. When the
destination is a **register** -- §12.6's home -- nothing reads that tag: the
register place implies it. So the proven body of `emitIntArith` now:

* loads the two payloads only (`loadPayload`, the sibling of `loadValue` that
  skips the tag word);
* computes **into the destination register**, so the copy `storeValue` would
  make disappears too.

`i * 2` becomes `mov %r9, %r11; imul $2, %r11, %r11` instead of
`mov $2, %rdi; mov %r9, %rsi; imul $2, %rsi, %rsi; mov %rsi, %r11`. The
`arith` body drops from 22 to 16 instructions per iteration; the timing
(25.0 -> 24.5 ms) is inside §6 item 59's placement noise, so the **instruction
count is the metric of record** here, as it is for the bytecode path's own folds.

The remaining per-iteration cost is the loop-carried pair: `demotePhis` turns the
phi into a slot, so the body stores two tags and two payloads and reloads them at
the header -- six memory operations and the jump back. §12.5's slot homes are the
pass that removes them, and they are still parked because they need the
allocator §12.7 describes.

## 13. Lowering the IR to x86-64

The contract is the one `DEVELOPMENT.md` §3.2 already states, restated per IR
instruction: **1 to 3 machine instructions, or one call to a named runtime
helper**. The runtime is unchanged: `oskel_call`, `oskel_concat`,
`oskel_table_get`, `oskel_fail`, the arena and the prelude stay exactly as they
are, so the freestanding image, the own linker and the determinism contract are
untouched.

A new IR instruction needs an emitter and a line in the mapping table; a new
*optimization* needs no emitter change at all, which is the point.

### 13.1 The slot form (phi elimination)

The emitter has no business with `phi`. A phi says "the value depends on which
edge was taken", which is a statement about *storage*, and an emitter that had
to resolve it would need one copy per predecessor, ordered so that no copy
overwrites a source another still reads. That ordering problem is what makes a
merge point expensive in a machine lowering, and it is why the bytecode backend
reverted its compare-branch fusion: "a merge point needs phis".

The IR resolves it before the emitter sees anything, with one pass that keeps
the vocabulary it already has.

**A phi becomes a slot.** For every phi the pass

1. allocates a slot and emits `slot.addr N` for it in the entry block, after the
   entry's own phi run (so the address dominates every use, and no phi follows a
   non-phi);
2. emits `%load = load %slot` at the top of the phi's block;
3. replaces every use of the phi's value with that load;
4. emits `store %operand, %slot` at the end of each predecessor, one per phi
   operand, in `predecessors()` order;
5. removes the phi.

**Why demotion and not parallel copies.** The operands are *values*, and an SSA
value never changes: each store reads an immutable name and writes a distinct
slot. The classic parallel-assignment problem (`x, y = y, x`) cannot arise,
because nothing reads a slot it is about to overwrite -- there is no temporary,
no cycle and no ordering constraint among the stores of one edge. A value that
is another block's phi result is already the load that replaced it by the time
the stores are emitted, so the two passes compose without a fixpoint.

**Critical edges are split.** A `CondBr` predecessor gets a block of its own per
target, because the stores belong to one edge and not to the block. A `Br`
predecessor takes them at its end. The split block ends in `br` and is appended,
so no existing branch target has to be renumbered.

**The trivial cases do not get a slot.** A phi with one operand, or with every
operand the same value, is replaced by that operand: a merge that agrees with
itself is not a merge.

**What the form guarantees.** No `Phi` survives; every function still verifies
(the address is in the entry block, the load is at the top of its block, the
stores read values their predecessor defines); and `slot.addr` numbers its own
space, never the `reg.addr` space `promote` emptied, so a dump cannot confuse
the two. The header says `; form: slot`.

**What the slot is for.** A slot is what the register allocator colours. This
form is the "everything spilled" instance of the machine lowering, so the 1:1
emitter can be written against it with no allocation at all: it homes every
value in a 16-byte frame slot and reads its operands from there, which is the
storage today's emitter already uses for its register file. That baseline is
deliberately not the end state -- a frame that homes *every value* is larger
than the bytecode's register file, because SSA has a name per intermediate --
and closing that gap is §12's register-allocation row, which colours the slots
and reuses the ones whose live ranges do not overlap. The emitter's contract
does not change when it lands, which is the point of separating the two.

### 13.2 The emitter's contract (mapping, homes, frame)

The slot form is what the emitter translates. This section is the checklist a
slice is written against: every `Op` has one row, and a row that is not a row
of instructions is a call to a named helper -- the same helpers the bytecode
emitter already calls, because the runtime is not being rewritten.

**Registers.** `rax:rdx` is the value pair (tag in `rax`, payload in `rdx`, the
convention `storeValue`/`loadValue` already use), `rdi`/`rsi`/`rdx`/`rcx`/`r8`/
`r9` are a helper's arguments, `r10`/`r11` are scratch, `r13`/`r14` are the
arena cursor and end, `r15` is the global table, `rbp` is the frame pointer.
`rbx` and `r12` are the pool the register allocator gets (§12); today the only
thing that uses it is a promotion slot whose type is proven `int` (§12.4), and a
function that homes one saves and restores the pair in its own frame. Every
other value lives in its slot and the emitter loads it when it needs it. There
is exactly one place such a value can be, so the emitter has no liveness, no
allocation and no spill logic to be wrong about -- that is what makes it
auditable, and it is also what the allocation row is there to improve.

**Homes.** One 16-byte slot per value, `[rbp - 16 * (value + 1)]`, tag at `-16`
and payload at `-8`. `FrameLayout` (`ir::layoutFrame`) is the one place that
computes the offsets and the frame size, so the emitter never writes `* 16`: the
boxed layout has one owner (`include/native/value.h`) and the frame arithmetic
has another (`layoutFrame`).

**What the baseline costs.** Measured over the corpus (181 916 functions,
`--emit-ir --slots` on `tests/`, `examples/` and `std/`): the median frame is
256 bytes, p90 960, p99 3 920 -- small enough that homing every value is not a
reason to delay the emitter. The tail is real, though: 1 447 functions are above
4 KiB and the largest UI fixture needs 231 856 bytes for one frame. That tail is
what slot reuse buys (one frame slot for values whose live ranges do not
overlap), and it is §12's register-allocation row, not a change to this
contract.

**The outgoing window** is the one thing that is not a value's slot: a `Call`
needs its arguments *contiguous* (a call the proof sends to a known entry or to
a scalar entry does not use it), so the frame reserves
`16 * (the largest argc in the function)` below the slots and `Call` copies its
arguments there before it dispatches. The frame is therefore
`16 * (values + window)`, a multiple of 16 by construction, and the incoming
arguments arrive through the callee's `(args, argc, self)` entry exactly as
today (`args[i]` at `args - 16 * i`, the register file growing down).

**The rows.**

| IR | x86-64 |
|---|---|
| `slot.addr`, `reg.addr`, `local.addr` | nothing: the address is the frame offset, resolved at emit time |
| `load` / `store` | 2 `mov`s each direction (tag, payload); through a homed slot (§12.5) one `mov` and a constant tag -- not used yet |
| `const.int`, `const.bool`, `const.nil` | 2 `mov`s (the tag is a constant) |
| `const.double` | 2 `mov`s (the payload is the bit pattern) |
| `const.str` | 2 `mov`s, the payload an `lea` of the interned block |
| `move` | 2 `mov`s (gone after `optimize`, kept for a form that skipped it) |
| `bin` | int/int: 2 tag compares + `add`/`sub`/`imul` + 2 stores; anything else: `oskel_add` and friends, one call |
| `un` | int: 1 `neg`/`not` + 2 stores; `!` is 3 compares; else the helper |
| `cmp` | int/int: 2 tag compares + `cmp` + `setcc`; else `oskel_equal`/`oskel_less` |
| `param` | 2 loads from `args - 16 * (imm + 1)` + 2 stores |
| `global.get` / `global.set` | 2 `mov`s against `r15 + 16 * slot` |
| `upval.get` / `upval.set` | 2 `mov`s through the closure's cell |
| `new.table` | one `oskel_table_new(table, count)` call |
| `index.get` / `index.set` | one `oskel_index_get` / `oskel_index_set` call |
| `member.get` / `member.set` | one `oskel_member_get` / `oskel_member_set` call |
| `call` | copy the window, then `oskel_call(callee, argc, window)`; the answer is already in `rax:rdx`. A callee the chunk assigns once reaches its own entry (the same `directCalls` table the bytecode emitter reads), and an all-scalar signature (`int`/`double`) whose arguments hold their declared type reaches its scalar entry with the payloads in `rdi`..`r9` and no window at all; the result is the body's own `rax:rdx`, tag included (BACKLOG item 42c) |
| `closure` | one `oskel_closure_new(proto, count)` call |
| `iter` | `oskel_iter_start` / `oskel_iter_next` |
| `in` | `oskel_in` |
| `arena.mark` / `arena.release` | 1 `mov` of `r13` / 1 call to `oskel_arena_rewind` |
| `br` / `condbr` | `jmp rel32` / 3 compares + `jcc` |
| `ret` / `halt` | 2 loads into `rax:rdx` + epilogue (`leave`, or the root's `oskel_exit`) |
| `phi` | never: `demotePhis` removed them all |

Nothing here is new machinery: the helpers, the calling convention, the entry
and the image containers stay exactly as the bytecode backend wrote them, and
the emitter replaces only *the body of a function*. A second runtime would be a
second set of messages and a second set of ABI rules to keep in step.

Mechanically that seam had to be cut first: `lowerToX64` was one 1 700-line
function that folded the prelude, the globals layout, the shared method tables
and the per-proto bodies together, with sixty locals threading through all of
it. It is now a `ProgramImage` whose members are what the steps hand each
other and whose methods are the steps -- `checkImage`, `openImage`,
`seedBuiltins`, `collectExternSurface`, `layoutGlobals`, `emitBodies` (the root
chunk and every function body), `emitEntryPoints`, `emitPreludeAndRuntime`,
`finish` -- so a second body emitter reuses every step but the bodies. The move
was byte-level: 399 freestanding images from the corpus and 110 refusals were
identical before and after, and that is the check a later change to the seam
should repeat. The body emitter is the only part that gets written twice, and it
is written against this table.

**The gate.** The full contract is the one §15 already states: the 142
`oskel_aot_parity_fixtures` and the 254 `native_build_*` files green, with the
image identical or an explicit re-baseline list. A slice cannot clear that, so
each slice carries its own smaller gate and an explicit refusal for what it does
not cover yet:

1. **scalar slice** -- constants, `param`, `bin`/`un`/`cmp` on `int`, `br`,
   `condbr`, `ret`, `halt`, `load`/`store`, `global.get`/`global.set` and `call`
   of a VM-free proto (it started behind `$OSKEL_IR_EMIT=1`, and that flag is
   now the default; §13.10); gate: a handful of named fixtures that only use
   those rows, compared with the VM byte for byte.
2. **collections slice** -- `new.table`, `index.get`/`set`, `member.get`/`set`,
   `iter`, `in`; gate: the array and string fixtures.
3. **closure slice** -- `closure` with captures, `upval.get`/`upval.set` and
   the cell a captured local lives in (done, §13.5).
4. **variadic slice** -- a proto whose last parameter packs the extras, with the
   arity guard the bytecode path words (done, §13.6).
5. **runtime slice** -- an unbound class method body, `args` and the rest of the
   builtin seeds; gate: the corpus, which is where the contract above starts to
   apply. **Landed** (§13.7), including the shared method table's builder and
   the `oskel_bound_call` a fused site emits. The Windows `.pdata`/`.xdata`
   record that closed the slice is §13.8.

A row the current slice does not implement is a **dedicated message and exit
65**, never a mis-compiled image: that is the same rule the bytecode backend
follows for a builtin it cannot seed.

### 13.3 The scalar slice, as landed

The IR emitter makes `emitBodies` build each body from the IR instead of
walking the bytecode (it is the default since §13.10): `emitIrBody` for the root
chunk and
`emitIrFunctionBody` for a proto. Everything else -- the prelude, the runtime,
the globals layout, the shared method tables, the entries and the containers --
is the same code the bytecode path runs, which is why the image keeps its
layout and the disk test sees one binary.

The rows it lowers are constants (`int`, `bool`, `nil`, `float`, `double`,
`str`), `load`/`store` against a slot, `bin`/`un`/`cmp`, `global.get`/`set`,
`call`, `closure` with no capture, `br`, `condbr`, `ret` and `halt`. The
arithmetic goes through the helpers the bytecode emitter calls
(`arith`/`pow`/`bitwise`/`shift`/`compare`/`negate`), not through a second set
of inline paths: the fast paths of §12 are an optimization of this form, and
writing them a third time is how two engines drift. `condbr` is the exception --
its truthiness rule is inline because a branch per iteration is the cost a
helper call cannot pay for -- and it is the bytecode path's rule, `false` and
`nil` false, everything else (zero included) true.

The parameter binding stays in the prologue rather than becoming a `param` row:
the callee reads `args[i]` at `args - 16 * i` and copies each argument into its
own value slot, exactly as the bytecode path binds `R0..Rn`, so a value the IR
never names cannot be read out of the caller's window. A proto whose signature
is all plain `int`/`double` also keeps its scalar entry, and the entry is bound
**after** the scalar block: two labels bound at one offset share an address, and
a `Closure` names the ordinary entry, so binding it first made every call land
in the scalar ABI's registers (the window pointer arrived as the first
argument). The scalar prologue tags each parameter from its **declaration**,
never from the IR value's proven type: a site takes the entry because its
argument matches the declaration, so a parameter the chunk-wide proof withdrew
(one call site passing an `any`) is still tagged correctly. Reading the tag off
the proof tagged a `double` position `int`, and `9.0 * 0.5` became an integer
multiply of a bit pattern. The result travels the other way: the body's `ret`
publishes `rax:rdx` tag included, exactly as the ordinary entry does, and the
caller stores that pair -- it must not tag the result from the declaration
either. A signature is a hint, not a conversion, so `fn widen(x: int): double {
return x; }` answers an **`int`** on both engines, and tagging the scalar
result `double` turned `widen(4)` into the subnormal `2e-323` (`16_types`).

The root's frame is sized from the IR (`values + window`), never from
`proto.numRegisters`: the IR homes one slot per value, the window sits below
them, and a frame sized from the bytecode's register count put the window
*beyond* `rsp`, where the callee's own frame overwrote it (the first argument
came back as a stack pointer).

The gate is `ir_emitter` (`tests/ir_emitter.cmake`) plus
`ir_emitter_scalar.oskl` on the parity list: the VM, the bytecode image and the
IR image print the same bytes, and a row outside the slice (`NEWTABLE`) is a
dedicated message and exit 65 with no image written. Measured over the corpus
(the 419 fixtures this host can run on the VM): **34 print identically, 385 are
refused by name and 0 diverge**, which is the property the slice exists to
prove -- a row that is not lowered is refused, never mis-compiled.
`member.get` (118 fixtures), `new.table` (94), the unbound class method body
(60) and a capturing closure (26) are the next slice's rows; the hosted-only
refusals (`std.thread`, `dlopen`, `std.internal.net`, `export fn`) fire before
the emitter and are unchanged.

Windows is refused in this slice: the image records `.pdata`/`.xdata` for every
proto, and the IR bodies do not publish their ranges yet, so
`emitWindowsUnwind` would describe frames it does not know and the exception
handler would walk them wrongly. A freestanding Linux image and a hosted image
on either Unix carry no such record and run the IR path as it is.

### 13.4 The collection slice, as landed

The second slice lowers the rows a container needs, and with them the whole
collection surface: `new.table` (array and map literal, with the `$class$fields`
builder's entries), `index.get`/`index.set` (`INDEX_GET`/`INDEX_SET`),
`member.get`/`member.set` (`GETTABLE`/`SETTABLE` through `rank - 1`, in the
bytecode's own order) and `iter` (`ITER_NEW`/`ITER_NEXT`, the four-word results
of which are *copied* into their value slots outright). `iter` is where the
first regression of the slice came from: an instruction that produces several
results assigns every one of them, and a translator that stores only the loop
variable leaves the cursor slots dead, so they were initialized from the operand
alone -- and a `for-in` nested inside another loop over the same code inherited
the outer loop's end position. The copy is what makes the cursor a value the IR
carries, `pair 90` where the untranslated form printed `30`.

`member.get` is the other half of the slice's cost: 118 fixtures reach it through
the bound-method value path, and it exposes every table the binder keeps. Two
defects fell out of running the corpus (see §15):

* the x86-64 bound-method binder's **string table** listed 22 of the
  vocabulary's 24 names -- `parseIntAt` and `parseDoubleAt` were missing, and the
  binder's selector fallthrough answered them with the *last* entry's body, so
  `"12".parseIntAt(0)` called `byteSlice` and every fixture that read one failed
  with `method is not available in this image`. `check_method_parity` now reads
  the four tables out of `runtime.cpp` and compares them with
  `include/native/methods.h`, which is what would have caught it when `reverse`,
  `clone` and the `At` pair were added;
* the *canonical* spelling of a renamed member (`s.parseIntAtByte`) was accepted
  as a call (`s.parseIntAtByte(0)`) and rejected as a value
  (`let f = s.parseIntAtByte`), because `inferExprType` checked
  `member->name` against the builtin vocabulary without resolving the alias the
  compiler applies on the compile path. It resolves it now, so both forms agree.

The gate is one CTest per fixture -- `ir_emitter.<name>` -- over
`ir_emitter_scalar`, `ir_emitter_collections`, `03_control`,
`native_build_for_in`, `native_build_string_methods`, `native_build_parse_at`
and `43_cyclic_equality`. One fixture is not a gate: the nested-loop cursor and
the binder entry both survived a corpus of exactly one scalar file. Each test
compares the VM, the bytecode image and the IR image byte for byte, and asserts
that a row outside the slice is refused by name with exit 65 and no image (the
sample moved from an array literal to a capturing closure to a shared class
method table as each became a supported row).

Measured over the corpus (the 419 fixtures this host can run on the VM):
**109 print identically, 310 are refused by name and 0 diverge**. Slice 3 (§13.5)
moved that to 213 identical, and the refusals it left are the rows §13.2 names
as the next slice.

### 13.5 The closure slice, as landed

The third slice lowers the rows a closure needs, and the callback surface with
them: a `closure` whose child has upvalues, `upval.get`/`upval.set`, and the
pair a captured local becomes -- a `local.decl` that binds a fresh cell and a
`load`/`store` that goes *through* the address rather than into it.

Three rules, each of which is a divergence first:

* **A captured local's address slot holds a cell pointer, not a value.** Every
  other address the IR names (`reg.addr`, `local.addr`, `slot.addr`) is its own
  slot, which is what lets the emitter treat "address" and "storage" as the same
  word. A captured local breaks that identity: the slot keeps the pointer, the
  value lives in the 16-byte cell, and a `closure` copies the same pointer into
  the upvalue word its child reads. `local.decl` is what makes the distinction
  survive the lift -- `DECLLOCAL` and `SETLOCAL` are both `Store` in the
  bytecode, and collapsing them would re-use the previous binding instead of
  shadowing it, so a closure a loop body created earlier would start reading the
  next iteration's value.
* **A `closure` copy resolves the parent's cell, and a re-export resolves its
  own.** A child upvalue that names a parent local reads the pointer out of that
  local's address slot; one that names a parent *upvalue* (`inParentLocal`
  false, a nested closure over a grandparent's variable) walks `self`'s own
  upvalue words. The second form is why a frame with upvalues must reserve the
  self word: the IR function body sizes its frame from `values + window`, so
  without the reservation the store landed below `rsp` and the callee's frame
  overwrote it.
* **A cell is allocated by the declaration, never by the assignment.** The
  bytecode path has the same rule, and both engines assume a well-formed chunk
  declares before it reads.

Measured over the corpus: **213 print identically, 209 are refused by name and 0
diverge**. The remaining rows, and their weight: a variadic proto (75 -- the
packed-extras parameter is a second entry ABI), an unbound class method body
(63), `args()` (7). The hosted-only refusals (`std.thread`, `dlopen`,
`std.internal.net`, `export fn`, `std.clib`, an unresolved `extern "C"` symbol,
an asm diagnostic) fire before the emitter and are refused with or without
`$OSKEL_IR_EMIT`.

The gate is still one CTest per fixture, and slice 3 adds
`ir_emitter_closures` to it: a captured parameter, a write through the cell, two
closures over one binding, a re-declaration in a loop body, a nested re-export,
`map`/`each`/`filter`/`sort` callbacks that read and write an outer binding, and
a capture whose binding is reassigned after the closure was created. The
harness's "row outside the slice" sample moved with it: the capturing closure it
used was this slice's row, so it is now a class whose method table is shared.

### 13.6 The variadic slice, as landed

The fourth slice lowers a variadic proto, and it is the first one that adds
**no IR instruction at all**. A `rest...` parameter is an ordinary array at run
time, so the body the lift produces is the body any function with an array
parameter produces; what the slice had to get right is the *prologue*, and the
answer was to keep the bytecode path's.

* **The packing stays in the shared entry.** `packRest` turns `argc - fixed`
window words into an array and the prologue writes it into the register the
last parameter slot names, exactly as the bytecode path does. Modelling the
packed array as an IR instruction would have been the alternative, and it buys
nothing: `packRest` is a loop, it allocates, and no optimization here can see
through either.
* **The arity guard accepts `fixed` or more and says so.** `cmp rsi, fixed`
  with `jge` where a non-variadic proto gets `je`, and the message is
  `<name>() expects <fixed> argument(s) or more` -- the same expression the
  bytecode path builds, because `arityFail` appends only the dynamic
  `, got N`.
* **Only the fixed parameters are copied.** The window copy loop stops at
  `fixed`, so the rest slot is written by the packing rather than by
  `args[fixed]`, which is a window word the caller never filled when the call
  passed exactly `fixed` arguments.

A shape that does *not* exist, and is worth writing down because it looks like
it should: a rest array cannot be forwarded into another variadic call. The
checker refuses `total(parts)` with `cannot assign 'array' to 'int' in argument
1 of 'total'`, there is no spread operator, so a variadic function that
delegates has to index its array or pass explicit extras. The compiler's rule
is the reason the IR needs no "expand this array into the window" instruction.

Measured over the corpus: **288 print identically, 134 are refused by name and 0
diverge**. Slice 3 left 209 refusals and 75 of them were this row; the 134 that
remain are an unbound class method body (63), `args()` (7) and the 64 backend
refusals that fire in either emitter (`std.thread`, `dlopen`,
`std.internal.net`, `export fn`, `std.clib`, an unresolved `extern "C"` symbol,
an asm diagnostic). The next slice (§13.7) lowers the first two.

The gate gains `ir_emitter_variadic`: zero, one and many extras, no fixed
parameter at all, the rest array indexed, measured, iterated, summed and
printed, a variadic method on a class instance, a variadic proto whose closure
captures both a fixed parameter and its rest array, and a variadic function
called from inside a `map` callback.

### 13.7 The runtime slice, as landed

The fifth slice lowers the two rows §13.5 left once §13.6 took the variadic
proto, and with them the class surface the corpus uses most:

* **`args()`** -- the root chunk reads the `(argc, argv)` the process entry
  handed `main` into two scratch local slots, because the global table's
  allocation clobbers `rdi`/`rsi`, and buys `oskel_build_args(argc, argv,
  slot)` once. The IR root homes every bytecode local in its own value slot, so
  nothing else uses the frame's local region and the two scratch slots cost
  nothing a value owns.
* **An unbound class method body, and the shared table that stores it** -- the
  builder checks the hidden cache slot and answers the cached table on every
  construction after the first; its `Closure`s carry `numParams + 1` and no
  captured cell, and are tagged `Unbound` rather than `Func`. The body receives
  its receiver in `rdx:rcx`, keeps it in a hidden local (a cell when a nested
  closure captures `self`), and reads `upval 0` through that local.

Three rules the slice had to follow, each of which is a divergence first:

* **The receiver of an unbound body is not an addressed local.** The IR's
  values already own every bytecode local, so `localAddr[local]` storage is used
  only for the locals the program names. The hidden receiver is local index 0 of
  the frame's local region, which no IR value addresses; `frame.unboundSelfSlot`
  names it, and `frame.unboundSelfCell` (a scan of the children for a capture of
  `self`) says whether it holds a cell. Reusing `capturedSlots` for that would
  mark a real bytecode local 0 as a cell.
* **A method call must be resolved at the call site.** A shared table stores its
  bodies unbound, so a `member.get` read would answer a value the ordinary
  `oskel_call` refuses (`cannot call a value of type 'function'`) -- and the
  sharing analysis only refuses a class whose method is read *as a value*, so
  the shape exists. The lift keeps the compiler's call marker on the
  `MemberGet` (`imm != 0`), the emitter skips that read, and the `Call` emits the
  bytecode path's `oskel_bound_call(receiver, name, argc, window)`. This also
  restores the closure-free call path for the built-in methods the earlier
  slices called through a bound closure.
* **The cache slot is read, never published, in an IR body.** The IR keeps no
  inline cache, so a fused site passes 0 as the cache entry (the lowering
  already passes 0 for a bytecode site with no entry); the helper's publish path
  is a no-op then. Giving the IR its own inline caches is a later slice.

Measured over the corpus -- every `tests/*.oskl`, run on the VM, as a bytecode
image and as an IR image, comparing stdout and the exit code -- **376 print
identically, none diverges, and no file is refused by the IR emitter**. The 105
the sweep cannot compare are refused by the *destination* before a body is
emitted (`std.thread`, `dlopen`, SQLite, `std.internal.net`, SDL, `export fn`
and the fixtures that are compile errors on purpose), and the three
`native_build_asm*` files are the documented exception the VM cannot run at all
(`asm function ... requires a native build`, exit 70).

Each fixture's CTest compares the three runs. The **Windows** row that was the
last one §13.2 recorded as unlowered has landed too (§13.8): an IR body
publishes the same `.pdata`/`.xdata` record the bytecode body does, so a
Windows destination is no longer refused -- and the harness now checks the
opposite, that the IR image describes as many `RUNTIME_FUNCTION` entries as the
bytecode one. Building a Windows image needs no Windows host, so both checks run
on every runner.

### 13.8 The Windows unwind record, as landed

The `.pdata`/`.xdata` a Windows image carries is the one part of a function the
*body* emitter has to publish: `LoweredChunk::functions` holds one
`FunctionUnwind` per frame, and `buildStaticPe` writes the
`RUNTIME_FUNCTION` array and its `UNWIND_INFO`s from it. The IR emitter emitted
no record, so a Windows destination was refused by name.

Two records are all it takes, and both describe a prologue the two emitters
**share**, which is why nothing about the table changed:

- the root chunk's, now recorded after the `if (irBodies)` branch instead of
  inside the bytecode one, because `emitRootPrologue` is the same call either
  way (`frameBytes(rootRegisters, rootLocals + argSlots) + 8`, the six saved
  registers, prologue 16);
- a function's, recorded in `emitIrFunctionBody` from the frame it just
  reserved: `emitFunctionPrologue(cg, fileRegisters, file.frameLocals, 0,
  false)` emits `push rbp; mov rbp, rsp; sub rsp, 16 * (values + locals + 1)`,
  which is prologue 11 and `frameBytes(fileRegisters, file.fileLocals + 1)`.
  The IR's own frame is `values + addresses + window` slots, so the number
  differs from the bytecode body's -- that is the point of the row, not a
  divergence: each image describes the frame it actually allocates.

The gate is structural and runs on every host: `ir_emitter.cmake` builds the
fixture for `x86_64-windows-win64` with each emitter and compares the exception
directory (data directory index 3), and `check_aot_unwind.cmake` runs its whole
`>= 1200`-byte check twice, once per emitter, so a body that stops recording
fails both. On the reference fixture both images carry 133 entries.

With this row, every opcode of §13.2 is lowered and every fixture the harness
compares is byte-identical, so the harness no longer has a *source* that forces
`refuseIrRow`. The guard stays: it fires when the lift produces a shape the
emitter does not model (a value outside the frame, an upvalue other than
`self`, a global with no slot), which a correct lift never does -- it is the
net that turns a lifter/emitter disagreement into exit 65 instead of a
mis-compiled image, not a row waiting to be implemented.

### 13.9 The whole suite on the IR emitter, as landed

`$OSKEL_IR_EMIT=1 ctest` used to abort before it reached the fixtures: two unit
tests lowered a hand-built `Bytecode` the lift would not take, and four
end-to-end checks compared two images whose trace or chunk result differed. The
suite now passes **with the flag set** -- every registered test, 1625 of them
today, the 155 corpus twins included -- which is the precondition for making
the IR emitter the default (§13.2, phase 1 of the plan).

Six gaps were real, and each one is a shape the bytecode emitter already had:

* **`--inline-source-positions` carried no call chain.** The shadow stack is a
  ring of `(name, line, column)` records, and only the bytecode body pushed one
  (`emitTracePush`) and popped it (the epilogue's `traceTopSlot`). An IR body
  emitted neither, so a failure reported its position and no `stack trace:`
  -- and once the push was added, a `return`ed function kept its record and
  every later failure listed it. Both calls are now in the IR body, at the same
  two places the bytecode body has them: after the shared `bodyStart` label and
  in the `Ret` row. The pcall restore needed no change: it is part of the
  runtime prelude, which both emitters share.
* **`Halt` discarded the chunk's result.** The bytecode body publishes R0 in
  rax:rdx (`loadValue(cg, 0, ...)`) because `LoweredChunk::programEntry` returns
  it and the unit tests read it; the IR row answered `nil`. The lift now gives
  `Halt` the value of R0 as an operand (`emitLoad(0, in)`, omitted only for a
  chunk with no registers), which also makes the shape survive `mem2reg`: the
  operand is a use, so a promoted body still knows which value the chunk
  leaves. The dump reads `halt %N`, and `emit_ir.cmake` accepts the optional
  operand.
* **A `JMP` to exactly `code.size()`.** The VM accepts it -- the pc runs past
  the last instruction and the next dispatch is an implicit `return nil` -- and
  the bytecode emitter lowers it, but the lift demanded a leader at that index
  and failed with "branch target 1 is outside the code". The leaders pass now
  skips it and the `JMP` row lowers to `Ret(nil)`. The conditional forms still
  refuse it (no fixture needs them yet).
* **The verifier demanded a position on every raising row.** A negative line is
  the only impossible one: line 0 is a chunk with no source at all -- a
  synthesized proto, a `Bytecode` a test built by hand -- and the bytecode
  backend reports such a failure without a position too. `verify` now rejects
  `line < 0`, and `emitSourcePosition` already skipped `line <= 0`.
* **The invalid-`UNOP` diagnostic differed.** A selector outside the enum is a
  corrupt chunk, not an uncovered row, so the IR emitter now throws the bytecode
  backend's own sentence (`lowering: invalid UNOP selector N`) instead of a
  generic refusal. `lower_test` asserts it once and both backends answer.
* **Two counters measure a fast path of one emitter.** `LoweredChunk::
  instanceBuilds` (the in-place field-builder fill, PHASE 14.15/14.17) and
  `initInlines` (the trivial constructor write-out, PHASE 14.21) are incremented
  by the bytecode body emitter only, and neither row exists in the IR emitter
  yet. The tests that assert them now ask `irEmitterSelected()` -- the same
  accessor `openImage` reads -- so a zero under the IR emitter reads as "not this
  backend", not as a regression. The rows themselves are still missing; behaviour
  is identical either way, and `native_build_ctor` pins it.

`$OSKEL_IR_EMIT` and `$OSKEL_BYTECODE_EMIT` are read through
`irEmitterSelected()` (§13.10), and a test can ask which backend it is
measuring.

### 13.10 The IR emitter is the default, as landed

`emitBodies` builds the bodies from the IR unless `$OSKEL_BYTECODE_EMIT` is set,
and `$OSKEL_IR_EMIT=0` is the same statement in the old flag's vocabulary (so a
harness can say either; `irEmitterSelected()` is the one place both are read).
The escape hatch exists because the bytecode emitter is still shipped and
deleting it is phase 2: while it is here it has to keep working, so the gates
that covered the IR when it was opt-in now cover the **escape**:

- `oskel.build_binary_<fixture>` is the default and therefore the IR, and
  `oskel.build_binary_bytecode_<fixture>` is the same harness with
  `OSKEL_BYTECODE_EMIT=1` -- same stdin, arguments, run limits, link mode and
  expected exit code -- so the whole parity corpus is checked through both
  emitters. `tests/build_binary.cmake` asserts the run reported the emitter it
  was asked for on stderr, in both directions: a twin that silently came from
  the other emitter fails instead of passing twice.
- `tests/ir_emitter.cmake` builds the three runs (VM, bytecode image, IR image)
  with the escape named explicitly for the bytecode half, and
  `check_aot_unwind.cmake` does the same for the two `.pdata` checks.
- `lower_test` and `freestanding_test` run once per emitter: their default run
  is the IR, and `lower_test.bytecode` / `freestanding_test.bytecode` run the
  same binary with the escape, because the counters (`instanceBuilds`,
  `initInlines`) and the register file `programEntry` publishes are the
  bytecode emitter's own shapes.
- `$OSKEL_IR_EMIT=1 ctest` is still meaningful and still green: it pins the IR
  on top of the default, so a change that made the escape the default by
  accident would fail the corpus twins.

What this changes for a user is only the bytes of a new image: the IR path is a
separate lowering, not a re-parameterised one, so `oskel build` output differs
from the previous release's (measured in §13.2's table: 10.1% fewer bytes on a
seven-fixture sample, and both sides print what the VM prints). The **frozen
image** contract moves with it: `--no-source-positions` plus the bytecode
escape is what reproduces the historical freestanding image byte for byte, and
the default image of that program is the IR one, which carries no positions
either but is not the historical bytes.

A pin clears the other spelling (`tests/build_binary.cmake` passes
`--unset=<the other>` to `cmake -E env`). Without it, a suite run as
`OSKEL_BYTECODE_EMIT=1 ctest` reaches the IR twin with the escape still in the
environment, the twin builds the bytecode image and fails on the emitter it was
supposed to pin -- which is exactly what happened the first time the escape was
swept, and why the twin asserts the emitter rather than trusting the flag.

### 13.11 The class fast paths, as landed

The flip made the IR the default while the IR still called `member.get` /
`member.set` for every field and `bound_call` without a cache for every method,
so the row that measures what a class costs fell off a cliff: `classes` went
from 17.5 ms (the bytecode image, `docs/benchmarks.md`) to **64.7 ms**, a 3.7x
regression that the suite could not see, because every parity fixture compares
*output* and every fixture printed the right one.

Four rows of the bytecode body emitter now have an IR counterpart, and each one
is reached through the same analysis the bytecode emitter uses -- the analyses
read the **bytecode** shape, which is emitter-independent, and the IR
instructions they cover are found by the bytecode position they were lifted
from (`ir::Inst::bc`):

* **The field inline cache (PHASE 14.14).** `member.get`/`member.set` with a
  constant name and a planned cache run the same three-slot validation the
  bytecode path does (`emitFieldCacheCheck`/`emitFieldCachePublish`), so a
  class instance's field is a compare, a bounds check and a key compare instead
  of a name scan. A plain map, a second class and a field the instance lost all
  take the helper and its diagnostics.
* **The dispatch inline cache (PHASE 14.13).** A fused `obj.name(...)` passes
  the site's entry to `bound_call` and checks it first: receiver is a map, its
  method-table pointer matches the cached key, the cached body is non-null --
  then it calls the body directly with the already-staged argument window. The
  check is emitted *before* the helper's registers are set up, because it loads
  the receiver into `rdx:rcx`, which is where the name goes; getting that order
  wrong passes the receiver as the method name and every call reports
  `cannot call a value of type 'nil'`.
* **The in-place field builder (PHASE 14.15).** A `$class$fields$Name` builder
  whose map is a list of constant pairs allocates once and writes the entries,
  instead of one `member.set` per field. `emitFieldBuilderBody` now takes the
  store as a callable so the bytecode and the IR path share the body, which is
  what keeps the two images' maps byte-identical.
* **The constructor prologue (PHASE 14.17/14.21).** A constructor's fixed
  prologue is three calls the parser emits per instance plus `self.init(...)`.
  The IR now writes the field map in place in the `CALL`'s result slot, writes
  the class identity as two header stores instead of calling `$setClass`, and
  turns a trivial `init` into the same two-word stores a field-cache hit
  writes. `$class$methods$Name(self)` is still called: its cache slot lives in
  the shared-table plan, which is the one piece of the prologue the IR does not
  read yet.

`instanceBuilds` and `initInlines` are incremented by both emitters, so
`lower_test` asserts them once instead of skipping under the IR, and the
counters now prove the IR path is the one that ran rather than the bytecode's.

Measured with `benchmarks/` sources, best-of-7, same machine, same day:

| fixture | bytecode image | IR before | IR after |
|---|---:|---:|---:|
| `classes` | 17.2 ms | 64.7 ms | **17.5 ms** |
| `classes-shared` | 16.8 ms | 48.4 ms | **17.1 ms** |
| construction-only loop | 7.8 ms | 13.9 ms | 8.0 ms |
| dispatch-only loop | 4.4 ms | 13.4 ms | 4.5 ms |

`docs/benchmarks.md` is not regenerated here: it is a developer tool run after
a change to allocation, the call path, method dispatch or the arena, and the
numbers above are the row-by-row comparison that the phase 2 gate ("parity plus
no benchmark regression") asks for. That gate is **not** met yet for the other
rows: with §12.3's hoisting, §12.4's proof and §12.6's block register plan
merged, `arith` is 55.9 ms against the bytecode image's 6.8, `fib` 20.5 against
16.5, `arrays` 12.1 against 9.5 and `memory` 58.9 against 41.5. The cause is
not a fast path this section could port: it is the two costs §12.6 leaves --
the loop-carried pair, which the block rule cannot home, and the boxed tag a
`bin` op still checks and writes (§13.12 has the two disassemblies). That is the
call-free-region rule plus scalar unboxing of BACKLOG §6 #69. What phase 2 still
has to port before the bytecode emitter can be deleted is the rest of its
fast-path list -- concat chains, the integer fast path, promoted loops, direct
calls, the `push` inline and the range-loop header -- each with its own row in
this table.

### 13.12 Where the remaining gap is, instruction by instruction

§12.6 explains the gap and the plan that closed the cheapest part of it. What
this section keeps is the **evidence**: the disassembly of the two `arith`
images (`benchmarks/arith.oskl`, a 20 000 000-iteration loop) before §12.6
landed, so the ~18 memory operations per iteration the plan talks about are not
a number anybody has to take on trust.

```
; bytecode image, the loop body: 7 instructions
cmp $0x1312d00,%rax ; jge exit
mov %rax,%r8 ; imul $0x2,%r8,%r8 ; add %r8,%rcx
add $0x1,%rax ; jmp

; IR image, the loop body: 98 instructions
mov -0xe0(%rbp),%rax ; mov -0xd8(%rbp),%rdx   ; %4 = load %0
mov %rax,-0x80(%rbp) ; mov %rdx,-0x78(%rbp)   ;   ...into %4's own slot
mov -0xf0(%rbp),%rax ; mov -0xe8(%rbp),%rdx   ; %5 = load %1
mov %rax,-0x90(%rbp) ; mov %rdx,-0x88(%rbp)
mov -0x90(%rbp),%rdi ; mov -0x88(%rbp),%rsi   ; %7 = cmp lt %5, %6
mov -0x50(%rbp),%rdx ; mov -0x48(%rbp),%rcx
cmp $0x2,%rdi ; jne slow                      ; the tag check, per operand
... (the same shape for mul, add, add) ...
mov %rax,-0xe0(%rbp) ; mov %rdx,-0xd8(%rbp)   ; store %10, %0
```

Two costs remain after §12.6, and they are the two rows §12.6 names:

* **The loop-carried pair.** `%7`/`%8` are loaded in the header block and read
  in the body block, so the block rule cannot home them and each iteration
  still loads them twice. The same rule over a **call-free region** -- "no call
  on any path from the definition to the use" -- is what §12.6 leaves for the
  next round, and what unblocks §12.5's parked slot homes (a slot in such a
  region needs no save).
* **The values stay boxed.** A `bin` op checks two tags and writes one, because
  an `int` is a `(tag, payload)` pair: §12.4's proof removes the compares, not
  the tag. The bytecode image runs the same loop on **bare ints in
  `%rax`/`%rcx`** -- `promotedLoops` proves every store into an `int` local and
  emits unboxed arithmetic. Only two registers survive a runtime helper call
  (`rbx`/`r12`), which is why the bytecode path promotes at most two values and
  why *unboxed* ints, one register each, are what makes two of them fit.

**Two of those rows are gone.** §12.8 fuses the comparison into the branch, so
the tagged boolean, its slot traffic and the truthiness dispatch disappear: the
loop body is 22 instructions per iteration now, the comparison being about
twenty of them, and `arith` went 48.2 -> 25.0 ms. §12.9 takes a constant operand
as an immediate and §12.10 drops the tag and the copy out of a proven body whose
destination is a register, which is another six instructions of the same body --
16 per iteration. What the disassembly above still names is the carried pair,
and it is the whole of the remaining gap: six memory operations and the jump
back, which is what `arith` 24.5 against 12.3 ms is made of.

So the gate (`arith` <= 12.4 ms, §15) needs the carried pair's home on top of
§12.6's block rule, and it is a home for a *demoted phi*, not another
eligibility rule: the value is live in two blocks and nothing but a register
that spans the back edge removes its slot traffic.

## 14. Dumping the IR (`--emit-ir`)

`oskelc --emit-ir <file.oskl> [-o <out>] [--promote] [--optimize] [--slots]`
prints the IR the backend built, in the shape of §3: one `function` per proto,
one `block` per basic block, one line per instruction, each value named by its
id and type, each block ended by its terminator. `--promote` runs `mem2reg` first
and prints the result, `--optimize` runs §12.2 over that (it implies
`--promote`), and `--slots` runs the phi elimination of §13.1 (it implies both),
so the four forms are one flag apart; the header says which one it is
(`; form: memory ssa`, `; form: promoted ssa`, `; form: promoted ssa, optimized`,
`; form: slot`) and a phi names the predecessor each operand comes from
(`%4 = phi b0=%3, b2=%11`). A branch that carries a fused comparison (§12.8)
prints the comparison between the mnemonic and the operands --
`condbr lt %7, %8, b1, b2` -- so a reader can tell the two rows from one. It
sits beside the two queries the backend already has
(`--dump-liveness`, `--dump-register-plan`) and answers the same kind of
question: what did the front end of the backend actually see?

What it is for:

* **Diagnosing a verifier error.** The verifier reports a value, a block and an
  instruction; the dump is where the reader sees the surrounding block instead
  of reconstructing it from bytecode offsets.
* **Pinning a pass in a test.** A pass that must rewrite one shape and leave the
  other alone is asserted on the dump, the way `lower_test` asserts on
  `instanceBuilds` and the emitters' bytes today.
* **Reviewing a new optimization.** The diff of two dumps is the optimization.

What it is not:

* **Not a serialization format.** Nothing reads it back. `Bytecode`/`.oskc`
  stays the only persisted form, and the IR is rebuilt from it on every compile.
* **Not an input to another compiler.** No external tool consumes it and none
  is on the build path (§1).
* **Not stable across versions.** The dump follows the IR, and the IR is
  backend-private; a test that asserts on it is asserting on the version it was
  written against, exactly like the frozen-image fixtures.

The corpus sweep is the pass pipeline's smoke test: every file under `tests/`,
`examples/` and `std/` must lift, promote and optimize, and still verify.

```sh
for f in tests/*.oskl examples/*.oskl; do ./build/oskelc --emit-ir --slots "$f" > /dev/null; done
find std -name '*.oskl' -exec ./build/oskelc --emit-ir --slots {} \; > /dev/null
```

`--slots` runs the whole pipeline, so it is the sweep that covers all four
passes at once; two fixtures in `tests/` are compile errors on purpose
(`148_module_private_import.oskl` and `import_short_name_conflict.oskl`), and
every other file must exit 0.

The dump is behind the same internal flag as phase 1's emitter, so a normal
compile does not build it and the shipped image is unchanged.

## 15. Phases and gates

| Phase | Deliverable | Gate |
|---|---|---|
| 0 | `perf record` on the 35 s lowering (BACKLOG §6 item 68) and a runtime profile of `classes`/`arrays` | **done for the lowering**: `gprof` named two quadratic passes, both fixed, 35 847 ms -> 1 722 ms with a byte-identical object (§6 #68 is closed). The runtime half of the profile is still open. |
| 1a | the lift + the verifier + `--emit-ir`, memory SSA, no emitter | **done**: every fixture in `tests/`, `examples/` and `std/` lifts and verifies (`ir_test`, `emit_ir`); 342 600 lines of IR for `native_build_ui.oskl` in 1.1 s |
| 1b | `mem2reg` and `phi` construction (**done**, §12.1), the clean-up pass of §12.2 (**done**: 18.5% of the corpus's promoted instructions, 527 484 copies), the slot form of §13.1 (**done**: no phi reaches an emitter, so no merge point needs copy-order logic), then a 1:1 x86-64 emitter behind an internal flag (**the scalar slice is done**, §13.3, **the collection slice**, §13.4, **the closure slice**, §13.5, **the variadic slice**, §13.6, **and the runtime slice**, §13.7) | `mem2reg`, `optimize` and `demotePhis`: every fixture in `tests/`, `examples/` and `std/` promotes, optimizes, demotes and re-verifies (`--slots` on the whole corpus), with the captured-local, phi, nil-materialization, impure-instruction, critical-edge and entry-phi shapes pinned in `ir_test`. The emitter: `ir_emitter.<fixture>` over eleven fixtures (scalars, collections, closures and their cells, variadic protos, `args()`/unbound class methods, nested control flow, the four iterables, the string and collection method surfaces, structural equality, the `At` pair) with the VM, the bytecode image and the IR image byte for byte, and a Windows image compared against the bytecode one entry by entry (§13.8); `message_parity`, `builtin_catalogue`, `method_parity` green (the last one now also reads the x86-64 binder tables) **The corpus is gated too**, and since §13.10 it is the *escape* that needs the twin: the default run of every entry of `oskel_aot_parity_fixtures` is the IR, and `oskel.build_binary_bytecode_<fixture>` is the same `tests/build_binary.cmake` run with `OSKEL_BYTECODE_EMIT=1` -- same stdin, arguments, run limits, link mode and expected exit code -- so a fixture that joins the corpus joins both gates and they cannot drift. The harness asserts on stderr that the run used the emitter it asked for, in both directions, because two identical runs prove nothing when the env plumbing breaks. 156 twins today (147 freestanding, the hosted `memSize()` case and `args()`, the row the runtime slice added), plus the IR's own twins for the two shapes outside the corpus. The images are *not* byte-identical and are not required to be: the IR path is a separate lowering, and on a seven-fixture sample it produces 10.1% fewer bytes overall (`160_std_collection_containers` -15.9%, `58_classes` -4.2%, `03_control` +7.8%, `01_basics` +4.6%), which is the optimization debt phase 3 has to close, not a contract. |
| 1b+ | the emitter lowers the optimized form (§12.2: `arith` 201.7 -> 132.8 ms, 155 twins green) | **done**: the pass is in `irFunctionOf`, behind no flag |
| 2 | port the passes of §12 one by one, delete the bytecode version | parity plus no benchmark regression. **In progress**: the class row is back at parity (§13.11: `classes` 64.7 -> 17.5 ms against the bytecode image's 17.2) and the comparison row is closed (§12.8: `arith` 48.2 -> 25.0 ms, `fib` 12.7 -> 11.1), so two of the flip's regressions are gone; what remains before the deletion is the rest of the bytecode emitter's fast-path list (concat chains, the integer fast path, promoted loops, direct calls, the `push` inline, the range-loop header) |
| 3 | allocator, LICM, DCE, fusion, scalar unboxing | `fib` <= 15 ms (the item 42 target, **met**: 11.1), `arrays` <= 4 ms, `arith` not worse than 12.4 ms, `classes` <= 30 ms (**met**: 16.6). The first item is the allocator: after §12.8-§12.10 `arith`'s body is 16 instructions per iteration and six of them are the carried pair's slot traffic, which only a home for a demoted phi removes |
| 4 | arm64 and WASM consume the same IR | one place per optimization; arm64 stops starting from the slow baseline |
| 5 | the type system (item 42/43) as an IR consumer | separate: this is where `classes` closes |

## 16. Acceptance criteria

* `fib` <= 15 ms, `arrays` <= 4 ms, `arith` not worse than 12.4 ms, `classes`
  <= 30 ms, on the checked-in benchmark harness.
* Lowering time no worse than today's 1.6 s on `native_build_ui.oskl`; the two
  quadratic passes of §6 #68 are the baseline, not a budget.
* Every parity fixture green, plus the message, builtin and method parity
  checks, and `--emit-ir` produces a dump the verifier accepts for every one of
  them.
* One emitter shared by at least two backends before the work is called done.
* No VM change and no `.oskc` version bump.

## 17. Risks

| Risk | Mitigation |
|---|---|
| Error text or position diverges | the message fixtures already exist; extend them per IR instruction that may raise |
| Arena semantics regress | effects of §7 plus the arena fixtures |
| ABI contracts (arena registers, callback save sets, Win64 shadow space, arm64 `x18`/`x9`-`x17`) get hidden by the IR | the IR declares per-helper clobbers; the emitters keep owning them |
| Compile time grows | phase 0 first; SSA with dominators, not a per-consumer dataflow |
| Byte-identity tests | phase 1 gate: reproduce or re-baseline explicitly, never "de paso" |
| Scope | the IR is AOT-only (then the JIT); the VM is untouched, the same shape as PHASE 14.15-14.17 |

## 18. Non-goals

* No new bytecode opcode, no superinstruction, no `.oskc` change.
* No speculative specialization and no deoptimization: the AOT has no profile
  and no OSR, which is why this IR is far cheaper than a JIT's.
* No external library in the default path.
* No second parser and no AST round-trip.

## 19. The mandatory checklist

* New lexer token: **no**.
* New AST node: **no**.
* New parser rule: **no**.
* New bytecode opcode: **no, and it must stay that way**.
* 1:1 / 1:2 machine mapping: restated per IR instruction (1-3 instructions or
  one call), as §13.
* VM logic: **none**, deliberately.
* Compiler logic: a new stage `Bytecode -> IR -> emitter`, with a verifier.
* AOT support: this is the AOT; arm64 and WASM join in phase 4.
* Platforms: Linux, Windows, macOS; x86-64 first, then arm64 and WASM. No
  user-visible surface, so no editor or packaging change.

**What the escape signed up for.** A lifted fixture is run through the escape
too, so the bytecode emitter's own optimisations are on the hook for the whole
corpus -- and one of them was wrong. `promotedLoops` plans a value per
*register* (`docs/aot-ir.md` §12.6's predecessor), so a local the body declares
(`let x = i * 2`) or assigns from a folded constant (`x = 7`, `let y = 7`) got no
value at all: `DECLLOCAL` and `SETLOCAL` from a `LOADK` wrote nothing the next
`GETLOCAL` read, and the loop then accumulated a stale value -- or, when the
declaration was never read, never advanced its counter and did not terminate.
Both shapes are now refused by `promotedLoops` (the loop keeps the unpromoted
path, which is correct), and `tests/native_build_loop_local.oskl` pins them
through the VM, the IR image and the escape; its two images carry a `TIMEOUT`
because the defect's symptom is a hang, not a wrong number.
