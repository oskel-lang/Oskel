#pragma once

#include <cstdint>
#include <string>
#include <vector>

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
 * explicit `Load`/`Store`. That is the input `mem2reg` (docs/aot-ir.md §12)
 * promotes to value SSA with phis; building the promotion into the lift would
 * hide the slot reuse the analysis exists to prove.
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
  RegAddr,       // results[0] = address of register `imm`
  LocalAddr,     // results[0] = address of local cell `imm`
  Load,          // results[0] = *operands[0]
  Store,         // *operands[1] = operands[0]
  ConstInt,      // results[0] = imm
  ConstDouble,   // results[0] = fimm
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
  MemberGet,     // results[0] = operands[0].`text`
  MemberSet,     // operands[0].`text` = operands[1]
  Call,          // results[0] = operands[0](operands[1..])  (imm: argc)
  Closure,       // results[0] = closure of child proto `imm`
  Iter,          // results[0..3] = item, value, done, cursor of operands[0]
  In,            // results[0] = operands[0] in operands[1]
  ArenaMark,     // results[0] = the arena cursor
  ArenaRelease,  // rewind the arena to operands[0]
  Ret,           // return operands[0]
  Halt,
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
};

struct Module {
  std::string name;
  std::vector<Function> functions;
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

/** The textual dump `oskelc --emit-ir` writes. */
std::string dump(const Module& module);

/**
 * The dominator tree of one function, by block index.
 *
 * Exposed because every pass of §12 needs it and because the verifier's
 * dominance rule is the same computation; `idom[b]` is `b` for the entry block.
 */
struct Dominators {
  std::vector<int> idom;
  std::vector<std::vector<int>> children;  // dominator tree, children of each block
  bool dominates(int a, int b) const;
};

Dominators computeDominators(const Function& function);

}  // namespace oskel::native::ir
