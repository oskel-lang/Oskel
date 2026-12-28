#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "native/value.h"

#include "bytecode.h"

namespace oskel::native::ir {

/**
 * The AOT backend's own intermediate representation (docs/aot-ir.md).
 *
 * It sits between `Bytecode` and the machine-code emitters and nothing else
 * reads it: the VM, the `.oskc` format and the parity contract are untouched.
 * `oskelc --emit-ir` prints it, which is how the lift is inspected and tested
 * before an emitter consumes it.
 *
 * The form the builder produces is *memory SSA*: every bytecode register and
 * every local cell is one address value, and the traffic through it is an
 * explicit `Load`/`Store`. That is the input `promote` (docs/aot-ir.md §12)
 * turns into value SSA with phis; building the promotion into the lift would
 * hide the slot reuse the analysis exists to prove.
 *
 * The pipeline is `buildModule` -> `verify` -> `promote` -> `verify`, and
 * `--emit-ir [--promote]` prints either end of it.
 */

/** A value's type. `Dyn` is the boxed `{tag, payload}` pair, `Addr` a slot. */
enum class Type : std::uint8_t { Dyn, Addr, Int, Double, Bool, Nil, Str };

const char* typeName(Type type);

/**
 * The instruction vocabulary.
 *
 * It is semantic, not a renaming of `OpCode`: `ADD` becomes `Bin(Add)` and a
 * `GETTABLE` with a constant name becomes `MemberGet`, so the emitter reads
 * *what* the program does. Every bytecode opcode has a home here -- the lift is
 * total, which is what lets the verifier assert the whole corpus.
 */
enum class Op : std::uint8_t {
  RegAddr,    // results[0] = address of register `imm`
  LocalAddr,  // results[0] = address of local cell `imm`
  /**
   * results[0] = address of promotion slot `imm`. A slot is storage no bytecode
   * instruction named: `promote` creates them for the values it keeps in a slot
   * (`demotePhis` does it for every phi), and the numbering is its own space.
   */
  SlotAddr,
  Load,   // results[0] = *operands[0]
  Store,  // *operands[1] = operands[0]
  /**
   * operands[0] binds a *fresh* cell for local `imm`. The local is captured by
   * a child closure, so it lives in a 16-byte arena cell the closure shares
   * rather than in the frame; a later `Store` through the same address writes
   * into that cell. Keeping declaration and assignment apart is what makes a
   * loop body that re-declares the variable shadow the binding an earlier
   * closure captured, which is exactly what the bytecode's `DECLLOCAL` does.
   */
  DeclLocal,
  ConstInt,     // results[0] = imm
  ConstDouble,  // results[0] = fimm
  /**
   * results[0] = a `float`: the tag says so even though the payload is
   * binary64, because every engine holds a `float` widened to a double and
   * `type()` reports the declared width. Lifting it to `ConstDouble` would
   * make the emitter tag it `double`.
   */
  ConstFloat,
  ConstStr,      // results[0] = text
  ConstBool,     // results[0] = imm != 0
  ConstNil,      // results[0] = nil
  Move,          // results[0] = operands[0]
  Bin,           // results[0] = operands[0] <imm: BinOp> operands[1]
  Un,            // results[0] = <imm: UnaryOp>(operands[0])
  Cmp,           // results[0] = operands[0] <imm: CmpOp> operands[1]
  LoadGlobal,    // results[0] = global `text`
  StoreGlobal,   // global `text` = operands[0]   (imm: GlobalWrite)
  LoadUpval,     // results[0] = upvalue `imm`
  StoreUpval,    // upvalue `imm` = operands[0]
  NewTable,      // results[0] = new table (imm 0 array / 1 map, imm2 pre-sized)
  IndexGet,      // results[0] = operands[0][operands[1]]
  IndexSet,      // operands[0][operands[1]] = operands[2]
  MemberGet,     // results[0] = operands[0].`text`; imm != 0 when a call consumes it
  MemberSet,     // operands[0].`text` = operands[1]
  Call,          // results[0] = operands[0](operands[1..])  (imm: argc)
  Closure,       // results[0] = closure of child proto `imm`
  Iter,          // results[0..3] = item, value, done, cursor of operands[0]
  In,            // results[0] = operands[0] in operands[1]
  ArenaMark,     // results[0] = the arena cursor
  ArenaRelease,  // rewind the arena to operands[0]
  Ret,           // return operands[0]
  Halt,
  /**
   * results[0] = the value the slot held on the edge each predecessor takes,
   * one operand per predecessor in `predecessors(block)` order. Only
   * `promote` creates one, and only at the top of a block.
   */
  Phi,
  /**
   * results[0] = the argument `imm` of the frame's entry. `promote` replaces
   * the parameter registers with it: before promotion a parameter is a slot
   * the caller filled, and after it the slot is gone.
   */
  Param,
  Br,      // imm = target block
  CondBr,  // operands[0] ? imm : imm2
};

const char* opName(Op op);

/** The arithmetic and bitwise operators `Bin` carries. */
enum class BinOp : std::uint8_t { Add, Sub, Mul, Div, Mod, Pow, Band, Bor, Bxor, Shl, Shr };
const char* binOpName(BinOp op);

/** The comparisons `Cmp` carries. */
enum class CmpOp : std::uint8_t { Eq, Ne, Lt, Le, Gt, Ge };
const char* cmpOpName(CmpOp op);

/** One SSA value. A value is defined exactly once, by one instruction. */
struct Value {
  Type type = Type::Dyn;
  int defBlock = -1;
  int defIndex = -1;  // index of the defining instruction inside `defBlock`
};

struct Inst {
  Op op = Op::Halt;
  std::vector<int> operands;  // value ids, in evaluation order
  std::vector<int> results;   // value ids; `Iter` has four, most have one
  std::int64_t imm = 0;
  std::int64_t imm2 = 0;
  double fimm = 0.0;
  std::string text;
  /**
   * The bytecode instruction this came from, and its position. `--emit-ir`
   * prints both, so a dump is comparable with `--dump-liveness` line by line
   * and a verifier error names a place in the source.
   */
  std::uint32_t bc = 0;
  int line = 0;
  int col = 0;
  /**
   * True when the instruction can raise a runtime error the program observes
   * through `pcall`. An optimization may not move one across another (§7), and
   * the emitter publishes its position before it runs (§8).
   */
  bool mayRaise = false;
};

struct Block {
  std::string label;
  std::vector<Inst> insts;
};

struct Function {
  std::string name;
  int numParams = 0;
  bool variadic = false;
  std::vector<Block> blocks;
  std::vector<Value> values;
  /** Value ids of the parameter registers, in declaration order. */
  std::vector<int> params;
  /**
   * Local cells a child proto captures, so their identity is observable: a
   * closure holds the cell, and promoting the slot would leave the closure
   * reading storage nothing writes. Sorted, unique.
   */
  std::vector<int> capturedLocals;
};

struct Module {
  std::string name;
  std::vector<Function> functions;
  /** Set by `promote`, so a dump says which form it printed. */
  bool promoted = false;
  /** Set by `optimize`, which requires the promoted form. */
  bool optimized = false;
  /** Set by `demotePhis`, which requires the promoted form. */
  bool slotForm = false;
};

/** A lift or verification failure, with the place it happened. */
struct IrError {
  std::string message;
  std::string function;
  std::string block;
  std::uint32_t bc = 0;
};

/**
 * Lifts the chunk to the IR, root proto first, then every child proto in
 * declaration order. Throws `IrError` when the bytecode cannot be lifted (a
 * branch outside the code, a constant of the wrong kind, a register outside the
 * frame).
 */
Module buildModule(const Bytecode& root);

/**
 * Checks the structural invariants: one terminator per block and only at the
 * end, branch targets inside the function, every operand defined, every value
 * defined once, every definition dominating its uses, an address operand where
 * a load/store expects one, and a source position on every instruction that may
 * raise. Throws `IrError` on the first violation.
 *
 * A block no edge reaches is accepted: the compiler emits a dead epilogue after
 * a `return`, and every definition dominates it vacuously. A pass drops it.
 */
void verify(const Module& module);

/**
 * Checks the cached definition site of every value: `values[i].defBlock` and
 * `values[i].defIndex` must name the instruction whose `results` contains `i`.
 * A pass that adds, removes or reorders instructions and does not call `reindex`
 * leaves the site stale, and a later fold that reads a value's definition
 * through it acts on whatever instruction slid into the slot. `verify` runs
 * this as part of its own checks, and every pass also runs it under
 * `#ifndef NDEBUG`, so a pass that forgets `reindex` fails a debug build
 * instead of mis-compiling a release one. Throws `IrError` on the first
 * violation.
 */
void verifyDefinitionSites(const Function& function);

/** The textual dump `oskelc --emit-ir` writes. */
std::string dump(const Module& module);

/**
 * Drops the blocks no edge from the entry reaches and renumbers what is left,
 * so a dump does not carry the dead epilogue the compiler emits after a
 * `return`. Nothing in such a block can execute.
 */
void dropUnreachableBlocks(Function& function);

/**
 * Drops the values whose defining instruction a pass removed and renumbers the
 * rest, so the `verify` rule "every value is defined exactly once" still holds.
 */
void compactValues(Function& function);

/**
 * Recomputes every value's definition site from the block list. A pass that
 * adds, removes or reorders instructions calls this before `verify`, which is
 * what keeps `Value::defBlock`/`defIndex` from going stale.
 */
void reindex(Function& function);

/**
 * `mem2reg` (docs/aot-ir.md §12): turns every address slot nothing outside the
 * function can observe into SSA values, inserting `Phi` where the value depends
 * on which edge was taken, and replaces the parameter registers with `Param`.
 *
 * A slot is promoted when it has at least one store and -- for a local -- no
 * child proto captures it. A load with no reaching store reads `nil`, which is
 * what the VM's frame holds, so the promotion materializes it rather than
 * keeping the slot.
 *
 * The function is left verifiable: `verify` accepts the result, and a slot that
 * is still an address is one a closure or the caller can see.
 */
void promote(Module& module);

/**
 * The first clean-up pass over the promoted form (docs/aot-ir.md §12):
 * constant folding, copy propagation and dead-code elimination, to a fixed
 * point, then `compactValues` and `reindex`.
 *
 * Nothing here is allowed to change observable behaviour, so every rule is the
 * runtime's own: an `int` operation folds with the wrapping arithmetic the VM
 * uses and a division by zero (or `INT64_MIN / -1`) is left alone rather than
 * folded into the value the guard produces; `!x` folds on a constant because
 * only `false` and `nil` are falsy; a `Move` becomes the value it copies; and
 * an instruction is dropped only when its result is unused, it cannot raise and
 * it is on the pure list (a constant, a `Move`, a `Cmp`, a `Un` or a `Phi`), so
 * no allocation and no side effect disappears.
 *
 * `module` must already be promoted; a function with no phis and no slots is
 * accepted as it is.
 */
void optimize(Module& module);

/**
 * The type proof (`docs/aot-ir.md` §12.4): refines a `Dyn` value to `Int`,
 * `Bool`, `Nil`, `Double` or `Str` when every definition that can reach it
 * produces that type, so an emitter may specialize on the answer.
 *
 * Only `Dyn` is ever replaced, and `Addr` never is, so a load or a store through
 * an address still names storage. `Dyn` therefore means "not proven", never
 * "any": an unannotated parameter and a helper's answer stay `Dyn`, which is the
 * rule the language's type system states and the reason a backend must have a
 * proof before it specializes.
 *
 * In the slot form the proof has to reach through the slots `demotePhis`
 * created: a promotion slot's type is the type of *every* value stored into it,
 * and `x = x + 1` types the slot from a store whose value reads the same slot.
 * The pass answers that cycle by starting each slot at `Int` -- the optimistic
 * answer -- and narrowing until nothing changes, so a slot nothing proves ends
 * up `Dyn`.
 */
void refineTypes(Module& module);

/**
 * How many promotion slots a function may keep in a callee-saved register. The
 * x86-64 frame saves `rbx` and `r12` and nothing else -- `rbp` is the file base,
 * `r13`/`r14` the arena cursor and end, `r15` the global table -- so a value that
 * has to survive a helper call can only live in one of those two. The number
 * belongs to the analysis, not to an emitter: the emitter maps index 0 to `rbx`
 * and 1 to `r12`.
 */
inline constexpr std::size_t kMaxHomedSlots = 2;

/**
 * Plans the promotion slots the emitter keeps in a callee-saved register
 * (`docs/aot-ir.md` §12.5): a `SlotAddr` value whose every store is `Int`, whose
 * slot some `Load` reads and whose every load follows a store on every path, in
 * slot order, at most `kMaxHomedSlots` of them.
 *
 * Answers, per value, the callee-saved index (0, 1) or -1, so a value that is
 * not a homed address answers -1. The type proof must have run (`refineTypes`)
 * and the phis must be gone (`demotePhis`): before the demotion a phi carries
 * the value and no slot does.
 *
 * A homed slot's register holds the payload and nothing else -- the tag is the
 * proof -- so a load of it is one `mov` and a store is one `mov`, with no memory
 * traffic at all. The registers are the same two the value plan's upper tier
 * uses, so an emitter must ask `planValueRegisters(function, homes)` for the
 * value plan and let this one take them first.
 */
std::vector<int> planSlotHomes(const Function& function);

/**
 * The home of the slot a `Load` value *is*, or -1 when the value is not one
 * (docs/aot-ir.md §12.5). A homed slot keeps its payload and nothing else in
 * the register, so a load from it is the register itself: the emitter's
 * `placeOf` answers that register and the `Load` row emits nothing.
 *
 * `planSlotHomes` only homes a slot every one of whose loads is read through
 * `placeOf`, which is what makes the answer sound; `planValueRegisters` does
 * not give such a value a register of its own.
 */
int coalescedLoadHome(const Function& function, const std::vector<int>& slotHomes, int value);

/**
 * How many registers the value register plan may use (`docs/aot-ir.md` §12.6).
 * The pool is `r9`, `r10`, `r11`, `rbx` and `r12`: the int arithmetic and
 * comparison bodies own `rax`/`rdx` (result) and `rdi`/`rsi`/`rcx` (operand
 * pairs), `r8` carries a helper selector and a third argument, and
 * `rbp`/`r13`/`r14`/`r15` belong to the frame, the arena and the globals. The
 * last two are callee-saved, so a body that uses them asks the prologue to save
 * the pair (`FrameInfo::savesLoopRegs`); the root chunk pushes them anyway.
 */
inline constexpr std::size_t kMaxValueRegisters = 5;

/**
 * SSA liveness over the function's CFG: for every block, which values are live
 * at its entry (`liveIn`) or its exit (`liveOut`). One row per block, one column
 * per value, `1` when live.
 */
struct Liveness {
  std::vector<std::vector<char>> liveIn;
  std::vector<std::vector<char>> liveOut;

