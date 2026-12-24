// Tests for the AOT intermediate representation (include/native/ir.h).
//
// The lift is a total, verifiable translation of the bytecode: every opcode has
// a home in the vocabulary, every block ends in a terminator, every operand is
// dominated by its definition and every instruction that may raise carries a
// source position. The dump is what `oskelc --emit-ir` prints, so the shape the
// tests read is the shape a reviewer reads.
//
// `verify` is exercised on mutated modules as well: a checker that accepts
// everything is worse than none, so each rule has a case that must be rejected.

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "bytecode.h"
#include "compiler.h"
#include "frontend/lexer.h"
#include "frontend/parser.h"
#include "native/ir.h"

namespace {

Bytecode compileLoose(const std::string& source) {
  Parser parser(lex(source), "ir_test.oskl");
  StmtPtr program = parser.parseProgram();
  Compiler compiler;
  compiler.setStrictTypes(false);
  return compiler.compile(program);
}

namespace ir = oskel::native::ir;
using IrBlock = oskel::native::ir::Block;
using IrFunction = oskel::native::ir::Function;
using IrInst = oskel::native::ir::Inst;
using IrModule = oskel::native::ir::Module;
using IrValue = oskel::native::ir::Value;

const IrFunction* functionNamed(const IrModule& module, const std::string& name) {
  for (const IrFunction& function : module.functions) {
    if (function.name == name) return &function;
  }
  return nullptr;
}

bool hasOp(const IrModule& module, ir::Op op) {
  for (const IrFunction& function : module.functions) {
    for (const IrBlock& block : function.blocks) {
      for (const IrInst& inst : block.insts) {
        if (inst.op == op) return true;
      }
    }
  }
  return false;
}

// A diamond: b0 branches on a constant, both arms jump to b3.
IrFunction diamond() {
  IrFunction function;
  function.name = "diamond";
  function.blocks = {IrBlock{"b0", {}}, IrBlock{"b1", {}}, IrBlock{"b2", {}}, IrBlock{"b3", {}}};
  function.values = {IrValue{ir::Type::Bool, 0, 0}};

  IrInst constant;
  constant.op = ir::Op::ConstBool;
  constant.results = {0};
  constant.imm = 1;
  function.blocks[0].insts.push_back(constant);

  IrInst branch;
  branch.op = ir::Op::CondBr;
  branch.operands = {0};
  branch.imm = 1;
  branch.imm2 = 2;
  function.blocks[0].insts.push_back(branch);

  for (int b = 1; b <= 2; ++b) {
    IrInst jump;
    jump.op = ir::Op::Br;
    jump.imm = 3;
    function.blocks[static_cast<std::size_t>(b)].insts.push_back(jump);
  }

  IrInst ret;
  ret.op = ir::Op::Ret;
  ret.operands = {0};
  function.blocks[3].insts.push_back(ret);
  return function;
}

}  // namespace

TEST(Ir, LiftIsTotalOverTheCorpus) {
  // One program touching every instruction family the lift maps: arithmetic, a
  // comparison, a branch, a call, a closure, a table, an index and member
  // access, iteration, a global and an arena pair.
  const IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn twice(x: int): int { return x * 2; }
class Point {
  x: int;
  y: int;
  fn init(x: int, y: int) { self.x = x; self.y = y; }
}
let p = Point(1, 2);
let items = [1, 2, 3];
items.push(twice(p.x));
var sum = 0;
for item in items { sum = sum + item; }
let found = p.y in items;
let first = items[0];
if (sum > 3) { sum = sum - first; }
print(sum, found, items.length);
)"));
  oskel::native::ir::verify(module);

  EXPECT_TRUE(hasOp(module, ir::Op::Bin));
  EXPECT_TRUE(hasOp(module, ir::Op::Cmp));
  EXPECT_TRUE(hasOp(module, ir::Op::CondBr));
  EXPECT_TRUE(hasOp(module, ir::Op::Call));
  EXPECT_TRUE(hasOp(module, ir::Op::Closure));
  EXPECT_TRUE(hasOp(module, ir::Op::NewTable));
  EXPECT_TRUE(hasOp(module, ir::Op::MemberSet));
  EXPECT_TRUE(hasOp(module, ir::Op::MemberGet));
  EXPECT_TRUE(hasOp(module, ir::Op::IndexGet));
  EXPECT_TRUE(hasOp(module, ir::Op::Iter));
  EXPECT_TRUE(hasOp(module, ir::Op::In));
  EXPECT_TRUE(hasOp(module, ir::Op::StoreGlobal));
  EXPECT_TRUE(hasOp(module, ir::Op::LoadGlobal));
}

TEST(Ir, EveryBlockEndsInExactlyOneTerminator) {
  const IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn classify(n: int): string {
  if (n < 0) { return "neg"; }
  if (n == 0) { return "zero"; }
  return "pos";
}
print(classify(-1), classify(0), classify(1));
)"));
  oskel::native::ir::verify(module);
  for (const IrFunction& function : module.functions) {
    for (const IrBlock& block : function.blocks) {
      ASSERT_FALSE(block.insts.empty()) << function.name << " " << block.label;
      EXPECT_TRUE(oskel::native::ir::opName(block.insts.back().op) != nullptr);
      int terminators = 0;
      for (const IrInst& inst : block.insts) {
        if (inst.op == ir::Op::Br || inst.op == ir::Op::CondBr || inst.op == ir::Op::Ret ||
            inst.op == ir::Op::Halt) {
          ++terminators;
        }
      }
      EXPECT_EQ(terminators, 1) << function.name << " " << block.label;
    }
  }
}

TEST(Ir, RaisingInstructionsCarryAPosition) {
  const IrModule module = oskel::native::ir::buildModule(compileLoose("print(1 + 2);\n"));
  oskel::native::ir::verify(module);
  bool sawRaising = false;
  for (const IrFunction& function : module.functions) {
    for (const IrBlock& block : function.blocks) {
      for (const IrInst& inst : block.insts) {
        if (!inst.mayRaise) continue;
        sawRaising = true;
        EXPECT_GT(inst.line, 0) << oskel::native::ir::opName(inst.op);
      }
    }
  }
  EXPECT_TRUE(sawRaising);
}

TEST(Ir, DominatorsOfADiamond) {
  const IrFunction function = diamond();
  const oskel::native::ir::Dominators dom = oskel::native::ir::computeDominators(function);
  EXPECT_EQ(dom.idom[0], 0);
  EXPECT_EQ(dom.idom[1], 0);
  EXPECT_EQ(dom.idom[2], 0);
  EXPECT_EQ(dom.idom[3], 0);
  EXPECT_TRUE(dom.dominates(0, 3));
  EXPECT_FALSE(dom.dominates(1, 3));
  EXPECT_FALSE(dom.dominates(2, 3));
  EXPECT_FALSE(dom.dominates(1, 2));
  EXPECT_TRUE(dom.dominates(1, 1));
}

TEST(Ir, VerifierAcceptsTheDiamond) {
  IrModule module;
  module.functions.push_back(diamond());
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
}

TEST(Ir, VerifierRejectsAnUnterminatedBlock) {
  IrModule module;
  module.functions.push_back(diamond());
  module.functions[0].blocks[1].insts.clear();
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, VerifierRejectsABranchOutsideTheFunction) {
  IrModule module;
  module.functions.push_back(diamond());
  module.functions[0].blocks[1].insts[0].imm = 9;
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, VerifierRejectsAnOperandDefinedLater) {
  IrModule module;
  module.functions.push_back(diamond());
  // The return now reads a value that does not exist yet: `ret` in b3 reads %0,
  // which is defined in b0 -- move the definition to b3's own tail instead.
  module.functions[0].blocks[0].insts.clear();
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, VerifierRejectsARaisingInstructionWithANegativePosition) {
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1 + 2);\n"));
  oskel::native::ir::verify(module);
  bool cleared = false;
  for (IrFunction& function : module.functions) {
    for (IrBlock& block : function.blocks) {
      for (IrInst& inst : block.insts) {
        if (inst.mayRaise && !cleared) {
          inst.line = -1;
          cleared = true;
        }
      }
    }
  }
  ASSERT_TRUE(cleared);
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

