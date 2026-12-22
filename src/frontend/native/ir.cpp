#include "native/ir.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace oskel::native::ir {
namespace {

[[noreturn]] void fail(const std::string& message, const std::string& function = std::string(),
                       const std::string& block = std::string(), std::uint32_t bc = 0) {
  throw IrError{message, function, block, bc};
}

bool isTerminator(Op op) {
  return op == Op::Br || op == Op::CondBr || op == Op::Ret || op == Op::Halt;
}

/**
 * Whether the instruction can raise a runtime error the program observes
 * through `pcall`.
 *
 * A constant is image data and never fails; a load, a store, a move and the
 * two arena ops cannot fail either. Everything that reaches a runtime helper
 * that can report -- arithmetic and comparison (an operand type, a division by
 * zero), a table or member access, a call, iteration, membership, and the two
 * allocating constructors -- can.
 */
bool raisesAtRuntime(Op op) {
  switch (op) {
    case Op::Bin:
    case Op::Un:
    case Op::Cmp:
    case Op::LoadGlobal:
    case Op::StoreGlobal:
    case Op::IndexGet:
    case Op::IndexSet:
    case Op::MemberGet:
    case Op::MemberSet:
    case Op::Call:
    case Op::Closure:
    case Op::Iter:
    case Op::In:
    case Op::NewTable:
      return true;
    default:
      return false;
  }
}

/** The registers an instruction reads, in the order the operands are pushed. */
void readRegisters(const Instruction& in, std::vector<int>& out) {
  switch (in.op) {
    case OpCode::MOVE:
    case OpCode::UNOP:
    case OpCode::SETGLOBAL:
    case OpCode::DECLLOCAL:
    case OpCode::SETLOCAL:
    case OpCode::RETURN:
    case OpCode::SETUPVAL:
    case OpCode::ARENA_RELEASE:
    case OpCode::JMP_IF_FALSE:
    case OpCode::JMP_IF_TRUE:
      out.push_back(in.a);
      break;
    case OpCode::ADD:
    case OpCode::SUB:
    case OpCode::MUL:
    case OpCode::DIV:
    case OpCode::MOD:
    case OpCode::POW:
    case OpCode::BAND:
    case OpCode::BOR:
    case OpCode::BXOR:
    case OpCode::SHL:
    case OpCode::SHR:
    case OpCode::EQ:
    case OpCode::NEQ:
    case OpCode::LT:
    case OpCode::LTE:
    case OpCode::GT:
    case OpCode::GTE:
    case OpCode::IN:
      out.push_back(in.b);
      out.push_back(in.c);
      break;
    case OpCode::CALL:
      out.push_back(in.a);
      for (int i = 1; i <= in.b; ++i) out.push_back(in.a + i);
      break;
    case OpCode::GETTABLE:
      out.push_back(in.b);
      if (in.c >= 0) out.push_back(in.c);
      break;
    case OpCode::SETTABLE:
      out.push_back(in.b);
      if (in.c >= 0) out.push_back(in.c);
      out.push_back(in.a);
      break;
    case OpCode::ITER:
      out.push_back(in.b);
      out.push_back(in.c);
      break;
    default:
      break;
  }
}

/** The registers an instruction writes, in the order the results are stored. */
void writtenRegisters(const Instruction& in, std::vector<int>& out) {
  switch (in.op) {
    case OpCode::LOADK:
    case OpCode::MOVE:
    case OpCode::ADD:
    case OpCode::SUB:
    case OpCode::MUL:
    case OpCode::DIV:
    case OpCode::MOD:
    case OpCode::POW:
    case OpCode::UNOP:
    case OpCode::BAND:
    case OpCode::BOR:
    case OpCode::BXOR:
    case OpCode::SHL:
    case OpCode::SHR:
    case OpCode::EQ:
    case OpCode::NEQ:
    case OpCode::LT:
    case OpCode::LTE:
    case OpCode::GT:
    case OpCode::GTE:
    case OpCode::GETGLOBAL:
    case OpCode::GETLOCAL:
    case OpCode::CALL:
    case OpCode::CLOSURE:
    case OpCode::GETUPVAL:
    case OpCode::NEWTABLE:
    case OpCode::GETTABLE:
    case OpCode::IN:
    case OpCode::ARENA_MARK:
      out.push_back(in.a);
      break;
    case OpCode::ITER:
      out.push_back(in.a);
      if (in.d >= 0) out.push_back(in.d);
      out.push_back(in.e);
      out.push_back(in.c);
      break;
    default:
      break;
  }
}

Type constantType(const ::Value& value) {
  if (value.isNil()) return Type::Nil;
  if (value.isBool()) return Type::Bool;
  if (value.isInt()) return Type::Int;
  if (value.isFloat() || value.isDouble()) return Type::Double;
  if (value.isStr()) return Type::Str;
  return Type::Dyn;
}

struct FunctionBuilder {
  const Bytecode& proto;
  Function fn;
  std::vector<int> regAddr;
  std::vector<int> localAddr;
  std::vector<int> blockAt;  // bytecode index -> block index, -1 when not a leader
  int bi = 0;                // block being emitted