  bool liveInAt(std::size_t block, int value) const;
  bool liveOutAt(std::size_t block, int value) const;
};

Liveness computeLiveness(const Function& function);

/**
 * Plans the values that live in a caller-saved register instead of their frame
 * slot (`docs/aot-ir.md` §12.6): a value the type proof types (`Int` or `Bool`)
 * whose whole **live range** lies in blocks that emit no call and touch none of
 * the pool -- an instruction outside that allow-list clobbers a caller-saved
 * register, so the value has to stay in its slot.
 *
 * Answers, per value, the register index (0..kMaxValueRegisters-1) or -1. Two
 * values that are live in one block never share a register. The type proof must
 * have run (`refineTypes`): an unproven value has no tag to imply, and the
 * register form stores only the payload.
 */
std::vector<int> planValueRegisters(const Function& function);

/**
 * The same plan, with the registers `planSlotHomes` already took removed from
 * the pool: a homed slot answers index 3 (`rbx`) or 4 (`r12`) of this plan's
 * numbering, so a value never lands on a register a slot's payload lives in.
 */
std::vector<int> planValueRegisters(const Function& function,
                                    const std::vector<int>& slotHomes);

/**
 * Phi elimination (`docs/aot-ir.md` §13.1): every `Phi` becomes a promotion
 * slot, a `Load` at the top of its block and a `Store` at the end of each
 * predecessor, so what is left is a form an emitter can translate one
 * instruction at a time. A critical edge (`CondBr` into a block with phis) is
 * split, because the stores belong to one edge and not to the block.
 *
 * The stores read `Value`s and write distinct slots, so the parallel-assignment
 * problem a machine lowering usually has -- copy order, and a temporary for a
 * swap -- does not arise: an SSA value never changes. A phi with one operand,
 * or with every operand the same value, is replaced by that operand instead.
 *
 * `module` must already be promoted; the result verifies and carries no `Phi`.
 */
void demotePhis(Module& module);

/**
 * Where the emitter homes a function's values (docs/aot-ir.md §13.2): one
 * 16-byte slot each, addressed from `rbp`, plus the outgoing argument window a
 * `Call` needs contiguous.
 *
 * The offsets are computed here and nowhere else, so no emitter writes `* 16`:
 * the boxed layout has one owner (`native/value.h`, which this derives from) and
 * the frame arithmetic has this one.
 */
struct FrameLayout {
  /** Values homed in the frame, one slot each. */
  std::size_t slots = 0;
  /** Slots reserved below them for the widest `Call`'s arguments. */
  std::size_t window = 0;
  /** Slots plus window, in bytes: a multiple of 16. */
  std::size_t bytes = 0;
  /**
   * The offset of a value's slot from `rbp`, which is negative: a value is at
   * `[rbp + offset(value)]` for its tag and `+ 8` for its payload.
   *
   * @param value the value id, `0` for the first.
   * @return the offset of the slot's first byte.
   */
  int offset(int value) const;
};

/**
 * Lays out one function's frame: one slot per value, plus the widest `Call`'s
 * argument window, rounded up to 16 bytes so a prologue that is
 * `push rbp; mov rbp, rsp; sub rsp, N` keeps `rsp` aligned at every call.
 *
 * @param function the function in the slot form.
 * @return the frame's slot count, window and byte size.
 */
FrameLayout layoutFrame(const Function& function);

/**
 * The dominator tree of one function, by block index.
 *
 * Exposed because every pass of §12 needs it and because the verifier's
 * dominance rule is the same computation; `idom[b]` is `b` for the entry block.
 */
struct Dominators {
  std::vector<int> idom;
  std::vector<std::vector<int>> children;  // dominator tree, children of each block
  /**
   * Whether `a` dominates `b`, for block indices.
   *
   * A block no edge reaches has no idom, and it is answered `true`: every block
   * dominates an unreachable one vacuously. That is deliberate -- the lift can
   * leave a block the compiler emitted after a `return`, and refusing its
   * operands would reject a correct function -- and it is safe because the
   * emitter drops such a block before it allocates. Do not read a `true` here
   * as "this block executes after `a`"; for reachable blocks it is the ordinary
   * dominator relation.
   */
  bool dominates(int a, int b) const;
};

Dominators computeDominators(const Function& function);

}  // namespace oskel::native::ir