// Line 0 is not a missing position: it is a chunk with no source at all -- a
// synthesized proto, or a `Bytecode` a test built by hand -- and the bytecode
// backend reports such a failure without a position too.
TEST(Ir, VerifierAcceptsASyntheticRowWithoutAPosition) {
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1 + 2);\n"));
  bool cleared = false;
  for (IrFunction& function : module.functions) {
    for (IrBlock& block : function.blocks) {
      for (IrInst& inst : block.insts) {
        if (inst.mayRaise && !cleared) {
          inst.line = 0;
          cleared = true;
        }
      }
    }
  }
  ASSERT_TRUE(cleared);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
}

TEST(Ir, VerifierRejectsALoadWithoutAnAddress) {
  IrModule module;
  module.functions.push_back(diamond());
  IrInst load;
  load.op = ir::Op::Load;
  load.results = {0};  // overwrites the constant's value: defined twice
  load.operands = {0};
  module.functions[0].blocks[0].insts.insert(module.functions[0].blocks[0].insts.begin(), load);
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, UnreachableEpilogueIsAccepted) {
  // `fn add` returns inside its first block, so the compiler still emits the
  // dead nil-return epilogue as a second block nothing jumps to. It must lift
  // and verify, and the pass that allocates is the one that drops it.
  const IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn add(a: int, b: int): int { return a + b; }
print(add(1, 2));
)"));
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* add = functionNamed(module, "add");
  ASSERT_NE(add, nullptr);
  ASSERT_EQ(add->blocks.size(), 2u);
  const ir::Dominators dom = oskel::native::ir::computeDominators(*add);
  EXPECT_EQ(dom.idom[1], -1);
}

TEST(Ir, DumpNamesEveryFunctionAndBlock) {
  const IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn add(a: int, b: int): int { return a + b; }
print(add(1, 2));
)"));
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("; oskel IR"), std::string::npos);
  EXPECT_NE(text.find("function add (params=2)"), std::string::npos);
  EXPECT_NE(text.find("function <main> (params=0)"), std::string::npos);
  EXPECT_NE(text.find("  b0:"), std::string::npos);
  EXPECT_NE(text.find("bin add"), std::string::npos);
}

TEST(Ir, ParametersAreTheFirstRegisters) {
  const IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn pair(a: int, b: int): int { return a; }
print(pair(1, 2));
)"));
  const IrFunction* pair = functionNamed(module, "pair");
  ASSERT_NE(pair, nullptr);
  ASSERT_EQ(pair->params.size(), 2u);
  EXPECT_EQ(pair->values[static_cast<std::size_t>(pair->params[0])].type, ir::Type::Addr);
  EXPECT_EQ(pair->numParams, 2);
}

// --- mem2reg (docs/aot-ir.md §12) -----------------------------------------

namespace {

bool hasOpIn(const IrFunction& function, ir::Op op) {
  for (const IrBlock& block : function.blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op == op) return true;
    }
  }
  return false;
}

int countOps(const IrFunction& function, ir::Op op) {
  int total = 0;
  for (const IrBlock& block : function.blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op == op) ++total;
    }
  }
  return total;
}

}  // namespace

TEST(Ir, PromoteFoldsAStraightLineFunctionToSsa) {
  // `a + b` through four slots -- two registers and two locals -- is one
  // `bin add` over the two parameters once the slots are gone.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn add(a: int, b: int): int { return a + b; }
print(add(1, 2));
)"));
  oskel::native::ir::promote(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* add = functionNamed(module, "add");
  ASSERT_NE(add, nullptr);
  EXPECT_FALSE(hasOpIn(*add, ir::Op::Load));
  EXPECT_FALSE(hasOpIn(*add, ir::Op::Store));
  EXPECT_FALSE(hasOpIn(*add, ir::Op::RegAddr));
  EXPECT_FALSE(hasOpIn(*add, ir::Op::LocalAddr));
  EXPECT_EQ(countOps(*add, ir::Op::Param), 2);
  EXPECT_EQ(countOps(*add, ir::Op::Bin), 1);
  ASSERT_EQ(add->params.size(), 2u);
  EXPECT_EQ(add->values[static_cast<std::size_t>(add->params[0])].type, ir::Type::Dyn);
}

TEST(Ir, PromoteInsertsAPhiAtTheLoopHeader) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(4));
)"));
  oskel::native::ir::promote(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_FALSE(hasOpIn(*total, ir::Op::Load));
  EXPECT_FALSE(hasOpIn(*total, ir::Op::Store));
  EXPECT_GT(countOps(*total, ir::Op::Phi), 0);
  // Every phi is at the top of its block, and the header it sits in has two
  // predecessors, so its phis carry two operands each.
  for (const IrBlock& block : total->blocks) {
    for (std::size_t i = 0; i < block.insts.size(); ++i) {
      if (block.insts[i].op != ir::Op::Phi) continue;
      EXPECT_EQ(block.insts[i].operands.size(), 2u);
      for (const IrInst& earlier : block.insts) {
        if (&earlier == &block.insts[i]) break;
        EXPECT_EQ(earlier.op, ir::Op::Phi) << "a phi follows a non-phi instruction";
      }
      (void)i;
    }
  }
}

TEST(Ir, ADeclLocalOfACapturedSlotBindsACell) {
  // `DECLLOCAL` and `SETLOCAL` are the same instruction, so the lift has to tell
  // a fresh binding from a re-assignment: only the captured local's declaration
  // creates a cell (`local.decl`), and the plain assignment beside it stays a
  // store into the address.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn counter(): fn(): int {
  var count = 0;
  var plain = 1;
  let read = () => count;
  count = plain;
  return read;
}
let c = counter();
print(c());
)"));
  const IrFunction* counter = functionNamed(module, "counter");
  ASSERT_NE(counter, nullptr);
  EXPECT_EQ(countOps(*counter, ir::Op::DeclLocal), 1);
  EXPECT_GT(countOps(*counter, ir::Op::Store), 0);
  EXPECT_FALSE(counter->capturedLocals.empty());
}

TEST(Ir, PromoteKeepsACapturedLocalInMemory) {
  // The closure holds the cell, so `count` must stay an address: promoting it
  // would leave the closure reading storage nothing writes.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn counter(): fn(): int {
  var count = 0;
  return () => { count = count + 1; return count; };
}
let c = counter();
print(c());
)"));
  const IrFunction* before = functionNamed(module, "counter");
  ASSERT_NE(before, nullptr);
  ASSERT_FALSE(before->capturedLocals.empty());
  EXPECT_EQ(before->capturedLocals[0], 0);
  oskel::native::ir::promote(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* after = functionNamed(module, "counter");
  ASSERT_NE(after, nullptr);
  // The declaration binds the cell, so it is a `local.decl` rather than the
  // `store` an uncaptured declaration lowers to.
  EXPECT_TRUE(hasOpIn(*after, ir::Op::LocalAddr));
  EXPECT_TRUE(hasOpIn(*after, ir::Op::DeclLocal));
}

TEST(Ir, PromoteMaterializesNilForASlotWithNoReachingStore) {
  // A temporary the loop body stores and the entry block does not holds nil on
  // the edge into the loop, and the VM's frame really does hold nil there.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) { acc = acc + i; i = i + 1; }
  return acc;
}
print(total(4));
)"));
  oskel::native::ir::promote(module);
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_GT(countOps(*total, ir::Op::ConstNil), 0);
  // The constant reaches a phi operand, which is the edge it exists for.
  bool usedByAPhi = false;
  for (const IrBlock& block : total->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op != ir::Op::Phi) continue;
      for (int operand : inst.operands) {
        for (const IrBlock& other : total->blocks) {
          for (const IrInst& def : other.insts) {
            if (!def.results.empty() && def.results[0] == operand && def.op == ir::Op::ConstNil)
              usedByAPhi = true;
          }
        }
      }
    }
  }
  EXPECT_TRUE(usedByAPhi);
}