  explicit FunctionBuilder(const Bytecode& p) : proto(p) { fn.name = p.name; }

  const std::string& constantName(int index, const Instruction& in) {
    if (index < 0 || static_cast<std::size_t>(index) >= proto.constants.size()) {
      fail("constant index " + std::to_string(index) + " is outside the pool", fn.name,
           std::string(), static_cast<std::uint32_t>(&in - proto.code.data()));
    }
    const ::Value& value = proto.constants[static_cast<std::size_t>(index)];
    if (!value.isStr())
      fail("operand names a constant that is not a string", fn.name, std::string(),
           static_cast<std::uint32_t>(&in - proto.code.data()));
    return value.asStr();
  }

  int newValue(Type type) {
    const Block& block = fn.blocks[static_cast<std::size_t>(bi)];
    fn.values.push_back(Value{type, bi, static_cast<int>(block.insts.size())});
    return static_cast<int>(fn.values.size()) - 1;
  }

  /** Emits `inst` with one result of `type` and answers the value id. */
  int emitResult(Inst inst, Type type) {
    inst.results.push_back(newValue(type));
    inst.mayRaise = raisesAtRuntime(inst.op);
    fn.blocks[static_cast<std::size_t>(bi)].insts.push_back(std::move(inst));
    return fn.blocks[static_cast<std::size_t>(bi)].insts.back().results[0];
  }

  void emit(Inst inst) {
    inst.mayRaise = raisesAtRuntime(inst.op);
    fn.blocks[static_cast<std::size_t>(bi)].insts.push_back(std::move(inst));
  }

  int emitLoad(int reg, const Instruction& in) {
    if (reg < 0 || static_cast<std::size_t>(reg) >= regAddr.size()) {
      fail("register " + std::to_string(reg) + " is outside the frame", fn.name, std::string(),
           static_cast<std::uint32_t>(&in - proto.code.data()));
    }
    Inst load;
    load.op = Op::Load;
    load.operands = {regAddr[static_cast<std::size_t>(reg)]};
    load.bc = static_cast<std::uint32_t>(&in - proto.code.data());
    load.line = in.line;
    load.col = in.col;
    return emitResult(load, Type::Dyn);
  }

  void emitStore(int reg, int value, const Instruction& in) {
    if (reg < 0 || static_cast<std::size_t>(reg) >= regAddr.size()) {
      fail("register " + std::to_string(reg) + " is outside the frame", fn.name, std::string(),
           static_cast<std::uint32_t>(&in - proto.code.data()));
    }
    Inst store;
    store.op = Op::Store;
    store.operands = {value, regAddr[static_cast<std::size_t>(reg)]};
    store.bc = static_cast<std::uint32_t>(&in - proto.code.data());
    store.line = in.line;
    store.col = in.col;
    emit(store);
  }

  int localAddrOf(int local, const Instruction& in) {
    if (local < 0 || static_cast<std::size_t>(local) >= localAddr.size()) {
      fail("local " + std::to_string(local) + " is outside the frame", fn.name, std::string(),
           static_cast<std::uint32_t>(&in - proto.code.data()));
    }
    return localAddr[static_cast<std::size_t>(local)];
  }

