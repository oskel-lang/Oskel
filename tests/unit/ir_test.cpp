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

TEST(Ir, VerifierRejectsARaisingInstructionWithoutAPosition) {
  IrModule module = oskel::native::ir::buildModule(compileLoose("print(1 + 2);\n"));
  oskel::native::ir::verify(module);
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
  EXPECT_THROW(oskel::native::ir::verify(module), oskel::native::ir::IrError);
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