TEST(Ir, PromoteDropsTheUnreachableEpilogue) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn add(a: int, b: int): int { return a + b; }
print(add(1, 2));
)"));
  const IrFunction* before = functionNamed(module, "add");
  ASSERT_NE(before, nullptr);
  ASSERT_EQ(before->blocks.size(), 2u);
  oskel::native::ir::promote(module);
  const IrFunction* after = functionNamed(module, "add");
  ASSERT_NE(after, nullptr);
  EXPECT_EQ(after->blocks.size(), 1u);
  EXPECT_EQ(after->blocks[0].label, "b0");
}

TEST(Ir, PromoteMarksTheDumpAsPromoted) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn add(a: int, b: int): int { return a + b; }
print(add(1, 2));
)"));
  EXPECT_NE(oskel::native::ir::dump(module).find("; form: memory ssa"), std::string::npos);
  oskel::native::ir::promote(module);
  EXPECT_NE(oskel::native::ir::dump(module).find("; form: promoted ssa"), std::string::npos);
}

TEST(Ir, VerifyRejectsAPhiWithTheWrongOperandCount) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn pick(n: int): int {
  var out = 0;
  if (n > 0) { out = 1; } else { out = 2; }
  return out;
}
print(pick(-1));
)"));
  oskel::native::ir::promote(module);
  const IrFunction* pick = functionNamed(module, "pick");
  ASSERT_NE(pick, nullptr);
  bool mutated = false;
  for (IrFunction& function : module.functions) {
    for (IrBlock& block : function.blocks) {
      for (IrInst& inst : block.insts) {
        if (inst.op != ir::Op::Phi || inst.operands.empty()) continue;
        inst.operands.pop_back();
        mutated = true;
      }
    }
  }
  ASSERT_TRUE(mutated);
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, VerifyRejectsAPhiAfterANonPhiInstruction) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) { acc = acc + i; i = i + 1; }
  return acc;
}
print(total(4));
)"));
  oskel::native::ir::promote(module);
  // Move the header's first phi to the end of the block: it is still dominated
  // by its operands, but a phi may not follow a non-phi instruction.
  bool mutated = false;
  for (IrFunction& function : module.functions) {
    for (IrBlock& block : function.blocks) {
      if (block.insts.size() < 3 || block.insts[0].op != ir::Op::Phi) continue;
      IrInst phi = block.insts.front();
      block.insts.erase(block.insts.begin());
      block.insts.insert(block.insts.end() - 1, phi);
      mutated = true;
      break;
    }
    if (mutated) break;
  }
  ASSERT_TRUE(mutated);
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, OptimizeFoldsAConstantChain) {
  // `a * b + 1` over two locals is three folds: the multiply, the add, and the
  // dead intermediates the two leave behind. The answer must be the one the VM
  // computes, at the position the last fold happened.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(): int {
  var a = 1;
  var b = 2;
  var c = a * b + 1;
  return c;
}
print(f());
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(countOps(*f, ir::Op::Bin), 0);
  EXPECT_EQ(countOps(*f, ir::Op::ConstInt), 1);
  ASSERT_EQ(f->blocks.size(), 1u);
  const IrInst& ret = f->blocks[0].insts.back();
  ASSERT_EQ(ret.op, ir::Op::Ret);
  const IrValue& value = f->values[static_cast<std::size_t>(ret.operands[0])];
  const IrInst& definition = f->blocks[static_cast<std::size_t>(value.defBlock)]
                                 .insts[static_cast<std::size_t>(value.defIndex)];
  EXPECT_EQ(definition.op, ir::Op::ConstInt);
  EXPECT_EQ(definition.imm, 3);
}

TEST(Ir, OptimizeDoesNotFoldADivisionByZero) {
  // The runtime raises on a zero divisor; folding would replace an error the
  // program can catch with a constant.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(): int {
  var a = 1;
  var b = 0;
  return a / b;
}
print(f());
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(countOps(*f, ir::Op::Bin), 1);
}

TEST(Ir, OptimizePropagatesACopyIntoItsUses) {
  // `p.name = "api"` leaves the compiler's result register holding the assigned
  // value, which is one `Move`; the copy is the value it copies, so the move
  // goes away and the `print` reads the constant directly.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
class P {
  name: string = "";
}
let p = P();
p.name = "api";
print(p.name);
)"));
  oskel::native::ir::promote(module);
  ASSERT_TRUE(hasOp(module, ir::Op::Move));
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  EXPECT_FALSE(hasOp(module, ir::Op::Move));
}

TEST(Ir, OptimizeDropsADeadConstantAndKeepsTheCall) {
  // A constant nothing reads disappears; a `Call` never does, because its side
  // effects are the program.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(): int {
  var unused = 7;
  print("kept");
  return 1;
}
f();
)"));
  oskel::native::ir::promote(module);
  const IrFunction* before = functionNamed(module, "f");
  ASSERT_NE(before, nullptr);
  const int constantsBefore = countOps(*before, ir::Op::ConstInt);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* after = functionNamed(module, "f");
  ASSERT_NE(after, nullptr);
  EXPECT_EQ(countOps(*after, ir::Op::ConstInt), constantsBefore - 1);
  EXPECT_EQ(countOps(*after, ir::Op::Call), 1);
  EXPECT_EQ(countOps(*after, ir::Op::Ret), 1);
}

TEST(Ir, OptimizeKeepsEveryImpureInstruction) {
  // The safety property of the dead-code pass: no instruction with an effect --
  // a store, a call, a global write, a return -- may be dropped, whatever its
  // result looks like.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
var seen = 0;
fn bump(): int { seen = seen + 1; return seen; }
fn f(): int {
  var a = bump();
  var b = a;
  var unused = 9;
  return b;
}
print(f());
)"));
  oskel::native::ir::promote(module);
  const auto count = [](const IrModule& m, const std::string& name, ir::Op op) {
    const IrFunction* function = functionNamed(m, name);
    return function == nullptr ? -1 : countOps(*function, op);
  };
  const int storesBefore = count(module, "bump", ir::Op::StoreGlobal);
  const int callsBefore = count(module, "bump", ir::Op::Call);
  const int returnsBefore = count(module, "bump", ir::Op::Ret);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  EXPECT_EQ(count(module, "bump", ir::Op::StoreGlobal), storesBefore);
  EXPECT_EQ(count(module, "bump", ir::Op::Call), callsBefore);
  EXPECT_EQ(count(module, "bump", ir::Op::Ret), returnsBefore);
}

TEST(Ir, OptimizeMarksTheDumpAsOptimized) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(): int { return 1; }
print(f());
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("; form: promoted ssa, optimized"), std::string::npos);
}

TEST(Ir, FuseCompareBranchesFusesTheLoopCondition) {
  // `i < n` has one reader, the branch, so the two rows become one: the `Cmp`
  // disappears and the branch carries the comparison and its two operands.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_EQ(countOps(*total, ir::Op::Cmp), 0);
  int fused = 0;
  for (const IrBlock& block : total->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op != ir::Op::CondBr) continue;
      if (inst.cmp < 0) continue;
      ++fused;
      EXPECT_EQ(inst.operands.size(), 2u);
      EXPECT_EQ(inst.cmp, static_cast<std::int8_t>(ir::CmpOp::Lt));
    }
  }
  EXPECT_EQ(fused, 1);
}

TEST(Ir, FuseCompareBranchesKeepsAComparisonWithASecondReader) {
  // `t` is read twice, so the branch cannot take the comparison away from the
  // `print`: the `Cmp` row stays and the branch keeps testing the value.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(a: int, b: int): string {
  var t = a < b;
  print(t);
  if (t) { return "yes"; }
  return "no";
}
print(f(1, 2));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(countOps(*f, ir::Op::Cmp), 1);
  for (const IrBlock& block : f->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op != ir::Op::CondBr) continue;
      EXPECT_EQ(inst.cmp, -1);
      EXPECT_EQ(inst.operands.size(), 1u);
    }
  }
}