  void emitInstruction(const Instruction& in, std::size_t index) {
    const std::uint32_t bc = static_cast<std::uint32_t>(index);
    Inst inst;
    inst.bc = bc;
    inst.line = in.line;
    inst.col = in.col;

    switch (in.op) {
      case OpCode::LOADK: {
        if (in.b < 0 || static_cast<std::size_t>(in.b) >= proto.constants.size()) {
          fail("constant index " + std::to_string(in.b) + " is outside the pool", fn.name,
               std::string(), bc);
        }
        const ::Value& value = proto.constants[static_cast<std::size_t>(in.b)];
        if (value.isNil()) {
          inst.op = Op::ConstNil;
        } else if (value.isBool()) {
          inst.op = Op::ConstBool;
          inst.imm = value.asBool() ? 1 : 0;
        } else if (value.isInt()) {
          inst.op = Op::ConstInt;
          inst.imm = value.asInt();
        } else if (value.isFloat()) {
          inst.op = Op::ConstDouble;
          inst.fimm = value.asFloat();
        } else if (value.isDouble()) {
          inst.op = Op::ConstDouble;
          inst.fimm = value.asDouble();
        } else if (value.isStr()) {
          inst.op = Op::ConstStr;
          inst.text = value.asStr();
        } else {
          fail("constant of an unsupported kind", fn.name, std::string(), bc);
        }
        emitStore(in.a, emitResult(inst, constantType(value)), in);
        break;
      }
      case OpCode::MOVE: {
        inst.op = Op::Move;
        inst.operands = {emitLoad(in.b, in)};
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::ADD:
      case OpCode::SUB:
      case OpCode::MUL:
      case OpCode::DIV:
      case OpCode::MOD:
      case OpCode::POW:
      case OpCode::BAND:
      case OpCode::BOR:
      case OpCode::BXOR:
      case OpCode::SHL:
      case OpCode::SHR: {
        BinOp op = BinOp::Add;
        switch (in.op) {
          case OpCode::ADD:
            op = BinOp::Add;
            break;
          case OpCode::SUB:
            op = BinOp::Sub;
            break;
          case OpCode::MUL:
            op = BinOp::Mul;
            break;
          case OpCode::DIV:
            op = BinOp::Div;
            break;
          case OpCode::MOD:
            op = BinOp::Mod;
            break;
          case OpCode::POW:
            op = BinOp::Pow;
            break;
          case OpCode::BAND:
            op = BinOp::Band;
            break;
          case OpCode::BOR:
            op = BinOp::Bor;
            break;
          case OpCode::BXOR:
            op = BinOp::Bxor;
            break;
          case OpCode::SHL:
            op = BinOp::Shl;
            break;
          default:
            op = BinOp::Shr;
            break;
        }
        inst.op = Op::Bin;
        inst.imm = static_cast<std::int64_t>(op);
        inst.operands = {emitLoad(in.b, in), emitLoad(in.c, in)};
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::UNOP: {
        inst.op = Op::Un;
        inst.imm = in.c;
        inst.operands = {emitLoad(in.b, in)};
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::EQ:
      case OpCode::NEQ:
      case OpCode::LT:
      case OpCode::LTE:
      case OpCode::GT:
      case OpCode::GTE: {
        CmpOp op = CmpOp::Eq;
        switch (in.op) {
          case OpCode::EQ:
            op = CmpOp::Eq;
            break;
          case OpCode::NEQ:
            op = CmpOp::Ne;
            break;
          case OpCode::LT:
            op = CmpOp::Lt;
            break;
          case OpCode::LTE:
            op = CmpOp::Le;
            break;
          case OpCode::GT:
            op = CmpOp::Gt;
            break;
          default:
            op = CmpOp::Ge;
            break;
        }
        inst.op = Op::Cmp;
        inst.imm = static_cast<std::int64_t>(op);
        inst.operands = {emitLoad(in.b, in), emitLoad(in.c, in)};
        emitStore(in.a, emitResult(inst, Type::Bool), in);
        break;
      }
      case OpCode::JMP: {
        inst.op = Op::Br;
        inst.imm = branchTarget(in.jump, in);
        emit(inst);
        break;
      }
      case OpCode::JMP_IF_FALSE:
      case OpCode::JMP_IF_TRUE: {
        const int taken = branchTarget(in.jump, in);
        const int fallthrough = branchTarget(static_cast<int>(index) + 1, in);
        inst.op = Op::CondBr;
        inst.operands = {emitLoad(in.a, in)};
        inst.imm = in.op == OpCode::JMP_IF_TRUE ? taken : fallthrough;
        inst.imm2 = in.op == OpCode::JMP_IF_TRUE ? fallthrough : taken;
        emit(inst);
        break;
      }
      case OpCode::SETGLOBAL: {
        inst.op = Op::StoreGlobal;
        inst.text = constantName(in.b, in);
        inst.imm = in.c;
        inst.operands = {emitLoad(in.a, in)};
        emit(inst);
        break;
      }
      case OpCode::GETGLOBAL: {
        inst.op = Op::LoadGlobal;
        inst.text = constantName(in.b, in);
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::DECLLOCAL: {
        inst.op = Op::Store;
        inst.operands = {emitLoad(in.a, in), localAddrOf(in.b, in)};
        emit(inst);
        break;
      }
      case OpCode::SETLOCAL: {
        inst.op = Op::Store;
        inst.operands = {emitLoad(in.a, in), localAddrOf(in.b, in)};
        emit(inst);
        break;
      }
      case OpCode::GETLOCAL: {
        inst.op = Op::Load;
        inst.operands = {localAddrOf(in.b, in)};
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::CALL: {
        inst.op = Op::Call;
        inst.imm = in.b;
        inst.operands.push_back(emitLoad(in.a, in));
        for (int i = 1; i <= in.b; ++i) inst.operands.push_back(emitLoad(in.a + i, in));
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::RETURN: {
        inst.op = Op::Ret;
        inst.operands = {emitLoad(in.a, in)};
        emit(inst);
        break;
      }
      case OpCode::CLOSURE: {
        inst.op = Op::Closure;
        inst.imm = in.b;
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::GETUPVAL: {
        inst.op = Op::LoadUpval;
        inst.imm = in.b;
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::SETUPVAL: {
        inst.op = Op::StoreUpval;
        inst.imm = in.b;
        inst.operands = {emitLoad(in.a, in)};
        emit(inst);
        break;
      }
      case OpCode::NEWTABLE: {
        inst.op = Op::NewTable;
        inst.imm = in.c;
        inst.imm2 = in.b;
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::GETTABLE: {
        const int base = emitLoad(in.b, in);
        if (in.c >= 0) {
          inst.op = Op::IndexGet;
          inst.operands = {base, emitLoad(in.c, in)};
        } else {
          inst.op = Op::MemberGet;
          inst.text = constantName(-(in.c + 1), in);
          inst.operands = {base};
        }
        emitStore(in.a, emitResult(inst, Type::Dyn), in);
        break;
      }
      case OpCode::SETTABLE: {
        const int base = emitLoad(in.b, in);
        const int value = emitLoad(in.a, in);
        if (in.c >= 0) {
          inst.op = Op::IndexSet;
          inst.operands = {base, emitLoad(in.c, in), value};
        } else {
          inst.op = Op::MemberSet;
          inst.text = constantName(-(in.c + 1), in);
          inst.operands = {base, value};
        }
        emit(inst);
        break;
      }
      case OpCode::ITER: {
        inst.op = Op::Iter;
        inst.operands = {emitLoad(in.b, in), emitLoad(in.c, in)};
        // item, paired value, done flag, and the advanced cursor, which the
        // bytecode keeps in the cursor register.
        inst.results = {newValue(Type::Dyn), newValue(Type::Dyn), newValue(Type::Bool),
                        newValue(Type::Dyn)};
        inst.mayRaise = raisesAtRuntime(inst.op);
        fn.blocks[static_cast<std::size_t>(bi)].insts.push_back(inst);
        const int item = inst.results[0];
        const int paired = inst.results[1];
        const int done = inst.results[2];
        const int cursor = inst.results[3];
        emitStore(in.a, item, in);
        if (in.d >= 0) emitStore(in.d, paired, in);
        emitStore(in.e, done, in);
        emitStore(in.c, cursor, in);
        break;
      }
      case OpCode::IN: {
        inst.op = Op::In;
        inst.operands = {emitLoad(in.b, in), emitLoad(in.c, in)};
        emitStore(in.a, emitResult(inst, Type::Bool), in);
        break;
      }
      case OpCode::ARENA_MARK: {
        inst.op = Op::ArenaMark;
        emitStore(in.a, emitResult(inst, Type::Int), in);
        break;
      }
      case OpCode::ARENA_RELEASE: {
        inst.op = Op::ArenaRelease;
        inst.operands = {emitLoad(in.a, in)};
        emit(inst);
        break;
      }
      case OpCode::HALT: {
        inst.op = Op::Halt;
        emit(inst);
        break;
      }
    }
  }

  int branchTarget(int bytecodeIndex, const Instruction& in) {
    if (bytecodeIndex < 0 || static_cast<std::size_t>(bytecodeIndex) >= blockAt.size() ||
        blockAt[static_cast<std::size_t>(bytecodeIndex)] < 0) {
      fail("branch target " + std::to_string(bytecodeIndex) + " is not a block", fn.name,
           std::string(), static_cast<std::uint32_t>(&in - proto.code.data()));
    }
    return blockAt[static_cast<std::size_t>(bytecodeIndex)];
  }

  Function build() {
    fn.numParams = proto.numParams;
    fn.variadic = proto.variadic;
    const std::size_t size = proto.code.size();
    blockAt.assign(size, -1);
    if (size == 0) {
      fn.blocks.push_back(Block{"b0", {}});
      Inst halt;
      halt.op = Op::Halt;
      fn.blocks[0].insts.push_back(halt);
      return fn;
    }

    // Leaders: the first instruction, every branch target, and the instruction
    // after a terminator.
    std::vector<std::size_t> leaders{0};
    for (std::size_t i = 0; i < size; ++i) {
      const Instruction& in = proto.code[i];
      if (in.op == OpCode::JMP || in.op == OpCode::JMP_IF_FALSE || in.op == OpCode::JMP_IF_TRUE) {
        if (in.jump < 0 || static_cast<std::size_t>(in.jump) >= size) {
          fail("branch target " + std::to_string(in.jump) + " is outside the code", fn.name,
               std::string(), static_cast<std::uint32_t>(i));
        }
        leaders.push_back(static_cast<std::size_t>(in.jump));
      }
      if ((in.op == OpCode::JMP || in.op == OpCode::JMP_IF_FALSE || in.op == OpCode::JMP_IF_TRUE ||
           in.op == OpCode::RETURN || in.op == OpCode::HALT) &&
          i + 1 < size) {
        leaders.push_back(i + 1);
      }
    }
    std::sort(leaders.begin(), leaders.end());
    leaders.erase(std::unique(leaders.begin(), leaders.end()), leaders.end());

    for (std::size_t k = 0; k < leaders.size(); ++k) {
      fn.blocks.push_back(Block{"b" + std::to_string(k), {}});
      blockAt[leaders[k]] = static_cast<int>(k);
    }

    // One address per slot, declared in the entry block so every use is
    // dominated by its definition.
    std::size_t maxReg = static_cast<std::size_t>(std::max(0, proto.frameRegisters()));
    std::size_t maxLocal = static_cast<std::size_t>(std::max(0, proto.frameLocals()));
    std::vector<int> regs;
    std::vector<int> locals;
    for (const Instruction& in : proto.code) {
      regs.clear();
      readRegisters(in, regs);
      writtenRegisters(in, regs);
      for (int reg : regs) {
        if (reg < 0) fail("negative register operand", fn.name, std::string(), 0);
        maxReg = std::max(maxReg, static_cast<std::size_t>(reg) + 1);
      }
      switch (in.op) {
        case OpCode::DECLLOCAL:
        case OpCode::SETLOCAL:
        case OpCode::GETLOCAL:
          if (in.b < 0) fail("negative local operand", fn.name, std::string(), 0);
          maxLocal = std::max(maxLocal, static_cast<std::size_t>(in.b) + 1);
          break;
        default:
          break;
      }
    }

    bi = 0;
    for (std::size_t reg = 0; reg < maxReg; ++reg) {
      Inst addr;
      addr.op = Op::RegAddr;
      addr.imm = static_cast<std::int64_t>(reg);
      regAddr.push_back(emitResult(addr, Type::Addr));
    }
    for (std::size_t local = 0; local < maxLocal; ++local) {
      Inst addr;
      addr.op = Op::LocalAddr;
      addr.imm = static_cast<std::int64_t>(local);
      localAddr.push_back(emitResult(addr, Type::Addr));
    }
    if (proto.numParams > 0) {
      for (int p = 0; p < proto.numParams; ++p)
        fn.params.push_back(regAddr[static_cast<std::size_t>(p)]);
    }

    for (std::size_t k = 0; k < leaders.size(); ++k) {
      bi = static_cast<int>(k);
      const std::size_t begin = leaders[k];
      const std::size_t end = k + 1 < leaders.size() ? leaders[k + 1] : size;
      for (std::size_t i = begin; i < end; ++i) emitInstruction(proto.code[i], i);
      Block& block = fn.blocks[k];
      if (block.insts.empty() || !isTerminator(block.insts.back().op)) {
        Inst terminator;
        if (k + 1 < leaders.size()) {
          terminator.op = Op::Br;
          terminator.imm = static_cast<std::int64_t>(k + 1);
        } else {
          terminator.op = Op::Halt;
        }
        terminator.bc = static_cast<std::uint32_t>(end - 1);
        block.insts.push_back(terminator);
      }
    }
    return fn;
  }
};

void appendProto(const Bytecode& proto, Module& module, int depth) {
  if (depth > 64) fail("proto nesting is deeper than 64", proto.name);
  FunctionBuilder builder(proto);
  module.functions.push_back(builder.build());
  for (const std::shared_ptr<Bytecode>& child : proto.children) {
    if (child) appendProto(*child, module, depth + 1);
  }
}

std::string renderValue(int id) { return "%" + std::to_string(id); }

std::string renderInst(const Inst& inst) {
  std::string out;
  for (std::size_t i = 0; i < inst.results.size(); ++i) {
    if (i != 0) out += ", ";
    out += renderValue(inst.results[i]);
  }
  if (!inst.results.empty()) out += " = ";
  out += opName(inst.op);
  switch (inst.op) {
    case Op::RegAddr:
    case Op::LocalAddr:
    case Op::LoadUpval:
    case Op::StoreUpval:
    case Op::Closure:
      out += " " + std::to_string(inst.imm);
      break;
    case Op::ConstInt:
      out += " " + std::to_string(inst.imm);
      break;
    case Op::ConstDouble: {
      char buffer[64];
      std::snprintf(buffer, sizeof(buffer), "%.17g", inst.fimm);
      out += " " + std::string(buffer);
      break;
    }
    case Op::ConstStr:
      out += " \"" + inst.text + "\"";
      break;
    case Op::ConstBool:
      out += inst.imm != 0 ? " true" : " false";
      break;
    case Op::Bin:
      out += std::string(" ") + binOpName(static_cast<BinOp>(inst.imm));
      break;
    case Op::Un:
      out += " " + std::to_string(inst.imm);
      break;
    case Op::Cmp:
      out += std::string(" ") + cmpOpName(static_cast<CmpOp>(inst.imm));
      break;
    case Op::LoadGlobal:
    case Op::StoreGlobal:
    case Op::MemberGet:
    case Op::MemberSet:
      out += " " + inst.text;
      break;
    case Op::NewTable:
      out += inst.imm == 0 ? " array" : " map";
      if (inst.imm2 != 0) out += " size=" + std::to_string(inst.imm2);
      break;
    case Op::Call:
      out += " argc=" + std::to_string(inst.imm);
      break;
    case Op::Br:
      out += " b" + std::to_string(inst.imm);
      break;
    case Op::CondBr:
      break;
    default:
      break;
  }
  for (std::size_t i = 0; i < inst.operands.size(); ++i) {
    out += (i == 0 && inst.op != Op::Br) ? " " : ", ";
    out += renderValue(inst.operands[i]);
  }
  if (inst.op == Op::CondBr) {
    out += ", b" + std::to_string(inst.imm) + ", b" + std::to_string(inst.imm2);
  }
  return out;
}

}  // namespace

const char* typeName(Type type) {
  switch (type) {
    case Type::Dyn:
      return "dyn";
    case Type::Addr:
      return "addr";
    case Type::Int:
      return "int";
    case Type::Double:
      return "double";
    case Type::Bool:
      return "bool";
    case Type::Nil:
      return "nil";
    case Type::Str:
      return "str";
  }
  return "?";
}

const char* opName(Op op) {
  switch (op) {
    case Op::RegAddr:
      return "reg.addr";
    case Op::LocalAddr:
      return "local.addr";
    case Op::Load:
      return "load";
    case Op::Store:
      return "store";
    case Op::ConstInt:
      return "const.int";
    case Op::ConstDouble:
      return "const.double";
    case Op::ConstStr:
      return "const.str";
    case Op::ConstBool:
      return "const.bool";
    case Op::ConstNil:
      return "const.nil";
    case Op::Move:
      return "move";
    case Op::Bin:
      return "bin";
    case Op::Un:
      return "un";
    case Op::Cmp:
      return "cmp";
    case Op::LoadGlobal:
      return "global.get";
    case Op::StoreGlobal:
      return "global.set";
    case Op::LoadUpval:
      return "upval.get";
    case Op::StoreUpval:
      return "upval.set";
    case Op::NewTable:
      return "table.new";
    case Op::IndexGet:
      return "index.get";
    case Op::IndexSet:
      return "index.set";
    case Op::MemberGet:
      return "member.get";
    case Op::MemberSet:
      return "member.set";
    case Op::Call:
      return "call";
    case Op::Closure:
      return "closure";
    case Op::Iter:
      return "iter";
    case Op::In:
      return "in";
    case Op::ArenaMark:
      return "arena.mark";
    case Op::ArenaRelease:
      return "arena.release";
    case Op::Ret:
      return "ret";
    case Op::Halt:
      return "halt";
    case Op::Br:
      return "br";
    case Op::CondBr:
      return "condbr";
  }
  return "?";
}

const char* binOpName(BinOp op) {
  switch (op) {
    case BinOp::Add:
      return "add";
    case BinOp::Sub:
      return "sub";
    case BinOp::Mul:
      return "mul";
    case BinOp::Div:
      return "div";
    case BinOp::Mod:
      return "mod";
    case BinOp::Pow:
      return "pow";
    case BinOp::Band:
      return "and";
    case BinOp::Bor:
      return "or";
    case BinOp::Bxor:
      return "xor";
    case BinOp::Shl:
      return "shl";
    case BinOp::Shr:
      return "shr";
  }
  return "?";
}

const char* cmpOpName(CmpOp op) {
  switch (op) {
    case CmpOp::Eq:
      return "eq";
    case CmpOp::Ne:
      return "ne";
    case CmpOp::Lt:
      return "lt";
    case CmpOp::Le:
      return "le";
    case CmpOp::Gt:
      return "gt";
    case CmpOp::Ge:
      return "ge";
  }
  return "?";
}

Module buildModule(const Bytecode& root) {
  Module module;
  module.name = root.name;
  appendProto(root, module, 0);
  return module;
}

bool Dominators::dominates(int a, int b) const {
  if (a == b) return true;
  if (a < 0 || b < 0 || static_cast<std::size_t>(b) >= idom.size()) return false;
  // An unreachable block has no idom. Everything dominates it vacuously: the
  // lift can leave a block no edge reaches (the compiler emits a dead epilogue
  // after a `return`), and refusing its operands would reject a correct
  // function. Such a block never executes, so nothing it reads is observable;
  // the emitter drops it before it allocates (§12).
  if (idom[static_cast<std::size_t>(b)] < 0) return true;
  int current = b;
  while (current >= 0 && static_cast<std::size_t>(current) < idom.size()) {
    const int parent = idom[static_cast<std::size_t>(current)];
    if (parent == current) break;  // reached the entry
    if (parent == a) return true;
    if (parent < 0) return false;
    current = parent;
  }
  return false;
}

Dominators computeDominators(const Function& function) {
  const int n = static_cast<int>(function.blocks.size());
  Dominators dom;
  dom.idom.assign(static_cast<std::size_t>(n), -1);
  dom.children.assign(static_cast<std::size_t>(n), {});
  if (n == 0) return dom;

  // A target outside the function is the verifier's diagnostic, not this
  // function's: skip it rather than write past `preds`. The target travels in
  // an `int64` field and a block index is an `int`, so the narrowing is
  // explicit: MSVC's C4244 is an error here.
  const auto inRange = [n](std::int64_t target) {
    return target >= 0 && target < static_cast<std::int64_t>(n);
  };
  std::vector<std::vector<int>> preds(static_cast<std::size_t>(n));
  std::vector<std::vector<int>> succs(static_cast<std::size_t>(n));
  for (int b = 0; b < n; ++b) {
    for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
      if (inst.op == Op::Br) {
        if (!inRange(inst.imm)) continue;
        preds[static_cast<std::size_t>(inst.imm)].push_back(b);
        succs[static_cast<std::size_t>(b)].push_back(static_cast<int>(inst.imm));
      } else if (inst.op == Op::CondBr) {
        if (inRange(inst.imm)) {
          preds[static_cast<std::size_t>(inst.imm)].push_back(b);
          succs[static_cast<std::size_t>(b)].push_back(static_cast<int>(inst.imm));
        }
        if (inRange(inst.imm2)) {
          preds[static_cast<std::size_t>(inst.imm2)].push_back(b);
          succs[static_cast<std::size_t>(b)].push_back(static_cast<int>(inst.imm2));
        }
      }
    }
  }

  // Post-order by an explicit-stack DFS, so a deep function cannot overflow.
  std::vector<int> post;
  std::vector<bool> seen(static_cast<std::size_t>(n), false);
  std::vector<std::pair<int, std::size_t>> stack;
  stack.push_back({0, 0});
  seen[0] = true;
  while (!stack.empty()) {
    int b = stack.back().first;
    std::size_t& next = stack.back().second;
    const std::vector<int>& blockSuccs = succs[static_cast<std::size_t>(b)];
    if (next < blockSuccs.size()) {
      const int successor = blockSuccs[next++];
      if (!seen[static_cast<std::size_t>(successor)]) {
        seen[static_cast<std::size_t>(successor)] = true;
        stack.push_back({successor, 0});
      }
      continue;
    }
    post.push_back(b);
    stack.pop_back();
  }

  std::vector<int> rpo(post.rbegin(), post.rend());
  std::vector<int> order(static_cast<std::size_t>(n), -1);
  for (std::size_t k = 0; k < rpo.size(); ++k)
    order[static_cast<std::size_t>(rpo[k])] = static_cast<int>(k);

  dom.idom[0] = 0;
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t k = 1; k < rpo.size(); ++k) {
      const int b = rpo[k];
      int newIdom = -1;
      for (int p : preds[static_cast<std::size_t>(b)]) {
        if (dom.idom[static_cast<std::size_t>(p)] < 0) continue;
        if (newIdom < 0) {
          newIdom = p;
          continue;
        }
        // Intersect: walk both up the tree until they meet.
        int x = p;
        int y = newIdom;
        while (x != y) {
          while (order[static_cast<std::size_t>(x)] > order[static_cast<std::size_t>(y)]) {
            x = dom.idom[static_cast<std::size_t>(x)];
          }
          while (order[static_cast<std::size_t>(y)] > order[static_cast<std::size_t>(x)]) {
            y = dom.idom[static_cast<std::size_t>(y)];
          }
        }
        newIdom = x;
      }
      if (newIdom >= 0 && dom.idom[static_cast<std::size_t>(b)] != newIdom) {
        dom.idom[static_cast<std::size_t>(b)] = newIdom;
        changed = true;
      }
    }
  }

  for (int b = 1; b < n; ++b) {
    const int parent = dom.idom[static_cast<std::size_t>(b)];
    if (parent >= 0) dom.children[static_cast<std::size_t>(parent)].push_back(b);
  }
  return dom;
}

void verify(const Module& module) {
  for (const Function& function : module.functions) {
    if (function.blocks.empty()) fail("function has no blocks", function.name);
    if (function.values.empty() && !function.blocks.empty() && function.blocks[0].insts.empty()) {
      fail("entry block is empty", function.name, function.blocks[0].label);
    }

    std::vector<bool> defined(function.values.size(), false);
    for (const Block& block : function.blocks) {
      if (block.insts.empty()) fail("block has no instructions", function.name, block.label);
      for (std::size_t i = 0; i < block.insts.size(); ++i) {
        const Inst& inst = block.insts[i];
        for (int result : inst.results) {
          if (result < 0 || static_cast<std::size_t>(result) >= function.values.size()) {
            fail("result value is outside the function", function.name, block.label, inst.bc);
          }
          if (defined[static_cast<std::size_t>(result)]) {
            fail("value defined twice", function.name, block.label, inst.bc);
          }
          defined[static_cast<std::size_t>(result)] = true;
        }
        if (isTerminator(inst.op) && i + 1 != block.insts.size()) {
          fail("instruction after a terminator", function.name, block.label, inst.bc);
        }
        const auto checkTarget = [&](std::int64_t target) {
          if (target < 0 || static_cast<std::size_t>(target) >= function.blocks.size()) {
            fail("branch target is outside the function", function.name, block.label, inst.bc);
          }
        };
        if (inst.op == Op::Br) checkTarget(inst.imm);
        if (inst.op == Op::CondBr) {
          checkTarget(inst.imm);
          checkTarget(inst.imm2);
        }
        for (int operand : inst.operands) {
          if (operand < 0 || static_cast<std::size_t>(operand) >= function.values.size()) {
            fail("operand value is outside the function", function.name, block.label, inst.bc);
          }
        }
        if (raisesAtRuntime(inst.op) && inst.line <= 0) {
          fail(std::string(opName(inst.op)) + " may raise but carries no source position",
               function.name, block.label, inst.bc);
        }
      }
      if (!isTerminator(block.insts.back().op)) {
        fail("block does not end in a terminator", function.name, block.label);
      }
    }
    for (std::size_t v = 0; v < defined.size(); ++v) {
      if (!defined[v]) fail("value is never defined", function.name, std::string(), 0);
    }

    const Dominators dom = computeDominators(function);
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
      const Block& block = function.blocks[b];
      for (std::size_t i = 0; i < block.insts.size(); ++i) {
        const Inst& inst = block.insts[i];
        for (int operand : inst.operands) {
          const Value& value = function.values[static_cast<std::size_t>(operand)];
          const bool sameBlock = value.defBlock == static_cast<int>(b);
          const bool ok = sameBlock ? value.defIndex < static_cast<int>(i)
                                    : dom.dominates(value.defBlock, static_cast<int>(b));
          if (!ok) {
            fail("operand " + renderValue(operand) + " is not dominated by its definition",
                 function.name, block.label, inst.bc);
          }
        }
        if (inst.op == Op::Load || inst.op == Op::Store) {
          const std::size_t addressSlot = inst.op == Op::Load ? 0 : 1;
          if (inst.operands.size() <= addressSlot) {
            fail("load/store without an address", function.name, block.label, inst.bc);
          }
          const int address = inst.operands[addressSlot];
          if (function.values[static_cast<std::size_t>(address)].type != Type::Addr) {
            fail("load/store operand is not an address", function.name, block.label, inst.bc);
          }
        }
      }
    }
  }
}

std::string dump(const Module& module) {
  std::string out;
  out += "; oskel IR (docs/aot-ir.md) -- module " + module.name + "\n";
  out += "; functions: " + std::to_string(module.functions.size()) + "\n";
  for (const Function& function : module.functions) {
    out += "function " + function.name + " (params=" + std::to_string(function.numParams);
    if (function.variadic) out += ", variadic";
    out += ")\n";
    out += "  ; blocks=" + std::to_string(function.blocks.size()) +
           " values=" + std::to_string(function.values.size()) + "\n";
    for (const Block& block : function.blocks) {
      out += "  " + block.label + ":\n";
      for (const Inst& inst : block.insts) {
        out += "    " + renderInst(inst);
        out += "   ; bc=" + std::to_string(inst.bc);
        if (inst.line > 0) {
          out += " " + std::to_string(inst.line) + ":" + std::to_string(inst.col);
        }
        out += "\n";
      }
    }
  }
  return out;
}

}  // namespace oskel::native::ir