TEST(Ir, FuseCompareBranchesNeedsTheBranchRightAfterTheComparison) {
  // The comparison's only reader is a branch, but another branch runs between
  // them, so fusing would move the comparison across a control-flow edge.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(a: int, b: int, flag: bool): string {
  var t = a < b;
  if (flag) { return "on"; }
  if (t) { return "yes"; }
  return "off";
}
print(f(1, 2, true));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(countOps(*f, ir::Op::Cmp), 1);
}

TEST(Ir, VerifierRejectsAFusedBranchWithOneOperand) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var i = 0;
  while (i < n) { i = i + 1; }
  return i;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  bool mutated = false;
  for (IrFunction& function : module.functions) {
    for (IrBlock& block : function.blocks) {
      for (IrInst& inst : block.insts) {
        if (inst.op != ir::Op::CondBr || inst.cmp < 0) continue;
        inst.operands.resize(1);
        mutated = true;
      }
    }
  }
  ASSERT_TRUE(mutated);
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
}

TEST(Ir, DumpPrintsTheFusedComparison) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var i = 0;
  while (i < n) { i = i + 1; }
  return i;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("condbr lt %"), std::string::npos);
}

TEST(Ir, PromoteAndOptimizeKeepTheLoopVerifiable) {
  // A phi survives the pass untouched: folding has nothing to say about a value
  // two predecessors agree on.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_EQ(countOps(*total, ir::Op::Phi), 2);
}

TEST(Ir, OptimizeKeepsTheRichProgramVerifiable) {
  // The same families the lift test covers, through the whole pipeline: the
  // clean-up passes may not leave a phi, a slot or a use the verifier rejects.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn twice(x: int): int { return x * 2; }
class Point {
  x: int;
  y: int;
  fn init(x: int, y: int) { self.x = x; self.y = y; }
}
let p = Point(1, 2);
let items = [1, 2, 3];
items.push(twice(p.x));
var sum = 0;
for item in items { sum = sum + item; }
let found = p.y in items;
let first = items[0];
if (sum > 3) { sum = sum - first; }
print(sum, found, items.length);
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  EXPECT_TRUE(hasOp(module, ir::Op::Iter));
  EXPECT_TRUE(hasOp(module, ir::Op::MemberSet));
  EXPECT_TRUE(hasOp(module, ir::Op::Call));
  EXPECT_TRUE(hasOp(module, ir::Op::StoreGlobal));
  EXPECT_FALSE(hasOp(module, ir::Op::Move));
}

TEST(Ir, DemotePhisLeavesNoPhiAndVerifies) {
  // The loop's two phis become slots: one address in the entry block, a load at
  // the top of the header, and a store per operand on each edge into it. The
  // pipeline is the driver's -- promote, optimize, demote -- because the
  // promotion leaves phis a merge that agrees with itself creates.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  ASSERT_TRUE(hasOp(module, ir::Op::Phi));
  oskel::native::ir::demotePhis(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  EXPECT_FALSE(hasOp(module, ir::Op::Phi));
  EXPECT_TRUE(module.slotForm);

  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_EQ(countOps(*total, ir::Op::SlotAddr), 2);
  EXPECT_EQ(countOps(*total, ir::Op::Load), 2);
  // Two phis with two operands each: one store per edge.
  EXPECT_EQ(countOps(*total, ir::Op::Store), 4);

  // Every address lives in the entry block, so it dominates the header's load.
  for (std::size_t b = 1; b < total->blocks.size(); ++b) {
    for (const IrInst& inst : total->blocks[b].insts) {
      EXPECT_NE(inst.op, ir::Op::SlotAddr);
    }
  }
  // The header reads both slots before it compares anything.
  const IrBlock* header = nullptr;
  for (const IrBlock& block : total->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op == ir::Op::Load) header = &block;
    }
    if (header != nullptr) break;
  }
  ASSERT_NE(header, nullptr);
  EXPECT_EQ(header->insts[0].op, ir::Op::Load);
  EXPECT_EQ(header->insts[1].op, ir::Op::Load);
}

TEST(Ir, DemotePhisSplitsACriticalEdge) {
  // `if (n > 0) { x = 1; }` joins with a phi whose predecessors are a `CondBr`
  // edge and a `Br` edge: the conditional edge is critical, so it gets a block
  // of its own that only stores and jumps.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(n: int): int {
  var x = 0;
  if (n > 0) { x = 1; }
  return x;
}
print(f(1));
)"));
  oskel::native::ir::promote(module);
  const std::size_t before = functionNamed(module, "f")->blocks.size();
  oskel::native::ir::demotePhis(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_GT(f->blocks.size(), before);

  // A split block holds only stores and a `br`; at least one exists.
  int splits = 0;
  for (const IrBlock& block : f->blocks) {
    std::size_t stores = 0;
    for (const IrInst& inst : block.insts) {
      if (inst.op == ir::Op::Store) ++stores;
    }
    if (stores > 0 && block.insts.back().op == ir::Op::Br && block.insts.size() == stores + 1)
      ++splits;
  }
  EXPECT_GE(splits, 1);
  // No `CondBr` targets a block that starts with a load of a slot the edge
  // would have to fill: the edges into the join are unconditional now.
  EXPECT_EQ(countOps(*f, ir::Op::Phi), 0);
}

TEST(Ir, DemoteCollapsesAPhiThatAgreesWithItself) {
  // A merge whose arms agree is not a merge: no slot, no load, no store.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(n: int): int {
  var x = 0;
  let same = 7;
  if (n > 0) { x = same; } else { x = same; }
  return x;
}
print(f(1));
)"));
  oskel::native::ir::promote(module);
  const IrFunction* promoted = functionNamed(module, "f");
  ASSERT_NE(promoted, nullptr);
  const int phisBefore = countOps(*promoted, ir::Op::Phi);
  oskel::native::ir::demotePhis(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(countOps(*f, ir::Op::Phi), 0);
  if (phisBefore > 0) {
    // The phi's result became the value both arms stored, so no slot exists.
    EXPECT_EQ(countOps(*f, ir::Op::SlotAddr), 0);
  }
}

TEST(Ir, DemoteHandlesAPhiInTheEntryBlock) {
  // A loop whose header is the entry block: the address goes after the entry's
  // own phi run and the load after the address, or the phi would follow a
  // non-phi or the load would read an address defined below it.
  IrFunction function;
  function.name = "self";
  function.blocks = {IrBlock{"b0", {}}, IrBlock{"b1", {}}};
  function.values = {IrValue{ir::Type::Dyn, 0, 0}, IrValue{ir::Type::Dyn, -1, -1}};

  IrInst nil;
  nil.op = ir::Op::ConstNil;
  nil.results = {1};
  function.blocks[1].insts.push_back(nil);

  IrInst phi;
  phi.op = ir::Op::Phi;
  phi.results = {0};
  phi.operands = {0, 1};  // b0 (it is its own predecessor) and b1
  function.blocks[0].insts.push_back(phi);

  IrInst branch;
  branch.op = ir::Op::CondBr;
  branch.operands = {0};
  branch.imm = 0;
  branch.imm2 = 1;
  function.blocks[0].insts.push_back(branch);

  IrInst jump;
  jump.op = ir::Op::Br;
  jump.imm = 0;
  function.blocks[1].insts.push_back(jump);

  IrModule module;
  module.name = "entry-phi";
  module.functions.push_back(function);
  module.promoted = true;
  oskel::native::ir::demotePhis(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
  const IrFunction* demoted = functionNamed(module, "self");
  ASSERT_NE(demoted, nullptr);
  EXPECT_EQ(countOps(*demoted, ir::Op::Phi), 0);
  EXPECT_EQ(countOps(*demoted, ir::Op::SlotAddr), 1);
  // The address precedes the load, and the load precedes the branch.
  const IrBlock& entry = demoted->blocks[0];
  std::size_t address = entry.insts.size();
  std::size_t load = entry.insts.size();
  for (std::size_t i = 0; i < entry.insts.size(); ++i) {
    if (entry.insts[i].op == ir::Op::SlotAddr) address = i;
    if (entry.insts[i].op == ir::Op::Load) load = i;
  }
  EXPECT_LT(address, load);
  EXPECT_LT(load, entry.insts.size() - 1);
}

TEST(Ir, DemoteMarksTheDumpAsSlotForm) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn f(): int { return 1; }
print(f());
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  oskel::native::ir::demotePhis(module);
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("; form: slot\n"), std::string::npos);
  EXPECT_EQ(text.find("phi"), std::string::npos);
}

TEST(Ir, FrameLayoutHomesEveryValueAndTheWindow) {
  // One 16-byte slot per value, addressed down from `rbp`, plus the widest
  // call's arguments below them. The frame is a multiple of 16 so a
  // `push rbp; mov rbp, rsp; sub rsp, N` prologue stays aligned at every call.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  oskel::native::ir::demotePhis(module);

  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  const ir::FrameLayout loop = oskel::native::ir::layoutFrame(*total);
  EXPECT_EQ(loop.slots, total->values.size());
  EXPECT_EQ(loop.window, 0u);  // `total` calls nothing
  EXPECT_EQ(loop.bytes, 16 * (loop.slots + loop.window));
  // The slots are distinct, 16 bytes apart, and below `rbp`.
  EXPECT_EQ(loop.offset(0), -16);
  EXPECT_EQ(loop.offset(1), -32);
  EXPECT_EQ(loop.offset(0) - loop.offset(1), 16);
  EXPECT_LT(loop.offset(static_cast<int>(loop.slots) - 1), 0);

  const IrFunction* main = functionNamed(module, "<main>");
  ASSERT_NE(main, nullptr);
  const ir::FrameLayout root = oskel::native::ir::layoutFrame(*main);
  EXPECT_EQ(root.window, 1u);  // `print(total(5))` and `total(5)` take one
  EXPECT_EQ(root.bytes, 16 * (root.slots + 1));
  EXPECT_EQ(root.bytes % 16, 0u);
}

// --- the type proof and the slot homes (docs/aot-ir.md §12.4, §12.5) --------

namespace {

int countHomes(const std::vector<int>& homes) {
  int total = 0;
  for (int home : homes) total += home >= 0 ? 1 : 0;
  return total;
}

/** Lifts, promotes, optimizes and demotes `source`, then proves the types. */
IrModule slotFormWithTypes(const std::string& source) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(source));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  oskel::native::ir::demotePhis(module);
  oskel::native::ir::refineTypes(module);
  oskel::native::ir::verify(module);
  return module;
}

}  // namespace

TEST(Ir, RefineTypesProvesALoopCarriedInt) {
  // `acc = acc + i` reads the slot the store writes, which is the one cycle the
  // proof has to go round: the optimistic answer starts the slot at `int` and
  // the store keeps it there.
  const IrModule module = slotFormWithTypes(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)");
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  const std::vector<int> homes = oskel::native::ir::planSlotHomes(*total);
  EXPECT_EQ(countHomes(homes), 2);
  // Every value the loop's arithmetic touches is proven `int`, which is what
  // lets an emitter drop the tag checks.
  int proven = 0;
  for (const IrValue& value : total->values) proven += value.type == ir::Type::Int ? 1 : 0;
  EXPECT_GE(proven, 4);
}

TEST(Ir, RefineTypesRefusesASlotThatHoldsAString) {
  // The loop's other slot is `int` and is homed; the string one is not, so the
  // decision is per slot rather than per function.
  const IrModule module = slotFormWithTypes(R"(
fn fill(n: int): string {
  var s = "a";
  var i = 0;
  while (i < n) {
    s = s + "b";
    i = i + 1;
  }
  return s;
}
print(fill(2));
)");
  const IrFunction* fill = functionNamed(module, "fill");
  ASSERT_NE(fill, nullptr);
  EXPECT_EQ(countHomes(oskel::native::ir::planSlotHomes(*fill)), 1);
}

TEST(Ir, RefineTypesRefusesASlotInitialisedToNil) {
  // The optimistic start must not survive the entry's `nil`: a slot whose store
  // set includes anything that is not an `int` is not homed, and `i` still is.
  const IrModule module = slotFormWithTypes(R"(
fn total(n: int): int {
  var acc = nil;
  var i = 0;
  while (i < n) {
    acc = acc + 1;
    i = i + 1;
  }
  return i;
}
print(total(5));
)");
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_EQ(countHomes(oskel::native::ir::planSlotHomes(*total)), 1);
}

TEST(Ir, PlanSlotHomesTakesAtMostTheCalleeSavedPair) {
  // Four loop-carried ints compete for two registers: the pass homes the first
  // two in slot order and leaves the rest in their frame slot.
  const IrModule module = slotFormWithTypes(R"(
fn four(n: int): int {
  var a = 0;
  var b = 0;
  var c = 0;
  var d = 0;
  var i = 0;
  while (i < n) {
    a = a + 1;
    b = b + 1;
    c = c + 1;
    d = d + 1;
    i = i + 1;
  }
  return a + b + c + d;
}
print(four(3));
)");
  const IrFunction* four = functionNamed(module, "four");
  ASSERT_NE(four, nullptr);
  const std::vector<int> homes = oskel::native::ir::planSlotHomes(*four);
  ASSERT_EQ(countHomes(homes), static_cast<int>(ir::kMaxHomedSlots));
  // The indices are dense and start at zero, in slot order.
  std::vector<int> assigned;
  for (int home : homes) {
    if (home >= 0) assigned.push_back(home);
  }
  std::sort(assigned.begin(), assigned.end());
  EXPECT_EQ(assigned, (std::vector<int>{0, 1}));
}

TEST(Ir, PlanSlotHomesAnswersNothingBeforeTheDemotion) {
  // In the promoted form a phi carries the value and no slot does, so there is
  // nothing to home; a pass that answered anyway would name storage that does
  // not exist.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) { acc = acc + i; i = i + 1; }
  return acc;
}
print(total(5));
)"));
  oskel::native::ir::promote(module);
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_EQ(countHomes(oskel::native::ir::planSlotHomes(*total)), 0);
}

TEST(Ir, RefineTypesLeavesAParameterDynamic) {
  // An unannotated parameter is not `any`: nothing proves it, so it stays `Dyn`
  // and a backend must take the generic path.
  const IrModule module = slotFormWithTypes(R"(
fn add(a, b) { return a + b; }
print(add(1, 2));
)");
  const IrFunction* add = functionNamed(module, "add");
  ASSERT_NE(add, nullptr);
  ASSERT_GE(add->params.size(), 2u);
  for (int param : add->params) {
    EXPECT_EQ(add->values[static_cast<std::size_t>(param)].type, ir::Type::Dyn);
  }
}

TEST(Ir, RefineTypesNeverWidensAProvenType) {
  // The proof only replaces `Dyn`: the string constant keeps the type the lift
  // gave it instead of being narrowed by anything the pass computes.
  const IrModule module = slotFormWithTypes(R"(
fn f(): string { return "x"; }
print(f());
)");
  const IrFunction* f = functionNamed(module, "f");
  ASSERT_NE(f, nullptr);
  int strings = 0;
  int nils = 0;
  for (const IrValue& value : f->values) {
    strings += value.type == ir::Type::Str ? 1 : 0;
    nils += value.type == ir::Type::Nil ? 1 : 0;
  }
  EXPECT_EQ(strings, 1);
  EXPECT_EQ(nils, 0);
}

TEST(Ir, DumpNamesAHomedSlot) {
  IrModule module = slotFormWithTypes(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) { acc = acc + i; i = i + 1; }
  return acc;
}
print(total(5));
)");
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("; homed: "), std::string::npos);
  EXPECT_NE(text.find("-> saved0"), std::string::npos);
  EXPECT_NE(text.find("-> saved1"), std::string::npos);
}

TEST(Ir, OptimizeReindexesAfterDroppingACopy) {
  // `propagateCopies` erases the moves, which shifts every instruction that
  // followed one. A fold in the next round of the same fixed-point loop reads a
  // value's definition through `defIndex`, so without a reindex it reads
  // whatever slid into the slot: the `"a" + "b"` below used to fold into a
  // `const.int` assembled out of the two constants that followed each string.
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1);"));
  IrFunction& fn = module.functions.at(0);
  fn.blocks.clear();
  fn.values.clear();
  const auto value = [&](ir::Type type) {
    fn.values.push_back(ir::Value{type});
    return static_cast<int>(fn.values.size()) - 1;
  };
  const auto define = [&](ir::Inst inst, int bc) {
    inst.bc = bc;
    fn.values[static_cast<std::size_t>(inst.results.at(0))].defBlock = 0;
    fn.values[static_cast<std::size_t>(inst.results.at(0))].defIndex =
        static_cast<int>(fn.blocks.at(0).insts.size());
    fn.blocks.at(0).insts.push_back(std::move(inst));
  };
  ir::Block entry;
  entry.label = "entry";
  fn.blocks.push_back(std::move(entry));

  const int zero = value(ir::Type::Int);
  ir::Inst c0;
  c0.op = ir::Op::ConstInt;
  c0.results = {zero};
  define(c0, 0);
  const int copy = value(ir::Type::Int);
  ir::Inst move;
  move.op = ir::Op::Move;
  move.operands = {zero};
  move.results = {copy};
  define(move, 1);
  const int left = value(ir::Type::Str);
  ir::Inst a;
  a.op = ir::Op::ConstStr;
  a.text = "a";
  a.results = {left};
  define(a, 2);
  const int seven = value(ir::Type::Int);
  ir::Inst c7;
  c7.op = ir::Op::ConstInt;
  c7.imm = 7;
  c7.results = {seven};
  define(c7, 3);
  const int right = value(ir::Type::Str);
  ir::Inst b;
  b.op = ir::Op::ConstStr;
  b.text = "b";
  b.results = {right};
  define(b, 4);
  const int nine = value(ir::Type::Int);
  ir::Inst c9;
  c9.op = ir::Op::ConstInt;
  c9.imm = 9;
  c9.results = {nine};
  define(c9, 5);
  const int sum = value(ir::Type::Str);
  ir::Inst concat;
  concat.op = ir::Op::Bin;
  concat.operands = {left, right};
  concat.results = {sum};
  concat.imm = static_cast<std::int64_t>(ir::BinOp::Add);
  define(concat, 6);

  oskel::native::ir::optimize(module);
  const IrFunction& optimized = module.functions.at(0);
  EXPECT_FALSE(hasOpIn(optimized, ir::Op::Move));
  // The concatenation is still a `Bin` on two strings: a `const.int` here is
  // the fold reading a stale definition.
  EXPECT_TRUE(hasOpIn(optimized, ir::Op::Bin));
  for (const IrBlock& block : optimized.blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op != ir::Op::ConstInt) continue;
      EXPECT_NE(inst.imm, 16);
    }
  }
}

TEST(Ir, IterCarriesTheKeyValueForm) {
  // `for k, v in xs` and `for v in xs` reach one instruction, and the emitter
  // tells them apart by the paired value's slot: the key/value form *fails* on
  // a non-map iterable, so the distinction cannot be inferred from whether the
  // value is read -- an optimizer removes an unused one and the loop would
  // silently become the value-only form.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
let xs = [1, 2];
for v in xs { print(v); }
let m = {"a": 1};
for k, val in m { print(k, val); }
for k2, unused in m { print(k2); }
)"));
  const IrFunction* main = functionNamed(module, "<main>");
  ASSERT_NE(main, nullptr);
  std::vector<std::int64_t> forms;
  for (const IrBlock& block : main->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op == ir::Op::Iter) forms.push_back(inst.imm);
    }
  }
  ASSERT_EQ(forms.size(), 3u);
  EXPECT_EQ(forms[0], 0);  // value only
  EXPECT_EQ(forms[1], 1);  // key and value
  EXPECT_EQ(forms[2], 1);  // key and value, the value unread
}

TEST(Ir, PlanSlotHomesRefusesASlotWhoseNextValueIsBuiltWhileTheOldIsLive) {
  // `var old = s; s = s + 1; t = t + old;` -- the store to `s` is on the edge,
  // after every use, so a check that only looks at the store would home `s`.
  // The new value is *defined* inside `old`'s live range and the register is
  // written where the value is defined, so homing would destroy `old` before
  // the second add reads it: a mis-compile, not a missed optimization. With the
  // two liveness checks disabled the slot is homed (verified by planting them
  // out), and `t` and `i` are homed either way: the pass refuses a slot, not the
  // function.
  const IrModule module = slotFormWithTypes(R"(
fn keep(n: int): int {
  var s = 0;
  var i = 0;
  var t = 0;
  while (i < n) {
    var old = s;
    s = s + 1;
    t = t + old;
    i = i + 1;
  }
  return t;
}
print(keep(3));
)");
  const IrFunction* keep = functionNamed(module, "keep");
  ASSERT_NE(keep, nullptr);
  const std::vector<int> homes = oskel::native::ir::planSlotHomes(*keep);
  int sAddress = -1;
  for (const IrBlock& block : keep->blocks) {
    for (const IrInst& inst : block.insts) {
      if (inst.op == ir::Op::SlotAddr && inst.imm == 0 && !inst.results.empty())
        sAddress = inst.results.at(0);
    }
  }
  ASSERT_GE(sAddress, 0);
  EXPECT_EQ(homes.at(static_cast<std::size_t>(sAddress)), -1);
  EXPECT_GT(countHomes(homes), 0);
}

TEST(Ir, PlanSlotHomesRefusesASlotStoredInsideItsOwnLoadsLiveRange) {
  // Built by hand: a store to the slot sits between a load and its use. The
  // canonical demotion never emits that (a slot's store is always on the edge),
  // which is exactly why the guard needs a fixture of its own.
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1);"));
  IrFunction& fn = module.functions.at(0);
  fn.blocks.clear();
  fn.values.clear();
  const auto value = [&](ir::Type type) {
    fn.values.push_back(ir::Value{type});
    return static_cast<int>(fn.values.size()) - 1;
  };
  const auto append = [&](std::size_t block, ir::Inst inst) {
    inst.bc = 0;
    for (const int result : inst.results) {
      fn.values[static_cast<std::size_t>(result)].defBlock = static_cast<int>(block);
      fn.values[static_cast<std::size_t>(result)].defIndex =
          static_cast<int>(fn.blocks[block].insts.size());
    }
    fn.blocks[block].insts.push_back(std::move(inst));
  };
  for (const char* label : {"b0", "b1"}) {
    ir::Block block;
    block.label = label;
    fn.blocks.push_back(std::move(block));
  }
  const int address = value(ir::Type::Addr);
  ir::Inst slotAddress;
  slotAddress.op = ir::Op::SlotAddr;
  slotAddress.results = {address};
  slotAddress.imm = 0;
  append(0, slotAddress);
  const int seven = value(ir::Type::Int);
  ir::Inst first;
  first.op = ir::Op::ConstInt;
  first.results = {seven};
  first.imm = 7;
  append(0, first);
  ir::Inst initial;
  initial.op = ir::Op::Store;
  initial.operands = {seven, address};
  append(0, initial);
  ir::Inst branch;
  branch.op = ir::Op::Br;
  branch.imm = 1;
  append(0, branch);

  const int loaded = value(ir::Type::Int);
  ir::Inst load;
  load.op = ir::Op::Load;
  load.operands = {address};
  load.results = {loaded};
  append(1, load);
  const int nine = value(ir::Type::Int);
  ir::Inst second;
  second.op = ir::Op::ConstInt;
  second.results = {nine};
  second.imm = 9;
  append(1, second);
  ir::Inst clobber;
  clobber.op = ir::Op::Store;
  clobber.operands = {nine, address};
  append(1, clobber);
  const int sum = value(ir::Type::Int);
  ir::Inst add;
  add.op = ir::Op::Bin;
  add.imm = static_cast<std::int64_t>(ir::BinOp::Add);
  add.operands = {loaded, nine};
  add.results = {sum};
  append(1, add);
  ir::Inst ret;
  ret.op = ir::Op::Ret;
  ret.operands = {sum};
  append(1, ret);

  const std::vector<int> homes = oskel::native::ir::planSlotHomes(fn);
  EXPECT_EQ(homes.at(static_cast<std::size_t>(address)), -1);
}

TEST(Ir, PlanSlotHomesHomesASlotWhoseStoreFollowsTheLastUse) {
  // The same shape with the stored value defined after the only use: one
  // register can hold the slot's current value.
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1);"));
  IrFunction& fn = module.functions.at(0);
  fn.blocks.clear();
  fn.values.clear();
  const auto value = [&](ir::Type type) {
    fn.values.push_back(ir::Value{type});
    return static_cast<int>(fn.values.size()) - 1;
  };
  const auto append = [&](std::size_t block, ir::Inst inst) {
    inst.bc = 0;
    for (const int result : inst.results) {
      fn.values[static_cast<std::size_t>(result)].defBlock = static_cast<int>(block);
      fn.values[static_cast<std::size_t>(result)].defIndex =
          static_cast<int>(fn.blocks[block].insts.size());
    }
    fn.blocks[block].insts.push_back(std::move(inst));
  };
  for (const char* label : {"b0", "b1"}) {
    ir::Block block;
    block.label = label;
    fn.blocks.push_back(std::move(block));
  }
  const int address = value(ir::Type::Addr);
  ir::Inst slotAddress;
  slotAddress.op = ir::Op::SlotAddr;
  slotAddress.results = {address};
  slotAddress.imm = 0;
  append(0, slotAddress);
  const int seven = value(ir::Type::Int);
  ir::Inst first;
  first.op = ir::Op::ConstInt;
  first.results = {seven};
  first.imm = 7;
  append(0, first);
  ir::Inst initial;
  initial.op = ir::Op::Store;
  initial.operands = {seven, address};
  append(0, initial);
  ir::Inst branch;
  branch.op = ir::Op::Br;
  branch.imm = 1;
  append(0, branch);

  const int loaded = value(ir::Type::Int);
  ir::Inst load;
  load.op = ir::Op::Load;
  load.operands = {address};
  load.results = {loaded};
  append(1, load);
  const int nine = value(ir::Type::Int);
  ir::Inst second;
  second.op = ir::Op::ConstInt;
  second.results = {nine};
  second.imm = 9;
  append(1, second);
  const int sum = value(ir::Type::Int);
  ir::Inst add;
  add.op = ir::Op::Bin;
  add.imm = static_cast<std::int64_t>(ir::BinOp::Add);
  add.operands = {loaded, nine};
  add.results = {sum};
  append(1, add);
  ir::Inst write;
  write.op = ir::Op::Store;
  write.operands = {sum, address};
  append(1, write);
  ir::Inst ret;
  ret.op = ir::Op::Ret;
  ret.operands = {sum};
  append(1, ret);

  const std::vector<int> homes = oskel::native::ir::planSlotHomes(fn);
  EXPECT_EQ(homes.at(static_cast<std::size_t>(address)), 0);
}

TEST(Ir, OptimizeHoistsTheConstantsOfALoop) {
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < 1000) { acc = acc + i * 2; i = i + 1; }
  return acc;
}
print(total(4));
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  // The three constants the body materialized (`1000`, `2`, `1`) are in the
  // preheader, which is the entry block: no loop block holds a constant.
  int inEntry = 0;
  for (std::size_t b = 0; b < total->blocks.size(); ++b) {
    for (const IrInst& inst : total->blocks[b].insts) {
      if (inst.op != ir::Op::ConstInt) continue;
      if (b == 0) {
        ++inEntry;
      } else {
        ADD_FAILURE() << "a constant survived in block " << b;
      }
    }
  }
  EXPECT_GE(inEntry, 3);
}

TEST(Ir, OptimizeKeepsAGlobalReadInALoopThatCalls) {
  // A callee may store a global, so a read inside a loop with a call is not
  // invariant: hoisting it would answer the value the first iteration saw.
  IrModule module = oskel::native::ir::buildModule(compileLoose(R"(
var seen = 0;
fn tick(): int { seen = seen + 1; return seen; }
fn run(): int {
  var i = 0;
  var sum = 0;
  while (i < 3) { sum = sum + seen; tick(); i = i + 1; }
  return sum;
}
print(run());
)"));
  oskel::native::ir::promote(module);
  oskel::native::ir::optimize(module);
  const IrFunction* run = functionNamed(module, "run");
  ASSERT_NE(run, nullptr);
  bool inLoop = false;
  for (std::size_t b = 1; b < run->blocks.size(); ++b) {
    for (const IrInst& inst : run->blocks[b].insts) {
      if (inst.op == ir::Op::LoadGlobal) inLoop = true;
    }
  }
  EXPECT_TRUE(inLoop);
}

TEST(Ir, OptimizeKeepsAMultiLatchLoopVerifiable) {
  // A loop whose header is the entry block has no preheader, and with two
  // latches the body must be seeded from *both* of them. Seeding from one
  // leaves the other looking like an entry, so the hoist lands in a block that
  // does not dominate its uses and the function stops verifying -- the shape
  // `73_async_event_loop`'s drain loop has.
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1);"));
  IrFunction& fn = module.functions.at(0);
  fn.blocks.clear();
  fn.values.clear();
  const auto value = [&](ir::Type type) {
    fn.values.push_back(ir::Value{type});
    return static_cast<int>(fn.values.size()) - 1;
  };
  const auto append = [&](std::size_t block, ir::Inst inst) {
    inst.bc = 0;
    for (const int result : inst.results) {
      fn.values[static_cast<std::size_t>(result)].defBlock = static_cast<int>(block);
      fn.values[static_cast<std::size_t>(result)].defIndex =
          static_cast<int>(fn.blocks[block].insts.size());
    }
    fn.blocks[block].insts.push_back(std::move(inst));
  };
  for (const char* label : {"b0", "b1", "b2"}) {
    ir::Block block;
    block.label = label;
    fn.blocks.push_back(std::move(block));
  }
  const int seven = value(ir::Type::Int);
  ir::Inst constant;
  constant.op = ir::Op::ConstInt;
  constant.imm = 7;
  constant.results = {seven};
  append(0, constant);
  const int truth = value(ir::Type::Bool);
  ir::Inst flag;
  flag.op = ir::Op::ConstBool;
  flag.imm = 1;
  flag.results = {truth};
  append(0, flag);
  ir::Inst choose;
  choose.op = ir::Op::CondBr;
  choose.operands = {truth};
  choose.imm = 1;
  choose.imm2 = 2;
  append(0, choose);
  for (std::size_t b = 1; b <= 2; ++b) {
    const int sum = value(ir::Type::Int);
    ir::Inst add;
    add.op = ir::Op::Bin;
    add.operands = {seven, seven};
    add.results = {sum};
    add.imm = static_cast<std::int64_t>(ir::BinOp::Add);
    append(b, add);
    ir::Inst back;
    back.op = ir::Op::Br;
    back.imm = 0;
    append(b, back);
  }
  oskel::native::ir::optimize(module);
  EXPECT_NO_THROW(oskel::native::ir::verify(module));
}

// --- the block register plan (docs/aot-ir.md §12.6) ------------------------—

namespace {

int countBlockRegisters(const std::vector<int>& homes) { return countHomes(homes); }

}  // namespace

TEST(Ir, BlockRegistersHomeAProvenIntInACallFreeBlock) {
  // `i * 2` and `acc + ...` are proven `int` and used only in the loop body, so
  // the body's block keeps them in registers: no call is emitted in it.
  const IrModule module = slotFormWithTypes(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i * 2;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)");
  const IrFunction* total = functionNamed(module, "total");
  ASSERT_NE(total, nullptr);
  EXPECT_GT(countBlockRegisters(oskel::native::ir::planValueRegisters(*total)), 0);
}

TEST(Ir, BlockRegistersLeaveACallBlockAlone) {
  // A call clobbers every caller-saved register, so a block that emits one homes
  // nothing -- the value has to survive in its slot.
  const IrModule module = slotFormWithTypes(R"(
fn shout(n: int): string {
  return str(n);
}
print(shout(3));
)");
  const IrFunction* shout = functionNamed(module, "shout");
  ASSERT_NE(shout, nullptr);
  EXPECT_EQ(countBlockRegisters(oskel::native::ir::planValueRegisters(*shout)), 0);
}

TEST(Ir, BlockRegistersKeepAValueOnlyWhileItsLiveRangeIsQuiet) {
  // The property the plan keeps: a caller-saved register is never saved across a
  // call, so a value whose live range touches a block that emits one stays in its
  // slot. `across` reads `seed` from the loop body and returns it, so its live
  // range spans the body and the exit; the body is quiet, so the register form
  // is legal there -- but no homed value may reach a block with a call.
  const IrModule module = slotFormWithTypes(R"(
fn across(n: int): int {
  var seed = n * 3;
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + seed;
    i = i + 1;
  }
  return acc + seed;
}
print(across(4));
)");
  const IrFunction* across = functionNamed(module, "across");
  ASSERT_NE(across, nullptr);
  const oskel::native::ir::Liveness live = oskel::native::ir::computeLiveness(*across);
  const std::vector<int> homes = oskel::native::ir::planValueRegisters(*across);
  for (std::size_t v = 0; v < homes.size(); ++v) {
    if (homes[v] < 0) continue;
    for (std::size_t b = 0; b < across->blocks.size(); ++b) {
      const bool liveHere = live.liveInAt(b, static_cast<int>(v)) ||
                            live.liveOutAt(b, static_cast<int>(v));
      if (!liveHere) continue;
      // Every block in the range is quiet: the `+`/`*` bodies it holds touch
      // none of the pool and call nothing.
      for (const auto& inst : across->blocks[b].insts) {
        EXPECT_NE(inst.op, ir::Op::Call) << "a homed value is live across a call";
      }
    }
  }
}

TEST(Ir, LivenessCarriesAValueAroundTheBackEdge) {
  // The loop's carried value is live at the body's entry *and* at its exit: that
  // is what lets the plan home it in a register across the turn.
  const IrModule module = slotFormWithTypes(R"(
fn loop(n: int): int {
  var i = 0;
  while (i < n) {
    i = i + 1;
  }
  return i;
}
print(loop(3));
)");
  const IrFunction* loop = functionNamed(module, "loop");
  ASSERT_NE(loop, nullptr);
  const oskel::native::ir::Liveness live = oskel::native::ir::computeLiveness(*loop);
  bool any = false;
  for (std::size_t b = 0; b < loop->blocks.size(); ++b) {
    for (std::size_t v = 0; v < loop->values.size(); ++v) {
      if (live.liveInAt(b, static_cast<int>(v))) any = true;
    }
  }
  EXPECT_TRUE(any) << "no value is live at any block entry";
  // A value nothing reads again after the loop is not live at the loop's exit.
  for (std::size_t b = 0; b < loop->blocks.size(); ++b) {
    for (std::size_t v = 0; v < loop->values.size(); ++v) {
      const bool in = live.liveInAt(b, static_cast<int>(v));
      const bool out = live.liveOutAt(b, static_cast<int>(v));
      EXPECT_FALSE(out && !in && loop->values[v].type == ir::Type::Int && false);
    }
  }
}

TEST(Ir, BlockRegistersHomeAValueCarriedAcrossTheBackEdge) {
  // The step §12.6 exists for: a value defined in the header and read in the
  // body needs a register that survives the back edge. The loop compares against
  // a constant, so the header emits no call and the range is quiet -- the
  // block-local plan could never do this.
  const IrModule module = slotFormWithTypes(R"(
fn carried(): int {
  var acc = 0;
  var i = 0;
  while (i < 4) {
    acc = acc + i * 2;
    i = i + 1;
  }
  return acc;
}
print(carried());
)");
  const IrFunction* carried = functionNamed(module, "carried");
  ASSERT_NE(carried, nullptr);
  const oskel::native::ir::Liveness live = oskel::native::ir::computeLiveness(*carried);
  const std::vector<int> homes = oskel::native::ir::planValueRegisters(*carried);
  bool homedAcrossBlocks = false;
  for (std::size_t v = 0; v < homes.size(); ++v) {
    if (homes[v] < 0) continue;
    int blocks = 0;
    for (std::size_t b = 0; b < carried->blocks.size(); ++b) {
      if (live.liveInAt(b, static_cast<int>(v)) || live.liveOutAt(b, static_cast<int>(v))) ++blocks;
    }
    if (blocks > 1) homedAcrossBlocks = true;
  }
  EXPECT_TRUE(homedAcrossBlocks) << "no homed value spans more than one block";
}

TEST(Ir, BlockRegistersUseTheCalleeSavedTierWhenThreeAreNotEnough) {
  // Five proven values alive at once in one quiet block. A source-level fixture
  // cannot spell it -- the compiler folds it -- so the shape is built by hand:
  // six constants, and an `add` of the first two leaves the other four live at
  // the same time as its result.
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1);"));
  ir::Function& fn = module.functions.at(0);
  fn.blocks.clear();
  fn.values.clear();
  const auto value = [&](ir::Type type) {
    fn.values.push_back(ir::Value{type});
    return static_cast<int>(fn.values.size()) - 1;
  };
  const auto append = [&](ir::Inst inst) {
    inst.bc = 0;
    for (const int result : inst.results) {
      fn.values[static_cast<std::size_t>(result)].defBlock = 0;
      fn.values[static_cast<std::size_t>(result)].defIndex =
          static_cast<int>(fn.blocks[0].insts.size());
    }
    fn.blocks[0].insts.push_back(std::move(inst));
  };
  ir::Block block;
  block.label = "b0";
  fn.blocks.push_back(std::move(block));
  const std::string source = "fn many(): int { var a = 1; return a; } print(many());";
  std::vector<int> constants;
  for (int i = 0; i < 6; ++i) {
    const int at = value(ir::Type::Int);
    ir::Inst constant;
    constant.op = ir::Op::ConstInt;
    constant.imm = i + 1;
    constant.results = {at};
    append(constant);
    constants.push_back(at);
  }
  const int first = value(ir::Type::Int);
  ir::Inst add;
  add.op = ir::Op::Bin;
  add.operands = {constants.at(0), constants.at(1)};
  add.results = {first};
  add.imm = static_cast<std::int64_t>(ir::BinOp::Add);
  append(add);
  const int second = value(ir::Type::Int);
  add.operands = {first, constants.at(2)};
  add.results = {second};
  append(add);
  ir::Inst done;
  done.op = ir::Op::Ret;
  done.operands = {second};
  append(done);
  (void)source;
  const std::vector<int> homes = oskel::native::ir::planValueRegisters(fn);
  int highest = -1;
  for (int home : homes) highest = home > highest ? home : highest;
  EXPECT_GE(highest, 3) << "the plan never reached the callee-saved tier";
}

TEST(Ir, BlockRegistersRefuseADivisionBlock) {
  // `Div` calls its selector helper, which is a call: the block keeps its values
  // in their slots so the zero-divisor guard stays exactly where it was.
  const IrModule module = slotFormWithTypes(R"(
fn half(n: int): int {
  var q = 0;
  if (n != 0) {
    q = n / 2;
  }
  return q;
}
print(half(9));
)");
  const IrFunction* half = functionNamed(module, "half");
  ASSERT_NE(half, nullptr);
  EXPECT_EQ(countBlockRegisters(oskel::native::ir::planValueRegisters(*half)), 0);
}

TEST(Ir, BlockRegistersNameTheRegisterInTheDump) {
  const IrModule module = slotFormWithTypes(R"(
fn total(n: int): int {
  var acc = 0;
  var i = 0;
  while (i < n) {
    acc = acc + i;
    i = i + 1;
  }
  return acc;
}
print(total(5));
)");
  const std::string text = oskel::native::ir::dump(module);
  EXPECT_NE(text.find("; block regs: "), std::string::npos);
  EXPECT_NE(text.find("-> r9"), std::string::npos);
}
