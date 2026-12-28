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
  // Every `Op` is named: there is no `default`, so a new opcode that is not
  // classified here is a `-Wswitch` error on GCC/Clang and a C4062 error on
  // MSVC, both fatal under this build's `-Werror`/`/WX`. A `default` would
  // silently answer `false` and let an optimization drop an instruction whose
  // failure the program observes through `pcall`.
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
    case Op::DeclLocal:
      return true;
    case Op::RegAddr:
    case Op::LocalAddr:
    case Op::SlotAddr:
    case Op::Load:
    case Op::Store:
    case Op::ConstInt:
    case Op::ConstDouble:
    case Op::ConstFloat:
    case Op::ConstStr:
    case Op::ConstBool:
    case Op::ConstNil:
    case Op::Move:
    case Op::LoadUpval:
    case Op::StoreUpval:
    case Op::ArenaMark:
    case Op::ArenaRelease:
    case Op::Ret:
    case Op::Halt:
    case Op::Phi:
    case Op::Param:
    case Op::Br:
    case Op::CondBr:
      return false;
  }
  return false;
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
  // Every `VType` is named so a new value kind is a compile-time error here
  // rather than a silent `Dyn`. Only the six kinds below can reach this
  // function -- `LOADK` rejects anything else before it -- but naming the rest
  // keeps that true if the lift ever admits another constant kind.
  switch (value.type()) {
    case VType::Nil:
      return Type::Nil;
    case VType::Bool:
      return Type::Bool;
    case VType::Int:
      return Type::Int;
    case VType::Float:
    case VType::Double:
      return Type::Double;
    case VType::Str:
      return Type::Str;
    case VType::Error:
    case VType::Array:
    case VType::Map:
    case VType::Func:
    case VType::Range:
    case VType::Ptr:
      return Type::Dyn;
  }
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

  /** The bytecode offset of `in`, the position every lift error reports. */
  std::uint32_t offsetOf(const Instruction& in) const {
    return static_cast<std::uint32_t>(&in - proto.code.data());
  }

  [[noreturn]] void failAt(const Instruction& in, const std::string& message) const {
    fail(message, fn.name, std::string(), offsetOf(in));
  }

  const std::string& constantName(int index, const Instruction& in) {
    if (index < 0 || static_cast<std::size_t>(index) >= proto.constants.size()) {
      failAt(in, "constant index " + std::to_string(index) + " is outside the pool");
    }
    const ::Value& value = proto.constants[static_cast<std::size_t>(index)];
    if (!value.isStr()) failAt(in, "operand names a constant that is not a string");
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
      failAt(in, "register " + std::to_string(reg) + " is outside the frame");
    }
    Inst load;
    load.op = Op::Load;
    load.operands = {regAddr[static_cast<std::size_t>(reg)]};
    load.bc = offsetOf(in);
    load.line = in.line;
    load.col = in.col;
    return emitResult(load, Type::Dyn);
  }

  void emitStore(int reg, int value, const Instruction& in) {
    if (reg < 0 || static_cast<std::size_t>(reg) >= regAddr.size()) {
      failAt(in, "register " + std::to_string(reg) + " is outside the frame");
    }
    Inst store;
    store.op = Op::Store;
    store.operands = {value, regAddr[static_cast<std::size_t>(reg)]};
    store.bc = offsetOf(in);
    store.line = in.line;
    store.col = in.col;
    emit(store);
  }

  int localAddrOf(int local, const Instruction& in) {
    if (local < 0 || static_cast<std::size_t>(local) >= localAddr.size()) {
      failAt(in, "local " + std::to_string(local) + " is outside the frame");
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
          inst.op = Op::ConstFloat;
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
        if (in.jump == static_cast<int>(proto.code.size())) {
          // The VM accepts a target of exactly `code.size()`: the pc runs past
          // the last instruction and the next dispatch is an implicit
          // `return nil`. There is no block to branch to, so lower the shape
          // itself as that return.
          Inst nil;
          nil.op = Op::ConstNil;
          nil.bc = bc;
          nil.line = in.line;
          nil.col = in.col;
          inst.op = Op::Ret;
          inst.operands = {emitResult(nil, Type::Dyn)};
          emit(inst);
          break;
        }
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
        // A captured local lives in a cell a child closure shares, and the
        // declaration binds a *fresh* one: a loop body that re-declares the
        // variable must not write the binding an earlier closure captured.
        // `DeclLocal` keeps that apart from the assignment `Store`.
        const int value = emitLoad(in.a, in);
        const bool captured = std::find(fn.capturedLocals.begin(), fn.capturedLocals.end(), in.b) !=
                              fn.capturedLocals.end();
        if (captured) {
          inst.op = Op::DeclLocal;
          inst.imm = in.b;
          inst.operands = {value};
        } else {
          inst.op = Op::Store;
          inst.operands = {value, localAddrOf(in.b, in)};
        }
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
          // `e` marks a member read the next instruction calls (`xs.push(i)`).
          // The emitter keeps that distinction: a call site resolves the method
          // through `oskel_bound_call` (no closure), which is also the only way
          // a shared class table's unbound body can be reached.
          inst.imm = in.e;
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
        // `d >= 0` is the key/value form. The lift records it instead of
        // leaving the emitter to infer it from whether the paired value is
        // read: `for k, v in xs` with an unused `v` and `for v in xs` iterate
        // differently -- the first reports a non-map iterable -- and `optimize`
        // legitimately removes the unused value.
        inst.imm = in.d >= 0 ? 1 : 0;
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
        // `HALT` ends the chunk by publishing its result -- R0 -- in rax:rdx;
        // the process entry discards it and exits 0. The operand says which
        // value that is, so a pass that rewrites the register keeps it exact. A
        // chunk with no registers publishes nil.
        if (!regAddr.empty()) inst.operands = {emitLoad(0, in)};
        emit(inst);
        break;
      }
    }
  }

  int branchTarget(int bytecodeIndex, const Instruction& in) {
    if (bytecodeIndex < 0 || static_cast<std::size_t>(bytecodeIndex) >= blockAt.size() ||
        blockAt[static_cast<std::size_t>(bytecodeIndex)] < 0) {
      failAt(in, "branch target " + std::to_string(bytecodeIndex) + " is not a block");
    }
    return blockAt[static_cast<std::size_t>(bytecodeIndex)];
  }

  Function build() {
    fn.numParams = proto.numParams;
    fn.variadic = proto.variadic;
    // A child proto that captures a local holds the cell itself, so the
    // promotion must leave that slot in memory.
    for (const std::shared_ptr<Bytecode>& child : proto.children) {
      if (!child) continue;
      for (const UpvalDesc& upvalue : child->upvalues) {
        if (!upvalue.inParentLocal) continue;
        if (std::find(fn.capturedLocals.begin(), fn.capturedLocals.end(), upvalue.index) ==
            fn.capturedLocals.end()) {
          fn.capturedLocals.push_back(upvalue.index);
        }
      }
    }
    std::sort(fn.capturedLocals.begin(), fn.capturedLocals.end());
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
        // A target of exactly `size` is the VM's implicit `return nil` past the
        // last instruction: it needs no leader. The plain `JMP` lowers to that
        // return; the conditional forms do not accept it yet.
        const bool pastEnd = in.op == OpCode::JMP && in.jump == static_cast<int>(size);
        if (!pastEnd && (in.jump < 0 || static_cast<std::size_t>(in.jump) >= size)) {
          fail("branch target " + std::to_string(in.jump) + " is outside the code", fn.name,
               std::string(), static_cast<std::uint32_t>(i));
        }
        if (!pastEnd) leaders.push_back(static_cast<std::size_t>(in.jump));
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
  if (depth > 64)
    fail("proto nesting is deeper than 64 (at '" + proto.name + "', depth " +
             std::to_string(depth) + ")",
         proto.name);
  FunctionBuilder builder(proto);
  module.functions.push_back(builder.build());
  for (const std::shared_ptr<Bytecode>& child : proto.children) {
    if (child) appendProto(*child, module, depth + 1);
  }
}

std::string renderValue(int id) { return "%" + std::to_string(id); }

std::string renderInst(const Inst& inst, const std::vector<int>& preds,
                       const std::vector<Block>& blocks) {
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
    case Op::SlotAddr:
    case Op::DeclLocal:
    case Op::LoadUpval:
    case Op::StoreUpval:
    case Op::Closure:
    case Op::Param:
      out += " " + std::to_string(inst.imm);
      break;
    case Op::ConstInt:
      out += " " + std::to_string(inst.imm);
      break;
    case Op::ConstFloat:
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
  if (inst.op == Op::Phi) {
    // One operand per predecessor, in the order the block's edges are walked.
    for (std::size_t i = 0; i < inst.operands.size(); ++i) {
      out += i == 0 ? " " : ", ";
      if (i < preds.size() && static_cast<std::size_t>(preds[i]) < blocks.size())
        out += blocks[static_cast<std::size_t>(preds[i])].label + "=";
      out += renderValue(inst.operands[i]);
    }
    return out;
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
    case Op::SlotAddr:
      return "slot.addr";
    case Op::Load:
      return "load";
    case Op::Store:
      return "store";
    case Op::DeclLocal:
      return "local.decl";
    case Op::ConstInt:
      return "const.int";
    case Op::ConstDouble:
      return "const.double";
    case Op::ConstFloat:
      return "const.float";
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
    case Op::Phi:
      return "phi";
    case Op::Param:
      return "param";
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

// A branch target travels in `imm`/`imm2`, which are `int64` because they also
// carry integers; a block index is an `int`. Every read goes through this, so a
// target the lift did not validate can never narrow silently (MSVC C4244 is an
// error here) and -1 is the one "outside the function" answer.
int checkedTarget(std::int64_t raw, int blockCount) {
  if (raw < 0 || raw >= blockCount) return -1;
  return static_cast<int>(raw);
}

namespace {

/** The edges of one function, in the order the terminators spell them. */
struct Cfg {
  std::vector<std::vector<int>> preds;
  std::vector<std::vector<int>> succs;
};

Cfg buildCfg(const Function& function) {
  const int n = static_cast<int>(function.blocks.size());
  Cfg cfg;
  cfg.preds.assign(static_cast<std::size_t>(n), {});
  cfg.succs.assign(static_cast<std::size_t>(n), {});
  for (int b = 0; b < n; ++b) {
    for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
      if (inst.op != Op::Br && inst.op != Op::CondBr) continue;
      // A target outside the function is the verifier's diagnostic, not this
      // function's: skip it rather than write past the vectors.
      const int first = checkedTarget(inst.imm, n);
      if (first >= 0) {
        cfg.preds[static_cast<std::size_t>(first)].push_back(b);
        cfg.succs[static_cast<std::size_t>(b)].push_back(first);
      }
      if (inst.op != Op::CondBr) continue;
      const int second = checkedTarget(inst.imm2, n);
      if (second >= 0) {
        cfg.preds[static_cast<std::size_t>(second)].push_back(b);
        cfg.succs[static_cast<std::size_t>(b)].push_back(second);
      }
    }
  }
  return cfg;
}

}  // namespace

Dominators computeDominators(const Function& function) {
  const int n = static_cast<int>(function.blocks.size());
  Dominators dom;
  dom.idom.assign(static_cast<std::size_t>(n), -1);
  dom.children.assign(static_cast<std::size_t>(n), {});
  if (n == 0) return dom;

  const Cfg cfg = buildCfg(function);
  const std::vector<std::vector<int>>& preds = cfg.preds;
  const std::vector<std::vector<int>>& succs = cfg.succs;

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

/**
 * Drops the blocks no edge from the entry reaches, renumbers what is left and
 * rebuilds the value table, so nothing refers to a block or a value that is
 * gone. Nothing in such a block can execute.
 */
void dropUnreachableBlocks(Function& function) {
  const int n = static_cast<int>(function.blocks.size());
  if (n <= 1) return;
  const Cfg cfg = buildCfg(function);
  std::vector<bool> reachable(static_cast<std::size_t>(n), false);
  std::vector<int> work{0};
  reachable[0] = true;
  while (!work.empty()) {
    const int b = work.back();
    work.pop_back();
    for (int successor : cfg.succs[static_cast<std::size_t>(b)]) {
      if (reachable[static_cast<std::size_t>(successor)]) continue;
      reachable[static_cast<std::size_t>(successor)] = true;
      work.push_back(successor);
    }
  }
  bool anyDropped = false;
  for (int b = 0; b < n; ++b) {
    if (!reachable[static_cast<std::size_t>(b)]) anyDropped = true;
  }
  if (!anyDropped) return;

  std::vector<int> renumber(static_cast<std::size_t>(n), -1);
  std::vector<Block> kept;
  for (int b = 0; b < n; ++b) {
    if (!reachable[static_cast<std::size_t>(b)]) continue;
    renumber[static_cast<std::size_t>(b)] = static_cast<int>(kept.size());
    kept.push_back(function.blocks[static_cast<std::size_t>(b)]);
  }
  // A target is rewritten before the labels are, because the rewrite reads the
  // old numbering.
  for (Block& block : kept) {
    for (Inst& inst : block.insts) {
      if (inst.op != Op::Br && inst.op != Op::CondBr) continue;
      const int first = checkedTarget(inst.imm, n);
      const int second = checkedTarget(inst.imm2, n);
      if (first >= 0) inst.imm = renumber[static_cast<std::size_t>(first)];
      if (inst.op == Op::CondBr && second >= 0)
        inst.imm2 = renumber[static_cast<std::size_t>(second)];
    }
  }
  for (std::size_t b = 0; b < kept.size(); ++b) kept[b].label = "b" + std::to_string(b);
  function.blocks = std::move(kept);
  compactValues(function);
  reindex(function);
}

void compactValues(Function& function) {
  std::vector<int> remap(function.values.size(), -1);
  std::vector<Value> kept;
  kept.reserve(function.values.size());
  for (Block& block : function.blocks) {
    for (Inst& inst : block.insts) {
      for (int& result : inst.results) {
        if (result < 0 || static_cast<std::size_t>(result) >= remap.size()) continue;
        remap[static_cast<std::size_t>(result)] = static_cast<int>(kept.size());
        kept.push_back(function.values[static_cast<std::size_t>(result)]);
        result = remap[static_cast<std::size_t>(result)];
      }
    }
  }
  const auto map = [&remap](int value) {
    if (value < 0 || static_cast<std::size_t>(value) >= remap.size()) return -1;
    return remap[static_cast<std::size_t>(value)];
  };
  for (Block& block : function.blocks) {
    for (Inst& inst : block.insts) {
      for (int& operand : inst.operands) {
        const int mapped = map(operand);
        if (mapped < 0) {
          IrError error;
          error.message = "operand " + renderValue(operand) + " lost its definition";
          error.function = function.name;
          error.block = block.label;
          error.bc = inst.bc;
          throw error;
        }
        operand = mapped;
      }
    }
  }
  for (int& param : function.params) param = map(param);
  function.values = std::move(kept);
}

void reindex(Function& function) {
  for (Value& value : function.values) {
    value.defBlock = -1;
    value.defIndex = -1;
  }
  for (std::size_t b = 0; b < function.blocks.size(); ++b) {
    std::vector<Inst>& insts = function.blocks[b].insts;
    for (std::size_t i = 0; i < insts.size(); ++i) {
      for (int result : insts[i].results) {
        if (result < 0 || static_cast<std::size_t>(result) >= function.values.size()) continue;
        function.values[static_cast<std::size_t>(result)].defBlock = static_cast<int>(b);
        function.values[static_cast<std::size_t>(result)].defIndex = static_cast<int>(i);
      }
    }
  }
}

namespace {

/** One address slot of a function, and what the promotion decides about it. */
struct Slot {
  int addr = -1;
  bool local = false;
  int index = -1;
  bool promoted = false;
  int param = -1;    // the `Param` that replaced a parameter register, or -1
  int initial = -1;  // the `ConstNil` a load with no reaching store reads, or -1
};

/** A phi value and the slot it stands for. */
struct PhiRef {
  int value = -1;
  int slot = -1;
};

bool isAddressOp(Op op) { return op == Op::RegAddr || op == Op::LocalAddr || op == Op::SlotAddr; }

/** The slot a load or store addresses, or -1 when it addresses none. */
int addressedSlot(const Inst& inst, const std::vector<int>& slotOfAddr) {
  if (inst.op != Op::Load && inst.op != Op::Store) return -1;
  if (inst.operands.empty()) return -1;
  const int addr = inst.operands.back();
  if (addr < 0 || static_cast<std::size_t>(addr) >= slotOfAddr.size()) return -1;
  return slotOfAddr[static_cast<std::size_t>(addr)];
}

int addValue(Function& function, Type type) {
  Value value;
  value.type = type;
  function.values.push_back(value);
  return static_cast<int>(function.values.size()) - 1;
}

/**
 * The slots definitely assigned on every path to each block's entry, and on
 * every path out of it. A slot outside `in` at a load, or outside `out` at an
 * edge a phi reads, has no value yet, and what the frame holds there is `nil`.
 */
struct Assignment {
  std::vector<std::vector<bool>> in;
  std::vector<std::vector<bool>> out;
};

Assignment definitelyAssigned(const Function& function, const Cfg& cfg,
                              const std::vector<Slot>& slots) {
  const int n = static_cast<int>(function.blocks.size());
  const std::size_t count = slots.size();
  Assignment assigned;
  assigned.in.assign(static_cast<std::size_t>(n), std::vector<bool>(count, false));
  assigned.out.assign(static_cast<std::size_t>(n), std::vector<bool>(count, true));

  // A store is the only writer and the intersection only shrinks, so the
  // iteration reaches a fixed point.
  bool changed = true;
  while (changed) {
    changed = false;
    for (int b = 0; b < n; ++b) {
      std::vector<bool> entry(count, false);
      const std::vector<int>& preds = cfg.preds[static_cast<std::size_t>(b)];
      if (b != 0 && !preds.empty()) {
        for (std::size_t s = 0; s < count; ++s) {
          bool all = true;
          for (int p : preds) {
            if (!assigned.out[static_cast<std::size_t>(p)][s]) {
              all = false;
              break;
            }
          }
          entry[s] = all;
        }
      }
      if (b == 0) {
        // The caller filled the parameter registers.
        for (std::size_t s = 0; s < count; ++s) {
          if (!slots[s].local && slots[s].index >= 0 && slots[s].index < function.numParams)
            entry[s] = true;
        }
      }
      std::vector<bool> exit = entry;
      for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
        if (inst.op != Op::Store || inst.operands.size() != 2) continue;
        for (std::size_t s = 0; s < count; ++s) {
          if (slots[s].addr == inst.operands[1]) exit[s] = true;
        }
      }
      if (entry != assigned.in[static_cast<std::size_t>(b)] ||
          exit != assigned.out[static_cast<std::size_t>(b)]) {
        assigned.in[static_cast<std::size_t>(b)] = entry;
        assigned.out[static_cast<std::size_t>(b)] = exit;
        changed = true;
      }
    }
  }
  return assigned;
}

void promoteFunction(Function& function) {
  if (function.blocks.empty()) return;
  // The dead epilogue the compiler emits after a `return` is unreachable, and a
  // load there would lose the slot this pass takes away.
  dropUnreachableBlocks(function);
  const int n = static_cast<int>(function.blocks.size());
  const Cfg cfg = buildCfg(function);

  // The slots, in the order the entry block declares them.
  std::vector<Slot> slots;
  std::vector<int> slotOfAddr(function.values.size(), -1);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (!isAddressOp(inst.op) || inst.results.empty()) continue;
      Slot slot;
      slot.addr = inst.results[0];
      slot.local = inst.op == Op::LocalAddr;
      slot.index = static_cast<int>(inst.imm);
      slotOfAddr[static_cast<std::size_t>(slot.addr)] = static_cast<int>(slots.size());
      slots.push_back(slot);
    }
  }
  if (slots.empty()) return;

  // A slot nothing stores carries nothing to promote; a local a child proto
  // captures is a cell the closure holds, so its identity is observable.
  std::vector<int> stores(slots.size(), 0);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      const int s = addressedSlot(inst, slotOfAddr);
      if (s >= 0 && inst.op == Op::Store) ++stores[static_cast<std::size_t>(s)];
    }
  }
  const auto captured = [&function](int index) {
    for (int capturedIndex : function.capturedLocals) {
      if (capturedIndex == index) return true;
    }
    return false;
  };
  for (std::size_t s = 0; s < slots.size(); ++s) {
    const bool parameter =
        !slots[s].local && slots[s].index >= 0 && slots[s].index < function.numParams;
    if (stores[s] == 0 && !parameter) continue;
    if (slots[s].local && captured(slots[s].index)) continue;
    slots[s].promoted = true;
  }

  // Every slot's defs feed the iterated dominance frontier, which is where the
  // value depends on the path taken.
  const Dominators dom = computeDominators(function);
  std::vector<std::vector<int>> frontier(static_cast<std::size_t>(n));
  for (int b = 0; b < n; ++b) {
    const std::vector<int>& preds = cfg.preds[static_cast<std::size_t>(b)];
    if (preds.size() < 2 || dom.idom[static_cast<std::size_t>(b)] < 0) continue;
    const int stop = dom.idom[static_cast<std::size_t>(b)];
    for (int p : preds) {
      int runner = p;
      while (runner >= 0 && runner != stop) {
        std::vector<int>& here = frontier[static_cast<std::size_t>(runner)];
        if (std::find(here.begin(), here.end(), b) == here.end()) here.push_back(b);
        const int parent = dom.idom[static_cast<std::size_t>(runner)];
        if (parent == runner) break;
        runner = parent;
      }
    }
  }

  std::vector<int> leadingPhis(static_cast<std::size_t>(n), 0);
  std::vector<std::vector<PhiRef>> phisIn(static_cast<std::size_t>(n));
  for (std::size_t s = 0; s < slots.size(); ++s) {
    if (!slots[s].promoted) continue;
    std::vector<int> defs;
    for (int b = 0; b < n; ++b) {
      for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
        if (inst.op == Op::Store && addressedSlot(inst, slotOfAddr) == static_cast<int>(s)) {
          defs.push_back(b);
          break;
        }
      }
    }
    if (defs.empty()) continue;
    std::vector<int> work = defs;
    std::vector<bool> queued(static_cast<std::size_t>(n), false);
    std::vector<bool> placed(static_cast<std::size_t>(n), false);
    for (int b : defs) queued[static_cast<std::size_t>(b)] = true;
    while (!work.empty()) {
      const int x = work.back();
      work.pop_back();
      queued[static_cast<std::size_t>(x)] = false;
      for (int y : frontier[static_cast<std::size_t>(x)]) {
        if (placed[static_cast<std::size_t>(y)]) continue;
        placed[static_cast<std::size_t>(y)] = true;
        Inst phi;
        phi.op = Op::Phi;
        phi.operands.assign(cfg.preds[static_cast<std::size_t>(y)].size(), -1);
        phi.results = {addValue(function, Type::Dyn)};
        phisIn[static_cast<std::size_t>(y)].push_back(PhiRef{phi.results[0], static_cast<int>(s)});
        std::vector<Inst>& insts = function.blocks[static_cast<std::size_t>(y)].insts;
        insts.insert(insts.begin() + leadingPhis[static_cast<std::size_t>(y)], phi);
        ++leadingPhis[static_cast<std::size_t>(y)];
        if (!queued[static_cast<std::size_t>(y)]) {
          queued[static_cast<std::size_t>(y)] = true;
          work.push_back(y);
        }
      }
    }
  }

  // The value a slot has before it is first stored: a load that no store
  // reaches reads it, and so does an edge a phi reads that no store reaches.
  const Assignment assigned = definitelyAssigned(function, cfg, slots);
  const auto needsInitial = [&](std::size_t s) {
    for (int b = 0; b < n; ++b) {
      std::vector<bool> known = assigned.in[static_cast<std::size_t>(b)];
      for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
        if (addressedSlot(inst, slotOfAddr) != static_cast<int>(s)) continue;
        if (inst.op == Op::Store) {
          known[s] = true;
          continue;
        }
        if (!known[s]) return true;
      }
      for (const PhiRef& phi : phisIn[static_cast<std::size_t>(b)]) {
        if (phi.slot != static_cast<int>(s)) continue;
        for (int p : cfg.preds[static_cast<std::size_t>(b)]) {
          if (!assigned.out[static_cast<std::size_t>(p)][s]) return true;
        }
      }
    }
    return false;
  };
  for (std::size_t s = 0; s < slots.size(); ++s) {
    if (!slots[s].promoted || !needsInitial(s)) continue;
    slots[s].initial = addValue(function, Type::Nil);
  }

  // A promoted parameter register becomes a `Param` value.
  for (std::size_t s = 0; s < slots.size(); ++s) {
    if (!slots[s].promoted || slots[s].local) continue;
    if (slots[s].index < 0 || slots[s].index >= function.numParams) continue;
    slots[s].param = addValue(function, Type::Dyn);
  }

  // What each block defines, in order, so leaving it pops exactly what it
  // pushed.
  std::vector<std::vector<int>> definedIn(static_cast<std::size_t>(n));
  for (int b = 0; b < n; ++b) {
    for (const PhiRef& phi : phisIn[static_cast<std::size_t>(b)])
      definedIn[static_cast<std::size_t>(b)].push_back(phi.slot);
    for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
      const int s = addressedSlot(inst, slotOfAddr);
      if (s >= 0 && inst.op == Op::Store && slots[static_cast<std::size_t>(s)].promoted)
        definedIn[static_cast<std::size_t>(b)].push_back(s);
    }
  }

  // The rename, over the dominator tree, with one stack of values per slot.
  std::vector<std::vector<int>> stack(slots.size());
  for (std::size_t s = 0; s < slots.size(); ++s) {
    if (!slots[s].promoted) continue;
    if (slots[s].param >= 0) stack[s].push_back(slots[s].param);
    if (slots[s].initial >= 0) stack[s].push_back(slots[s].initial);
  }
  const auto top = [&stack](int slot) {
    const std::vector<int>& values = stack[static_cast<std::size_t>(slot)];
    return values.empty() ? -1 : values.back();
  };

  std::vector<int> replaced(function.values.size(), -1);
  struct Frame {
    int block = 0;
    std::size_t next = 0;
    bool entered = false;
  };
  std::vector<Frame> work;
  work.push_back(Frame{0, 0, false});
  while (!work.empty()) {
    Frame& frame = work.back();
    const int b = frame.block;
    if (!frame.entered) {
      frame.entered = true;
      for (const PhiRef& phi : phisIn[static_cast<std::size_t>(b)])
        stack[static_cast<std::size_t>(phi.slot)].push_back(phi.value);
      for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
        const int s = addressedSlot(inst, slotOfAddr);
        if (s < 0 || !slots[static_cast<std::size_t>(s)].promoted) continue;
        if (inst.op == Op::Store) {
          stack[static_cast<std::size_t>(s)].push_back(inst.operands[0]);
          continue;
        }
        const int value = top(s);
        if (inst.results.empty() || value < 0) continue;
        replaced[static_cast<std::size_t>(inst.results[0])] = value;
      }
      // A successor's phi takes this block's final value on the edge that
      // leads there.
      for (int successor : cfg.succs[static_cast<std::size_t>(b)]) {
        const std::vector<int>& preds = cfg.preds[static_cast<std::size_t>(successor)];
        std::vector<Inst>& insts = function.blocks[static_cast<std::size_t>(successor)].insts;
        for (const PhiRef& phi : phisIn[static_cast<std::size_t>(successor)]) {
          const int value = top(phi.slot);
          if (value < 0) continue;
          for (std::size_t p = 0; p < preds.size(); ++p) {
            if (preds[p] != b) continue;
            for (Inst& inst : insts) {
              if (inst.op == Op::Phi && inst.results[0] == phi.value && p < inst.operands.size())
                inst.operands[p] = value;
            }
          }
        }
      }
    }
    const std::vector<int>& children = dom.children[static_cast<std::size_t>(b)];
    if (frame.next < children.size()) {
      const int child = children[frame.next++];
      work.push_back(Frame{child, 0, false});
      continue;
    }
    for (std::size_t i = 0; i < definedIn[static_cast<std::size_t>(b)].size(); ++i) {
      std::vector<int>& values =
          stack[static_cast<std::size_t>(definedIn[static_cast<std::size_t>(b)][i])];
      if (!values.empty()) values.pop_back();
    }
    work.pop_back();
  }

  // Rewrite every use of a replaced value, then drop what the promotion made
  // dead: the load and the store, and the address itself.
  const auto resolve = [&replaced](int value) {
    while (value >= 0 && static_cast<std::size_t>(value) < replaced.size() &&
           replaced[static_cast<std::size_t>(value)] >= 0) {
      value = replaced[static_cast<std::size_t>(value)];
    }
    return value;
  };
  for (Block& block : function.blocks) {
    std::vector<Inst> kept;
    kept.reserve(block.insts.size());
    for (Inst& inst : block.insts) {
      for (int& operand : inst.operands) operand = resolve(operand);
      const int s = addressedSlot(inst, slotOfAddr);
      if (s >= 0 && slots[static_cast<std::size_t>(s)].promoted) continue;
      if (isAddressOp(inst.op) && !inst.results.empty()) {
        const int addr = inst.results[0];
        if (addr >= 0 && static_cast<std::size_t>(addr) < slotOfAddr.size() &&
            slotOfAddr[static_cast<std::size_t>(addr)] >= 0 &&
            slots[static_cast<std::size_t>(slotOfAddr[static_cast<std::size_t>(addr)])].promoted) {
          continue;
        }
      }
      kept.push_back(inst);
    }
    block.insts = std::move(kept);
  }

  // The `Param`s and the `ConstNil`s go at the top of the entry block, after
  // its phis.
  std::vector<Inst> prelude;
  for (const Slot& slot : slots) {
    if (slot.param < 0) continue;
    Inst inst;
    inst.op = Op::Param;
    inst.imm = slot.index;
    inst.results = {slot.param};
    prelude.push_back(inst);
  }
  for (const Slot& slot : slots) {
    if (slot.initial < 0) continue;
    Inst inst;
    inst.op = Op::ConstNil;
    inst.results = {slot.initial};
    prelude.push_back(inst);
  }
  std::vector<Inst>& entry = function.blocks[0].insts;
  entry.insert(entry.begin() + leadingPhis[0], prelude.begin(), prelude.end());

  // `params` names the values the caller passes, which are the `Param`s now.
  std::vector<int> params;
  for (const Slot& slot : slots) {
    if (slot.param >= 0) params.push_back(slot.param);
  }
  if (!params.empty()) function.params = params;

  compactValues(function);
  reindex(function);
#ifndef NDEBUG
  // `compactValues`/`reindex` are the pass's obligation, not an optional extra:
  // a later fold reads a value's definition through its cached site, so a stale
  // one is a mis-compile. This checks the invariant every debug build.
  verifyDefinitionSites(function);
#endif
}

}  // namespace

void promote(Module& module) {
  for (Function& function : module.functions) promoteFunction(function);
  module.promoted = true;
}

namespace {

/**
 * The constant a value holds, when its definition is a constant of that kind.
 * A pass may only fold what the lift proved, so this asks the defining
 * instruction rather than a type table.
 */
bool constantOf(const Function& function, int value, Op kind, Inst& out) {
  if (value < 0 || static_cast<std::size_t>(value) >= function.values.size()) return false;
  const Value& definition = function.values[static_cast<std::size_t>(value)];
  if (definition.defBlock < 0 || definition.defIndex < 0) return false;
  if (static_cast<std::size_t>(definition.defBlock) >= function.blocks.size()) return false;
  const Block& block = function.blocks[static_cast<std::size_t>(definition.defBlock)];
  if (static_cast<std::size_t>(definition.defIndex) >= block.insts.size()) return false;
  const Inst& inst = block.insts[static_cast<std::size_t>(definition.defIndex)];
  if (inst.op != kind) return false;
  out = inst;
  return true;
}

bool intConstantOf(const Function& function, int value, std::int64_t& out) {
  Inst inst;
  if (!constantOf(function, value, Op::ConstInt, inst)) return false;
  out = inst.imm;
  return true;
}

bool boolConstantOf(const Function& function, int value, bool& out) {
  Inst inst;
  if (!constantOf(function, value, Op::ConstBool, inst)) return false;
  out = inst.imm != 0;
  return true;
}

bool nilConstantOf(const Function& function, int value) {
  Inst inst;
  return constantOf(function, value, Op::ConstNil, inst);
}

bool stringConstantOf(const Function& function, int value, std::string& out) {
  Inst inst;
  if (!constantOf(function, value, Op::ConstStr, inst)) return false;
  out = inst.text;
  return true;
}

bool doubleConstantOf(const Function& function, int value, double& out) {
  Inst inst;
  if (!constantOf(function, value, Op::ConstDouble, inst)) return false;
  out = inst.fimm;
  return true;
}

// The VM's `int` arithmetic wraps: `ops::binary` goes through `uint64_t` so the
// signed overflow is defined, and the fold has to produce the same bits.
std::int64_t wrapAdd(std::int64_t a, std::int64_t b) {
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}
std::int64_t wrapSub(std::int64_t a, std::int64_t b) {
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b));
}
std::int64_t wrapMul(std::int64_t a, std::int64_t b) {
  return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}

void makeConstantInt(Inst& inst, std::int64_t value) {
  inst.op = Op::ConstInt;
  inst.imm = value;
  inst.operands.clear();
  inst.mayRaise = false;
}

void makeConstantBool(Inst& inst, bool value) {
  inst.op = Op::ConstBool;
  inst.imm = value ? 1 : 0;
  inst.operands.clear();
  inst.mayRaise = false;
}

void makeConstantDouble(Inst& inst, double value) {
  inst.op = Op::ConstDouble;
  inst.fimm = value;
  inst.operands.clear();
  inst.mayRaise = false;
}

bool foldBin(const Function& function, Inst& inst) {
  if (inst.operands.size() != 2) return false;
  std::int64_t a = 0;
  std::int64_t b = 0;
  if (!intConstantOf(function, inst.operands[0], a)) return false;
  if (!intConstantOf(function, inst.operands[1], b)) return false;
  switch (static_cast<BinOp>(inst.imm)) {
    case BinOp::Add:
      makeConstantInt(inst, wrapAdd(a, b));
      return true;
    case BinOp::Sub:
      makeConstantInt(inst, wrapSub(a, b));
      return true;
    case BinOp::Mul:
      makeConstantInt(inst, wrapMul(a, b));
      return true;
    case BinOp::Div:
      // The runtime raises on a zero divisor and guards `INT64_MIN / -1`; a
      // fold would replace an error (or the guard's value) with a constant.
      if (b == 0 || (a == INT64_MIN && b == -1)) return false;
      makeConstantInt(inst, a / b);
      return true;
    case BinOp::Mod:
      if (b == 0 || (a == INT64_MIN && b == -1)) return false;
      makeConstantInt(inst, a % b);
      return true;
    case BinOp::Band:
      makeConstantInt(inst, a & b);
      return true;
    case BinOp::Bor:
      makeConstantInt(inst, a | b);
      return true;
    case BinOp::Bxor:
      makeConstantInt(inst, a ^ b);
      return true;
    default:
      // `Pow` is a floating operation, and a shift's count semantics (a negative
      // or wide count) belong to the helper, not to this fold.
      return false;
  }
}

bool foldCmp(const Function& function, Inst& inst) {
  if (inst.operands.size() != 2) return false;
  const CmpOp op = static_cast<CmpOp>(inst.imm);
  const int left = inst.operands[0];
  const int right = inst.operands[1];
  std::int64_t a = 0;
  std::int64_t b = 0;
  if (intConstantOf(function, left, a) && intConstantOf(function, right, b)) {
    bool result = false;
    switch (op) {
      case CmpOp::Eq:
        result = a == b;
        break;
      case CmpOp::Ne:
        result = a != b;
        break;
      case CmpOp::Lt:
        result = a < b;
        break;
      case CmpOp::Le:
        result = a <= b;
        break;
      case CmpOp::Gt:
        result = a > b;
        break;
      case CmpOp::Ge:
        result = a >= b;
        break;
    }
    makeConstantBool(inst, result);
    return true;
  }
  // Equality is the only comparison two non-numbers share, and each kind
  // answers it its own way: a bool by value, nil equals nil, a string by
  // content, a double by its number. A mixed pair is not equal, which the lift
  // cannot prove for a constant of each side, so it is left alone.
  if (op != CmpOp::Eq && op != CmpOp::Ne) return false;
  bool equal = false;
  bool first = false;
  bool second = false;
  std::string firstText;
  std::string secondText;
  double x = 0.0;
  double y = 0.0;
  if (boolConstantOf(function, left, first) && boolConstantOf(function, right, second)) {
    equal = first == second;
  } else if (nilConstantOf(function, left) && nilConstantOf(function, right)) {
    equal = true;
  } else if (stringConstantOf(function, left, firstText) &&
             stringConstantOf(function, right, secondText)) {
    equal = firstText == secondText;
  } else if (doubleConstantOf(function, left, x) && doubleConstantOf(function, right, y)) {
    equal = x == y;
  } else {
    return false;
  }
  makeConstantBool(inst, op == CmpOp::Eq ? equal : !equal);
  return true;
}

bool foldUn(const Function& function, Inst& inst) {
  if (inst.operands.size() != 1) return false;
  const int operand = inst.operands[0];
  switch (static_cast<UnaryOp>(inst.imm)) {
    case UnaryOp::Negate: {
      std::int64_t value = 0;
      if (intConstantOf(function, operand, value)) {
        makeConstantInt(inst, wrapSub(0, value));
        return true;
      }
      double number = 0.0;
      if (doubleConstantOf(function, operand, number)) {
        makeConstantDouble(inst, -number);
        return true;
      }
      return false;
    }
    case UnaryOp::Not: {
      // Only `false` and `nil` are falsy (`Value::truthy`), so a constant of
      // any other kind answers `false` without asking the runtime.
      bool value = false;
      if (boolConstantOf(function, operand, value)) {
        makeConstantBool(inst, !value);
        return true;
      }
      std::int64_t integer = 0;
      double number = 0.0;
      std::string text;
      const bool isNil = nilConstantOf(function, operand);
      if (isNil || intConstantOf(function, operand, integer) ||
          doubleConstantOf(function, operand, number) ||
          stringConstantOf(function, operand, text)) {
        makeConstantBool(inst, isNil);
        return true;
      }
      return false;
    }
    case UnaryOp::BitNot: {
      std::int64_t value = 0;
      if (!intConstantOf(function, operand, value)) return false;
      makeConstantInt(inst, ~value);
      return true;
    }
  }
  return false;
}

bool foldConstants(Function& function) {
  bool changed = false;
  for (Block& block : function.blocks) {
    for (Inst& inst : block.insts) {
      switch (inst.op) {
        case Op::Bin:
          changed = foldBin(function, inst) || changed;
          break;
        case Op::Cmp:
          changed = foldCmp(function, inst) || changed;
          break;
        case Op::Un:
          changed = foldUn(function, inst) || changed;
          break;
        default:
          break;
      }
    }
  }
  return changed;
}

int resolveCopy(const std::vector<int>& replaced, int value) {
  int current = value;
  // A `Move` chain is acyclic in SSA (the source is defined before the move),
  // but a malformed module could still loop; the bound makes the walk total.
  for (std::size_t steps = 0; steps < replaced.size(); ++steps) {
    if (current < 0 || static_cast<std::size_t>(current) >= replaced.size()) break;
    const int next = replaced[static_cast<std::size_t>(current)];
    if (next < 0) break;
    current = next;
  }
  return current;
}

bool propagateCopies(Function& function) {
  std::vector<int> replaced(function.values.size(), -1);
  bool any = false;
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::Move || inst.results.size() != 1 || inst.operands.size() != 1) continue;
      replaced[static_cast<std::size_t>(inst.results[0])] = inst.operands[0];
      any = true;
    }
  }
  if (!any) return false;
  for (Block& block : function.blocks) {
    for (Inst& inst : block.insts) {
      for (int& operand : inst.operands) operand = resolveCopy(replaced, operand);
    }
    std::vector<Inst> kept;
    kept.reserve(block.insts.size());
    for (Inst& inst : block.insts) {
      if (inst.op == Op::Move && inst.results.size() == 1 && inst.operands.size() == 1) continue;
      kept.push_back(std::move(inst));
    }
    block.insts = std::move(kept);
  }
  // Erasing the copies moved every instruction that followed one, so the
  // cached definition sites no longer describe the function. `foldBin`,
  // `foldCmp` and `foldUn` read a value's definition through `defIndex`, so
  // without this a later fold in the same fixed-point loop reads whatever
  // instruction slid into the slot -- a `"a" + "b"` folded into the `const.int`
  // that happened to land there.
  reindex(function);
  return true;
}

/**
 * Whether an instruction is safe to drop when nothing reads its result: no side
 * effect, no allocation and no runtime error the program could observe. The
 * list is deliberately short -- an operation that allocates (a string
 * concatenation) or raises is never on it.
 */
bool droppable(const Inst& inst) {
  if (inst.results.empty() || inst.mayRaise) return false;
  switch (inst.op) {
    case Op::ConstInt:
    case Op::ConstDouble:
    case Op::ConstFloat:
    case Op::ConstStr:
    case Op::ConstBool:
    case Op::ConstNil:
    case Op::Move:
    case Op::Cmp:
    case Op::Un:
    case Op::Phi:
      return true;
    default:
      return false;
  }
}

bool eliminateDeadCode(Function& function) {
  bool changed = false;
  bool again = true;
  while (again) {
    again = false;
    std::vector<bool> used(function.values.size(), false);
    for (const Block& block : function.blocks) {
      for (const Inst& inst : block.insts) {
        for (int operand : inst.operands) {
          if (operand >= 0 && static_cast<std::size_t>(operand) < used.size())
            used[static_cast<std::size_t>(operand)] = true;
        }
      }
    }
    for (Block& block : function.blocks) {
      std::vector<Inst> kept;
      kept.reserve(block.insts.size());
      for (Inst& inst : block.insts) {
        bool dead = droppable(inst);
        for (int result : inst.results) {
          if (result < 0 || static_cast<std::size_t>(result) >= used.size()) continue;
          if (used[static_cast<std::size_t>(result)]) dead = false;
        }
        if (!dead) {
          kept.push_back(std::move(inst));
          continue;
        }
        again = true;
        changed = true;
      }
      block.insts = std::move(kept);
    }
  }
  return changed;
}

/**
 * An instruction whose value the loop cannot change: a constant has no input,
 * and a global read has none either -- it is hoisted only when nothing inside
 * the loop can write a global, which is why the loop is scanned for a `Call`
 * (a callee may store one) and for `StoreGlobal`.
 */
bool isLoopInvariant(const Inst& inst, bool loopWritesGlobals) {
  switch (inst.op) {
    case Op::ConstInt:
    case Op::ConstBool:
    case Op::ConstNil:
    case Op::ConstDouble:
    case Op::ConstFloat:
    case Op::ConstStr:
      return true;
    case Op::LoadGlobal:
      return !loopWritesGlobals;
    default:
      return false;
  }
}

/**
 * A function with no constant and no global read has nothing this pass can
 * hoist, and that is most of them: the CFG and the dominators are the expensive
 * part of a round, so they are built only once a candidate exists.
 */
bool hasHoistable(const Function& function) {
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      // With no loop to ask about, a global read counts as a candidate too.
      if (isLoopInvariant(inst, false)) return true;
    }
  }
  return false;
}

/**
 * The natural loop a header closes -- the header, every latch the header
 * dominates, and everything that reaches a latch without passing the header --
 * and the block outside it the header is entered from. Several entries (or
 * none) answer `-1`: with no single preheader there is nowhere to put an
 * instruction that dominates every iteration.
 */
struct NaturalLoop {
  std::vector<char> members;
  int preheader = -1;
};

NaturalLoop naturalLoop(const Cfg& cfg, const Dominators& dom, int header) {
  NaturalLoop loop;
  loop.members.assign(cfg.preds.size(), 0);
  loop.members[static_cast<std::size_t>(header)] = 1;
  // The latches are the header's predecessors it dominates; every other
  // predecessor is the entry, which is what the preheader is. Seeding the walk
  // with *every* latch is what makes a header with two back edges one loop
  // rather than two, so the body a global write is looked for in is the whole
  // body and the entry does not look like a member.
  std::vector<int> work;
  for (const int pred : cfg.preds[static_cast<std::size_t>(header)]) {
    if (pred == header || !dom.dominates(header, pred)) continue;
    work.push_back(pred);
  }
  if (work.empty()) {
    loop.preheader = -1;
    return loop;
  }
  while (!work.empty()) {
    const int b = work.back();
    work.pop_back();
    if (loop.members[static_cast<std::size_t>(b)] != 0) continue;
    loop.members[static_cast<std::size_t>(b)] = 1;
    for (const int pred : cfg.preds[static_cast<std::size_t>(b)]) {
      if (pred == header || loop.members[static_cast<std::size_t>(pred)] != 0) continue;
      work.push_back(pred);
    }
  }
  for (const int pred : cfg.preds[static_cast<std::size_t>(header)]) {
    if (loop.members[static_cast<std::size_t>(pred)] != 0) continue;
    if (loop.preheader >= 0) {
      loop.preheader = -1;
      return loop;
    }
    loop.preheader = pred;
  }
  return loop;
}

bool hoistRound(Function& function, const Cfg& cfg, const Dominators& dom) {
  const int n = static_cast<int>(function.blocks.size());
  bool changed = false;
  for (int header = 0; header < n; ++header) {
    const NaturalLoop loop = naturalLoop(cfg, dom, header);
    // The one block outside the loop has to be the one every iteration comes
    // through, or the hoisted instruction no longer dominates its uses.
    if (loop.preheader < 0 || !dom.dominates(loop.preheader, header)) continue;
    bool loopWritesGlobals = false;
    for (int b = 0; b < n && !loopWritesGlobals; ++b) {
      if (loop.members[static_cast<std::size_t>(b)] == 0) continue;
      for (const Inst& inst : function.blocks[static_cast<std::size_t>(b)].insts) {
        if (inst.op == Op::StoreGlobal || inst.op == Op::Call) {
          loopWritesGlobals = true;
          break;
        }
      }
    }
    for (int b = 0; b < n; ++b) {
      // `header` dominates every member of a reducible loop; checking it is
      // what makes the hoist safe on a shape that is not.
      if (loop.members[static_cast<std::size_t>(b)] == 0) continue;
      if (b != header && !dom.dominates(header, b)) continue;
      std::vector<Inst>& insts = function.blocks[static_cast<std::size_t>(b)].insts;
      std::size_t i = 0;
      while (i < insts.size()) {
        if (!isLoopInvariant(insts[i], loopWritesGlobals)) {
          ++i;
          continue;
        }
        Inst hoisted = std::move(insts[i]);
        insts.erase(insts.begin() + static_cast<std::ptrdiff_t>(i));
        std::vector<Inst>& target = function.blocks[static_cast<std::size_t>(loop.preheader)].insts;
        const std::ptrdiff_t terminator = target.empty() ? 0 : 1;
        target.insert(target.end() - terminator, std::move(hoisted));
        changed = true;
      }
    }
  }
  if (changed) reindex(function);
  return changed;
}

/** `liveOut[b]`: the values live when block `b` finishes. */
std::vector<std::vector<char>> livenessOf(const Function& function) {
  const std::size_t n = function.values.size();
  const std::size_t blocks = function.blocks.size();
  std::vector<std::vector<char>> liveIn(blocks, std::vector<char>(n, 0));
  std::vector<std::vector<char>> liveOut(blocks, std::vector<char>(n, 0));
  const Cfg cfg = buildCfg(function);
  const auto addOperands = [&](const Inst& inst, std::vector<char>& set) {
    for (const int operand : inst.operands)
      if (operand >= 0 && static_cast<std::size_t>(operand) < n)
        set[static_cast<std::size_t>(operand)] = 1;
  };
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t r = blocks; r-- > 0;) {
      std::vector<char> out(n, 0);
      for (const int successor : cfg.succs[r]) {
        for (std::size_t v = 0; v < n; ++v)
          out[v] = out[v] || liveIn[static_cast<std::size_t>(successor)][v];
      }
      std::vector<char> in = out;
      for (std::size_t i = function.blocks[r].insts.size(); i-- > 0;) {
        const Inst& inst = function.blocks[r].insts[i];
        for (const int result : inst.results)
          if (result >= 0 && static_cast<std::size_t>(result) < n)
            in[static_cast<std::size_t>(result)] = 0;
        addOperands(inst, in);
      }
      if (in != liveIn[r] || out != liveOut[r]) {
        liveIn[r] = std::move(in);
        liveOut[r] = std::move(out);
        changed = true;
      }
    }
  }
  return liveOut;
}

/**
 * Is `value` live just before instruction `index` of `block`? The walk starts
 * from the block's live-out set and undoes each instruction above the point,
 * which is the same transfer the fixpoint used.
 */
bool liveAt(const Function& function, const std::vector<std::vector<char>>& liveOut, int value,
            int block, int index) {
  if (value < 0 || static_cast<std::size_t>(value) >= function.values.size()) return false;
  if (block < 0 || static_cast<std::size_t>(block) >= function.blocks.size()) return false;
  const std::vector<Inst>& insts = function.blocks[static_cast<std::size_t>(block)].insts;
  std::vector<char> live = liveOut[static_cast<std::size_t>(block)];
  for (std::size_t i = insts.size(); i-- > static_cast<std::size_t>(index);) {
    const Inst& inst = insts[i];
    for (const int result : inst.results)
      if (result >= 0 && static_cast<std::size_t>(result) < live.size())
        live[static_cast<std::size_t>(result)] = 0;
    for (const int operand : inst.operands)
      if (operand >= 0 && static_cast<std::size_t>(operand) < live.size())
        live[static_cast<std::size_t>(operand)] = 1;
  }
  return live[static_cast<std::size_t>(value)] != 0;
}

/** Is `value` live just after instruction `index` of `block`? */
bool liveAfter(const Function& function, const std::vector<std::vector<char>>& liveOut, int value,
               int block, int index) {
  if (index + 1 < 0) return false;
  return liveAt(function, liveOut, value, block, index + 1);
}

void optimizeFunction(Function& function) {
  if (function.blocks.empty()) return;
  bool changed = true;
  while (changed) {
    changed = foldConstants(function);
    changed = propagateCopies(function) || changed;
  }
  if (hasHoistable(function)) {
    // Hoisting moves instructions between blocks and never adds, removes or
    // retargets one, so the CFG and its dominators are the same for every
    // round -- and `computeDominators` is the expensive part of a round.
    const Cfg cfg = buildCfg(function);
    const Dominators dom = computeDominators(function);
    for (int round = 0; round < 32 && hoistRound(function, cfg, dom); ++round) {
    }
  }
  eliminateDeadCode(function);
  compactValues(function);
  reindex(function);
#ifndef NDEBUG
  verifyDefinitionSites(function);
#endif
}

}  // namespace

void optimize(Module& module) {
  for (Function& function : module.functions) optimizeFunction(function);
  module.optimized = true;
}

namespace {

/**
 * Every value whose own definition proves it `Int` under the current slot
 * answers. A slot answers through the `Load` that reads it, which is the only
 * edge the proof can go round in a cycle (`x = x + 1` reads the slot the store
 * writes), so the caller narrows the slots and asks again.
 */
std::vector<char> proveInts(const Function& function, const std::vector<char>& slotInt) {
  const std::size_t count = function.values.size();
  std::vector<char> isInt(count, 0);
  auto operandIsInt = [&](int value) {
    if (value < 0 || static_cast<std::size_t>(value) >= count) return false;
    if (function.values[static_cast<std::size_t>(value)].type == Type::Int) return true;
    return isInt[static_cast<std::size_t>(value)] != 0;
  };
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.results.empty()) continue;
      const int result = inst.results.at(0);
      if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
      bool proven = false;
      switch (inst.op) {
        case Op::ConstInt:
          proven = true;
          break;
        case Op::Move:
          proven = inst.operands.size() == 1 && operandIsInt(inst.operands.at(0));
          break;
        case Op::Un: {
          const UnaryOp op = static_cast<UnaryOp>(inst.imm);
          proven = inst.operands.size() == 1 && (op == UnaryOp::Negate || op == UnaryOp::BitNot) &&
                   operandIsInt(inst.operands.at(0));
          break;
        }
        case Op::Bin:
          // `Pow` is the one arithmetic operator that answers a double; every
          // other one on two ints answers an int, wrapping as the runtime does.
          proven = inst.operands.size() == 2 && static_cast<BinOp>(inst.imm) != BinOp::Pow &&
                   operandIsInt(inst.operands.at(0)) && operandIsInt(inst.operands.at(1));
          break;
        case Op::Phi: {
          proven = !inst.operands.empty();
          for (int operand : inst.operands) proven = proven && operandIsInt(operand);
          break;
        }
        case Op::Load: {
          const int address = inst.operands.empty() ? -1 : inst.operands.at(0);
          proven = address >= 0 && static_cast<std::size_t>(address) < count &&
                   slotInt[static_cast<std::size_t>(address)] != 0;
          break;
        }
        default:
          break;
      }
      if (proven) isInt[static_cast<std::size_t>(result)] = 1;
    }
  }
  return isInt;
}

/**
 * The promotion slots that hold an `Int` on every path: at least one store, and
 * every value stored through the slot proved `Int`. A slot nothing stores reads
 * a cell the frame never wrote, so it is never proved.
 */
std::vector<char> proveSlots(const Function& function, const std::vector<char>& slotAddress,
                             const std::vector<char>& isInt) {
  const std::size_t count = function.values.size();
  std::vector<char> next = slotAddress;
  std::vector<char> stored(count, 0);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::Store || inst.operands.size() != 2) continue;
      const int address = inst.operands.at(1);
      if (address < 0 || static_cast<std::size_t>(address) >= count) continue;
      if (slotAddress[static_cast<std::size_t>(address)] == 0) continue;
      stored[static_cast<std::size_t>(address)] = 1;
      const int value = inst.operands.at(0);
      const bool valueIsInt = value >= 0 && static_cast<std::size_t>(value) < count &&
                              (function.values[static_cast<std::size_t>(value)].type == Type::Int ||
                               isInt[static_cast<std::size_t>(value)] != 0);
      if (!valueIsInt) next[static_cast<std::size_t>(address)] = 0;
    }
  }
  for (std::size_t v = 0; v < count; ++v) {
    if (slotAddress[v] != 0 && stored[v] == 0) next[v] = 0;
  }
  return next;
}

/**
 * Every value the `int` proof left `Dyn` whose own definition proves it
 * `Double`, under the current slot answers. Same shape and same soundness as
 * `proveInts`: assuming a slot holds a `double` is only kept while a store
 * contradicts it, which is what lets a `double` accumulator (`x = x * 2.0`)
 * prove itself. A mixed pair stays unknown -- the runtime promotes it, but
 * trusting that would mean trusting the promotion of every operator -- and a
 * value the `int` proof claimed is never re-typed here.
 */
std::vector<char> proveDoubles(const Function& function, const std::vector<char>& slotDouble,
                               const std::vector<char>& isInt) {
  const std::size_t count = function.values.size();
  std::vector<char> isDouble(count, 0);
  auto operandIsDouble = [&](int value) {
    if (value < 0 || static_cast<std::size_t>(value) >= count) return false;
    const Value& operand = function.values[static_cast<std::size_t>(value)];
    if (operand.type == Type::Double) return true;
    if (operand.type != Type::Dyn) return false;
    if (isInt[static_cast<std::size_t>(value)] != 0) return false;
    return isDouble[static_cast<std::size_t>(value)] != 0;
  };
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.results.empty()) continue;
      const int result = inst.results.at(0);
      if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
      bool proven = false;
      switch (inst.op) {
        case Op::ConstDouble:
          proven = true;
          break;
        case Op::Move:
          proven = inst.operands.size() == 1 && operandIsDouble(inst.operands.at(0));
          break;
        case Op::Un:
          proven = inst.operands.size() == 1 && static_cast<UnaryOp>(inst.imm) == UnaryOp::Negate &&
                   operandIsDouble(inst.operands.at(0));
          break;
        case Op::Bin: {
          // The arithmetic five plus `Pow`; the bitwise operators and the
          // shifts have no `double` form at all.
          const BinOp op = static_cast<BinOp>(inst.imm);
          const bool arithmetic = op == BinOp::Add || op == BinOp::Sub || op == BinOp::Mul ||
                                  op == BinOp::Div || op == BinOp::Mod || op == BinOp::Pow;
          proven = arithmetic && inst.operands.size() == 2 &&
                   operandIsDouble(inst.operands.at(0)) && operandIsDouble(inst.operands.at(1));
          break;
        }
        case Op::Phi: {
          proven = !inst.operands.empty();
          for (int operand : inst.operands) proven = proven && operandIsDouble(operand);
          break;
        }
        case Op::Load: {
          const int address = inst.operands.empty() ? -1 : inst.operands.at(0);
          proven = address >= 0 && static_cast<std::size_t>(address) < count &&
                   slotDouble[static_cast<std::size_t>(address)] != 0;
          break;
        }
        default:
          break;
      }
      if (proven) isDouble[static_cast<std::size_t>(result)] = 1;
    }
  }
  return isDouble;
}

/**
 * The promotion slots that hold a `double` on every path, for the slots the
 * `int` proof did not take: at least one store, and every value stored through
 * the slot proved `double`. A slot nothing stores reads a cell the frame never
 * wrote, so it is never proved.
 */
std::vector<char> proveSlotDoubles(const Function& function, const std::vector<char>& slotAddress,
                                   const std::vector<char>& slotInt,
                                   const std::vector<char>& isDouble) {
  const std::size_t count = function.values.size();
  std::vector<char> next = slotAddress;
  for (std::size_t v = 0; v < count; ++v) {
    if (slotInt[v] != 0) next[v] = 0;
  }
  std::vector<char> stored(count, 0);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::Store || inst.operands.size() != 2) continue;
      const int address = inst.operands.at(1);
      if (address < 0 || static_cast<std::size_t>(address) >= count) continue;
      if (slotAddress[static_cast<std::size_t>(address)] == 0) continue;
      stored[static_cast<std::size_t>(address)] = 1;
      const int value = inst.operands.at(0);
      const bool valueIsDouble =
          value >= 0 && static_cast<std::size_t>(value) < count &&
          (function.values[static_cast<std::size_t>(value)].type == Type::Double ||
           isDouble[static_cast<std::size_t>(value)] != 0);
      if (!valueIsDouble) next[static_cast<std::size_t>(address)] = 0;
    }
  }
  for (std::size_t v = 0; v < count; ++v) {
    if (slotAddress[v] != 0 && stored[v] == 0) next[v] = 0;
  }
  return next;
}

void refineFunctionTypes(Function& function) {
  const std::size_t count = function.values.size();
  if (count == 0) return;
  std::vector<char> slotAddress(count, 0);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::SlotAddr || inst.results.empty()) continue;
      const int result = inst.results.at(0);
      if (result >= 0 && static_cast<std::size_t>(result) < count)
        slotAddress[static_cast<std::size_t>(result)] = 1;
    }
  }
  // The optimistic answer for a promotion slot. Each round can only withdraw a
  // proof, never add one, so the loop settles; the bound is the number of slots,
  // and `count + 1` covers a degenerate function with one value per slot.
  std::vector<char> slotInt = slotAddress;
  std::vector<char> isInt(count, 0);
  for (std::size_t round = 0; round <= count + 1; ++round) {
    isInt = proveInts(function, slotInt);
    const std::vector<char> next = proveSlots(function, slotAddress, isInt);
    bool changed = false;
    for (std::size_t v = 0; v < count; ++v) {
      if (next[v] != slotInt[v]) {
        slotInt[v] = next[v];
        changed = true;
      }
    }
    if (!changed) break;
  }
  // The `double` half runs after the `int` one and only for what it left
  // `Dyn`, so the two proofs cannot disagree about a value and the `int`
  // answer -- which the inline arithmetic and the promoted loops read -- is
  // exactly the one it was before (BACKLOG item 42c).
  std::vector<char> slotDouble = slotAddress;
  std::vector<char> isDouble(count, 0);
  for (std::size_t round = 0; round <= count + 1; ++round) {
    isDouble = proveDoubles(function, slotDouble, isInt);
    const std::vector<char> next = proveSlotDoubles(function, slotAddress, slotInt, isDouble);
    bool changed = false;
    for (std::size_t v = 0; v < count; ++v) {
      if (next[v] != slotDouble[v]) {
        slotDouble[v] = next[v];
        changed = true;
      }
    }
    if (!changed) break;
  }
  for (std::size_t v = 0; v < count; ++v) {
    Value& value = function.values[v];
    if (value.type == Type::Addr) continue;
    // Only `Dyn` is replaced: a type the lift already proved is never widened,
    // and `Addr` names storage rather than a value.
    if (isInt[v] != 0) {
      value.type = Type::Int;
    } else if (isDouble[v] != 0) {
      value.type = Type::Double;
    }
  }
}

}  // namespace

void refineTypes(Module& module) {
  for (Function& function : module.functions) refineFunctionTypes(function);
}

namespace {

/** One `Load` result or one stored value, and where the instruction runs. */
struct LoadSite {
  int value;
  int block;
  int index;
};

/**
 * Whether the emitter reads operand `index` of `inst` through its `placeOf`
 * (docs/aot-ir.md §12.6). Every other row takes an operand out of the value's
 * own frame slot (`loadSlotRaw`: the argument window, a member access, an
 * index, an iteration, a helper's input), so a value those rows read cannot be
 * coalesced with the slot it was loaded from -- the load no longer writes it.
 */
bool readsThroughPlace(const Inst& inst, std::size_t index) {
  switch (inst.op) {
    case Op::Move:
    case Op::Cmp:
    case Op::CondBr:
    case Op::Ret:
    case Op::Halt:
      return true;
    case Op::Store:
      // Operand 0 is the value; operand 1 is the address, which the store
      // reaches through the slot plan, not through `placeOf`.
      return index == 0;
    case Op::Bin: {
      // `add`/`sub`/`mul` hand their operands to the inline body as places;
      // `div`/`mod`/`pow`, the bitwise forms and the shifts read the slots.
      const auto op = static_cast<BinOp>(inst.imm);
      return op == BinOp::Add || op == BinOp::Sub || op == BinOp::Mul;
    }
    default:
      return false;
  }
}

}  // namespace

int coalescedLoadHome(const Function& function, const std::vector<int>& slotHomes, int value) {
  if (value < 0 || static_cast<std::size_t>(value) >= function.values.size()) return -1;
  const Value& def = function.values[static_cast<std::size_t>(value)];
  if (def.type != Type::Int) return -1;
  if (def.defBlock < 0 || def.defIndex < 0) return -1;
  if (static_cast<std::size_t>(def.defBlock) >= function.blocks.size()) return -1;
  const std::vector<Inst>& insts = function.blocks[static_cast<std::size_t>(def.defBlock)].insts;
  if (static_cast<std::size_t>(def.defIndex) >= insts.size()) return -1;
  const Inst& inst = insts[static_cast<std::size_t>(def.defIndex)];
  if (inst.op != Op::Load || inst.operands.size() != 1) return -1;
  const int address = inst.operands.at(0);
  if (address < 0 || static_cast<std::size_t>(address) >= slotHomes.size()) return -1;
  return slotHomes[static_cast<std::size_t>(address)];
}

std::vector<int> planSlotHomes(const Function& function) {
  const std::size_t count = function.values.size();
  std::vector<int> homes(count, -1);
  struct Slot {
    std::int64_t number = 0;
    int address = -1;
  };
  std::vector<Slot> slots;
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::SlotAddr || inst.results.empty()) continue;
      const int address = inst.results.at(0);
      if (address < 0 || static_cast<std::size_t>(address) >= count) continue;
      slots.push_back({inst.imm, address});
    }
  }
  if (slots.empty()) return homes;
  // `Iter` writes its cursor and its paired value straight into their slots
  // (`storeRaw`), past the register a home would use, so a slot an iteration
  // writes is never homed: the register would keep the previous turn's value
  // and the loop would read a stale cursor.
  std::vector<char> iterWritten(count, 0);
  {
    std::vector<int> iterValues;
    for (const Block& block : function.blocks) {
      for (const Inst& inst : block.insts) {
        if (inst.op != Op::Iter) continue;
        for (const int result : inst.results) iterValues.push_back(result);
      }
    }
    if (!iterValues.empty()) {
      for (const Block& block : function.blocks) {
        for (const Inst& inst : block.insts) {
          if (inst.op != Op::Store || inst.operands.size() != 2) continue;
          const int value = inst.operands.at(0);
          const int address = inst.operands.at(1);
          if (address < 0 || static_cast<std::size_t>(address) >= count) continue;
          if (std::find(iterValues.begin(), iterValues.end(), value) == iterValues.end()) continue;
          iterWritten[static_cast<std::size_t>(address)] = 1;
        }
      }
    }
  }
  // Slot order, so the answer does not depend on the order the blocks happen to
  // be listed in, and two builds of one source decide the same way.
  std::sort(slots.begin(), slots.end(),
            [](const Slot& a, const Slot& b) { return a.number < b.number; });
  // The promotion form's slot table, in block order, and the assignment
  // analysis over it: a homed slot's register holds garbage until its first
  // store, so every load must follow a store on every path. The analysis indexes
  // by position in this table, not by the slot's own number.
  std::vector<ir::Slot> table;
  std::vector<int> columnOf(count, -1);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (!isAddressOp(inst.op) || inst.results.empty()) continue;
      ir::Slot entry;
      entry.addr = inst.results.at(0);
      entry.local = inst.op == Op::LocalAddr;
      entry.index = static_cast<int>(inst.imm);
      if (entry.addr >= 0 && static_cast<std::size_t>(entry.addr) < count) {
        columnOf[static_cast<std::size_t>(entry.addr)] = static_cast<int>(table.size());
      }
      table.push_back(entry);
    }
  }
  const Assignment assigned = table.empty() ? Assignment{} : definitelyAssigned(function, buildCfg(function), table);
  // The values some row reads out of their own slot, in one pass: a load from a
  // homed slot is coalesced into the register (§12.5), so a slot any of whose
  // loads has such a reader stays in memory -- the value's slot would then hold
  // whatever the previous turn wrote.
  std::vector<char> rawRead(count, 0);
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      for (std::size_t k = 0; k < inst.operands.size(); ++k) {
        const int operand = inst.operands.at(k);
        if (operand < 0 || static_cast<std::size_t>(operand) >= count) continue;
        if (readsThroughPlace(inst, k)) continue;
        rawRead[static_cast<std::size_t>(operand)] = 1;
      }
    }
  }
  std::size_t homed = 0;
  for (const Slot& slot : slots) {
    bool stored = false;
    bool read = false;
    bool allInt = true;
    bool clobbers = false;
    std::vector<LoadSite> loads;
    std::vector<LoadSite> stores;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
      const std::vector<Inst>& insts = function.blocks[b].insts;
      for (std::size_t i = 0; i < insts.size(); ++i) {
        const Inst& inst = insts[i];
        if (inst.op == Op::Store && inst.operands.size() == 2 &&
            inst.operands.at(1) == slot.address) {
          stored = true;
          const int value = inst.operands.at(0);
          stores.push_back({value, static_cast<int>(b), static_cast<int>(i)});
          if (value < 0 || static_cast<std::size_t>(value) >= count ||
              function.values[static_cast<std::size_t>(value)].type != Type::Int) {
            allInt = false;
          }
        } else if (inst.op == Op::Load && inst.operands.size() == 1 &&
                   inst.operands.at(0) == slot.address) {
          read = true;
          if (!inst.results.empty())
            loads.push_back({inst.results.at(0), static_cast<int>(b), static_cast<int>(i)});
          if (inst.results.empty() ||
              function.values[static_cast<std::size_t>(inst.results.at(0))].type != Type::Int) {
            allInt = false;
          }
        } else {
          for (const int operand : inst.operands) {
            if (operand != slot.address) continue;
            // The address reaches something other than a load or a store: an
            // iteration cursor, a captured cell, an argument window. One
            // register cannot stand in for storage a helper addresses.
            allInt = false;
          }
        }
      }
    }
    if (!stored || !read || !allInt) continue;
    if (iterWritten.at(static_cast<std::size_t>(slot.address)) != 0) continue;
    // A load before the first store on any path would read the register's
    // garbage: the slot is homed only when every load's block is entered with
    // the slot definitely assigned.
    {
      const int column = columnOf.at(static_cast<std::size_t>(slot.address));
      bool allAssigned = column >= 0 && !assigned.in.empty();
      for (const LoadSite& load : loads) {
        if (!allAssigned) break;
        if (load.block < 0 || static_cast<std::size_t>(load.block) >= assigned.in.size() ||
            assigned.in.at(static_cast<std::size_t>(load.block)).at(
                static_cast<std::size_t>(column)) == false) {
          allAssigned = false;
        }
      }
      if (!allAssigned) continue;
    }
    // The register holds the slot's *current* value, so a load's result must be
    // dead before the next value is written -- both where that value is defined
    // and where it is stored. `var old = s; s = s + 1; use(old)` is the shape a
    // store-only check misses: the store is on the edge, after every use, and
    // the definition of the new value still lands inside `old`'s live range.
    const std::vector<std::vector<char>> liveOut = livenessOf(function);
    for (const LoadSite& load : loads) {
      for (const LoadSite& store : stores) {
        const Value& value = function.values[static_cast<std::size_t>(store.value)];
        if (value.defBlock >= 0 &&
            liveAfter(function, liveOut, load.value, value.defBlock, value.defIndex)) {
          clobbers = true;
          break;
        }
        if (liveAt(function, liveOut, load.value, store.block, store.index)) {
          clobbers = true;
          break;
        }
      }
      if (clobbers) break;
    }
    if (clobbers) continue;
    // Every load is coalesced into the register, so every reader of a load's
    // result must read it through `placeOf`.
    bool coalescible = true;
    for (const LoadSite& load : loads) {
      if (load.value < 0 || static_cast<std::size_t>(load.value) >= count) continue;
      if (rawRead[static_cast<std::size_t>(load.value)] != 0) coalescible = false;
    }
    if (!coalescible) continue;
    if (homed >= kMaxHomedSlots) break;
    homes[static_cast<std::size_t>(slot.address)] = static_cast<int>(homed++);
  }
  return homes;
}


namespace {

/** Both operands are proven `int`, so the inline body cannot reach a helper. */
bool bothOperandsProvenInt(const Function& function, const Inst& inst) {
  if (inst.operands.size() != 2) return false;
  for (int operand : inst.operands) {
    if (operand < 0 || static_cast<std::size_t>(operand) >= function.values.size()) return false;
    if (function.values[static_cast<std::size_t>(operand)].type != Type::Int) return false;
  }
  return true;
}

/**
 * An instruction the emitter lowers out of the frame, calling nothing and
 * touching none of the value register pool (`rax`/`rdx` the result pair,
 * `rdi`/`rsi`/`rcx` the operand pairs, `r8` a helper selector and a third
 * argument). Everything else may call a runtime helper, and a call clobbers
 * every caller-saved register.
 */
bool blockQuiet(const Function& function, const Inst& inst) {
  switch (inst.op) {
    case Op::Param:
    case Op::RegAddr:
    case Op::LocalAddr:
    case Op::SlotAddr:
    case Op::ConstInt:
    case Op::ConstBool:
    case Op::ConstNil:
    case Op::ConstDouble:
    case Op::ConstFloat:
    case Op::ConstStr:
    case Op::Move:
    case Op::Load:
    case Op::Store:
    case Op::Br:
    case Op::CondBr:
    case Op::Ret:
      return true;
    case Op::Bin: {
      const auto op = static_cast<BinOp>(inst.imm);
      // `Div`/`Mod` call their selector helper, and `Pow`, the shifts and the
      // bitwise forms are helpers too.
      if (op != BinOp::Add && op != BinOp::Sub && op != BinOp::Mul) return false;
      return bothOperandsProvenInt(function, inst);
    }
    case Op::Cmp:
      return bothOperandsProvenInt(function, inst);
    default:
      return false;
  }
}

}  // namespace

bool Liveness::liveInAt(std::size_t block, int value) const {
  if (block >= liveIn.size() || value < 0) return false;
  const std::vector<char>& row = liveIn[block];
  return static_cast<std::size_t>(value) < row.size() && row[static_cast<std::size_t>(value)] != 0;
}

bool Liveness::liveOutAt(std::size_t block, int value) const {
  if (block >= liveOut.size() || value < 0) return false;
  const std::vector<char>& row = liveOut[block];
  return static_cast<std::size_t>(value) < row.size() && row[static_cast<std::size_t>(value)] != 0;
}

Liveness computeLiveness(const Function& function) {
  const std::size_t n = function.blocks.size();
  const std::size_t count = function.values.size();
  const Cfg cfg = buildCfg(function);
  Liveness live;
  live.liveIn.assign(n, std::vector<char>(count, 0));
  live.liveOut.assign(n, std::vector<char>(count, 0));
  // `use[b]`: read before anything in the block defines it. `def[b]`: defined.
  std::vector<std::vector<char>> use(n, std::vector<char>(count, 0));
  std::vector<std::vector<char>> def(n, std::vector<char>(count, 0));
  for (std::size_t b = 0; b < n; ++b) {
    for (const Inst& inst : function.blocks[b].insts) {
      for (int operand : inst.operands) {
        if (operand < 0 || static_cast<std::size_t>(operand) >= count) continue;
        const std::size_t v = static_cast<std::size_t>(operand);
        if (def[b][v] == 0) use[b][v] = 1;
      }
      for (int result : inst.results) {
        if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
        def[b][static_cast<std::size_t>(result)] = 1;
      }
    }
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t b = n; b-- > 0;) {
      std::vector<char>& out = live.liveOut[b];
      std::fill(out.begin(), out.end(), '\0');
      for (int succ : cfg.succs[b]) {
        if (succ < 0 || static_cast<std::size_t>(succ) >= n) continue;
        const std::vector<char>& in = live.liveIn[static_cast<std::size_t>(succ)];
        for (std::size_t v = 0; v < count; ++v) out[v] = static_cast<char>(out[v] | in[v]);
      }
      std::vector<char>& in = live.liveIn[b];
      for (std::size_t v = 0; v < count; ++v) {
        const char next = static_cast<char>(use[b][v] | (def[b][v] ? 0 : out[v]));
        if (in[v] != next) {
          in[v] = next;
          changed = true;
        }
      }
    }
  }
  return live;
}

std::vector<int> planValueRegisters(const Function& function) {
  return planValueRegisters(function, {});
}

std::vector<int> planValueRegisters(const Function& function,
                                    const std::vector<int>& slotHomes) {
  const std::size_t count = function.values.size();
  std::vector<int> homes(count, -1);
  if (function.blocks.empty()) return homes;
  // A homed slot answers 0 (`rbx`) or 1 (`r12`) of the slot plan's numbering,
  // which are the last two registers of this pool.
  bool reserved[kMaxValueRegisters] = {false, false, false, false, false};
  for (int home : slotHomes) {
    if (home < 0) continue;
    const std::size_t index = kMaxValueRegisters - kMaxHomedSlots + static_cast<std::size_t>(home);
    if (index < kMaxValueRegisters) reserved[index] = true;
  }
  const Liveness live = computeLiveness(function);
  const Cfg cfg = buildCfg(function);
  const std::size_t blocks = function.blocks.size();
  // A block is quiet when every instruction in it is (`blockQuiet`): a call, a
  // member read, a `Div` or a unary all clobber the pool, and a value whose live
  // range touches one of them must stay in its slot.
  std::vector<char> quiet(blocks, 1);
  for (std::size_t b = 0; b < blocks; ++b) {
    for (const Inst& inst : function.blocks[b].insts) {
      if (blockQuiet(function, inst)) continue;
      quiet[b] = 0;
      break;
    }
  }
  // Live range: the blocks a value is live at the entry or exit of, plus the
  // block that defines it.
  std::vector<std::vector<int>> range(count);
  for (std::size_t b = 0; b < blocks; ++b) {
    for (std::size_t v = 0; v < count; ++v) {
      if (live.liveInAt(b, static_cast<int>(v)) || live.liveOutAt(b, static_cast<int>(v))) {
        range[v].push_back(static_cast<int>(b));
      }
    }
  }
  for (std::size_t b = 0; b < blocks; ++b) {
    for (const Inst& inst : function.blocks[b].insts) {
      for (int result : inst.results) {
        if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
        std::vector<int>& blocksOf = range[static_cast<std::size_t>(result)];
        if (std::find(blocksOf.begin(), blocksOf.end(), static_cast<int>(b)) == blocksOf.end()) {
          blocksOf.push_back(static_cast<int>(b));
        }
      }
    }
  }
  // Interference: two values are interchangeable only when no block has both
  // live, so a per-block table of the values live in it is enough to answer it.
  std::vector<std::vector<char>> liveInBlock(blocks, std::vector<char>(count, 0));
  for (std::size_t b = 0; b < blocks; ++b) {
    for (std::size_t v = 0; v < count; ++v) {
      liveInBlock[b][v] = static_cast<char>(live.liveInAt(b, static_cast<int>(v)) ||
                                            live.liveOutAt(b, static_cast<int>(v)));
    }
  }
  for (std::size_t b = 0; b < blocks; ++b) {
    for (const Inst& inst : function.blocks[b].insts) {
      for (int result : inst.results) {
        if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
        liveInBlock[b][static_cast<std::size_t>(result)] = 1;
      }
    }
  }
  const auto interferes = [&](std::size_t a, std::size_t c) {
    for (std::size_t b = 0; b < blocks; ++b) {
      if (liveInBlock[b][a] != 0 && liveInBlock[b][c] != 0) return true;
    }
    return false;
  };
  // Candidates, the ones that save the most frame traffic first. A value costs
  // two stores at its definition (a `Load` or a `Const` one, because the place
  // already holds the payload) and two loads at every use, so the weight is the
  // traffic the register removes -- not the length of the live range, which
  // would hand the three registers to a carried value that is cheap and leave a
  // hot temporary in memory (`arith` measured exactly that).
  // A block on a cycle is worth ten of one outside (§12.3 uses the same
  // weighting): the traffic a loop body pays repeats, and a constant read once
  // per iteration must not outrank the temporaries that block builds every
  // turn. Without it the `arith` loop gave its five registers to the three
  // constants that live across it and spilled the body.
  const auto onCycle = [&](std::size_t start) {
    for (int succ : cfg.succs[start]) {
      std::vector<char> seen(blocks, 0);
      std::vector<std::size_t> work;
      work.push_back(static_cast<std::size_t>(succ));
      while (!work.empty()) {
        const std::size_t at = work.back();
        work.pop_back();
        if (at == start) return true;
        if (seen[at] != 0) continue;
        seen[at] = 1;
        for (int next : cfg.succs[at]) work.push_back(static_cast<std::size_t>(next));
      }
    }
    return false;
  };
  std::vector<int> depth(blocks, 1);
  for (std::size_t b = 0; b < blocks; ++b) {
    if (onCycle(b)) depth[b] = 10;
  }
  std::vector<int> weight(count, 0);
  for (std::size_t b = 0; b < blocks; ++b) {
    for (const Inst& inst : function.blocks[b].insts) {
      for (int operand : inst.operands) {
        if (operand < 0 || static_cast<std::size_t>(operand) >= count) continue;
        weight[static_cast<std::size_t>(operand)] += 2 * depth[b];
      }
      for (int result : inst.results) {
        if (result < 0 || static_cast<std::size_t>(result) >= count) continue;
        weight[static_cast<std::size_t>(result)] += 2 * depth[b];
      }
    }
  }
  std::vector<char> isParamValue(count, 0);
  for (int param : function.params) {
    if (param >= 0 && static_cast<std::size_t>(param) < count) {
      isParamValue[static_cast<std::size_t>(param)] = 1;
    }
  }
  std::vector<std::size_t> candidates;
  for (std::size_t v = 0; v < count; ++v) {
    const Type type = function.values[v].type;
    if (type != Type::Int && type != Type::Bool) continue;
    if (range[v].empty()) continue;
    bool allQuiet = true;
    for (int b : range[v]) {
      if (b < 0 || static_cast<std::size_t>(b) >= blocks || quiet[static_cast<std::size_t>(b)] == 0) {
        allQuiet = false;
        break;
      }
    }
    if (!allQuiet) continue;
    // A parameter is bound by the prologue, which writes its *slot*: a
    // register home would be a place nothing ever writes, so a proven `int`
    // parameter would read whatever the register held. `Param` therefore
    // never takes one, whatever its type proves.
    if (isParamValue[v] != 0) continue;
    // A load from a homed slot *is* that slot's register (§12.5), so it takes
    // no second one.
    if (coalescedLoadHome(function, slotHomes, static_cast<int>(v)) >= 0) continue;
    candidates.push_back(v);
  }
  std::stable_sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t c) {
    if (weight[a] != weight[c]) return weight[a] > weight[c];
    if (range[a].size() != range[c].size()) return range[a].size() > range[c].size();
    return a < c;
  });
  for (std::size_t v : candidates) {
    bool used[kMaxValueRegisters];
    for (std::size_t r = 0; r < kMaxValueRegisters; ++r) used[r] = reserved[r];
    for (std::size_t other = 0; other < count; ++other) {
      if (other == v || homes[other] < 0) continue;
      if (!interferes(v, other)) continue;
      if (static_cast<std::size_t>(homes[other]) < kMaxValueRegisters) {
        used[static_cast<std::size_t>(homes[other])] = true;
      }
    }
    for (std::size_t reg = 0; reg < kMaxValueRegisters; ++reg) {
      if (used[reg]) continue;
      homes[v] = static_cast<int>(reg);
      break;
    }
  }
  return homes;
}

namespace {

std::size_t leadingPhiCount(const Block& block) {
  std::size_t count = 0;
  while (count < block.insts.size() && block.insts[count].op == Op::Phi) ++count;
  return count;
}

/** One phi and what the demotion decided about it. */
struct PhiDemotion {
  int block = -1;
  int value = -1;        // the phi's result
  int slot = -1;         // the slot index, or -1 when the phi collapses
  int address = -1;      // the `SlotAddr` value
  int load = -1;         // the `Load` result
  int collapseTo = -1;   // the value the phi becomes, when it collapses
  std::uint32_t bc = 0;  // the phi's bytecode position, for the load
  std::vector<int> operands;
};

void demoteFunction(Function& function) {
  bool anyPhi = false;
  for (const Block& block : function.blocks) {
    if (leadingPhiCount(block) > 0) {
      anyPhi = true;
      break;
    }
  }
  if (!anyPhi) return;

  reindex(function);
  const Cfg cfg = buildCfg(function);
  const std::size_t originalBlocks = function.blocks.size();

  // Decide per phi before touching the block list, so no decision is made
  // against a half-rewritten function.
  std::vector<PhiDemotion> demotions;
  int nextSlot = 0;
  for (std::size_t b = 0; b < originalBlocks; ++b) {
    const Block& block = function.blocks[b];
    const std::size_t phis = leadingPhiCount(block);
    for (std::size_t i = 0; i < phis; ++i) {
      const Inst& phi = block.insts[i];
      PhiDemotion demotion;
      demotion.block = static_cast<int>(b);
      demotion.value = phi.results.empty() ? -1 : phi.results[0];
      demotion.bc = phi.bc;
      demotion.operands = phi.operands;
      // A merge that agrees with itself is not a merge, and neither is one with
      // a single predecessor.
      const bool collapse =
          !phi.operands.empty() &&
          (phi.operands.size() == 1 ||
           std::all_of(phi.operands.begin(), phi.operands.end(),
                       [&phi](int operand) { return operand == phi.operands[0]; }));
      if (collapse) {
        demotion.collapseTo = phi.operands[0];
      } else {
        demotion.slot = nextSlot++;
      }
      demotions.push_back(std::move(demotion));
    }
  }

  // One address per slot, in the entry block after its own phi run: the address
  // dominates every use and no phi follows a non-phi.
  const std::size_t entryPhis = leadingPhiCount(function.blocks[0]);
  std::vector<int> slotAddress(static_cast<std::size_t>(nextSlot), -1);
  {
    std::vector<Inst> addresses;
    for (int slot = 0; slot < nextSlot; ++slot) {
      Inst addr;
      addr.op = Op::SlotAddr;
      addr.imm = slot;
      const int value = addValue(function, Type::Addr);
      addr.results.push_back(value);
      slotAddress[static_cast<std::size_t>(slot)] = value;
      addresses.push_back(std::move(addr));
    }
    Block& entry = function.blocks[0];
    entry.insts.insert(entry.insts.begin() + static_cast<std::ptrdiff_t>(entryPhis),
                       addresses.begin(), addresses.end());
  }

  // One load per slot phi, at the top of its block -- after the entry's
  // addresses when the block is the entry.
  std::vector<std::vector<Inst>> loadsByBlock(originalBlocks);
  for (PhiDemotion& demotion : demotions) {
    if (demotion.slot < 0) continue;
    const std::size_t slot = static_cast<std::size_t>(demotion.slot);
    demotion.address = slotAddress[slot];
    Inst load;
    load.op = Op::Load;
    load.operands.push_back(demotion.address);
    const int value =
        addValue(function, function.values[static_cast<std::size_t>(demotion.value)].type);
    load.results.push_back(value);
    load.bc = demotion.bc;
    demotion.load = value;
    loadsByBlock[static_cast<std::size_t>(demotion.block)].push_back(std::move(load));
  }
  for (std::size_t b = 0; b < originalBlocks; ++b) {
    if (loadsByBlock[b].empty()) continue;
    Block& block = function.blocks[b];
    const std::size_t at = b == 0 ? entryPhis + static_cast<std::size_t>(nextSlot) : 0;
    block.insts.insert(block.insts.begin() + static_cast<std::ptrdiff_t>(at),
                       loadsByBlock[b].begin(), loadsByBlock[b].end());
  }

  // Resolve every phi value: a collapsed phi to the value it agrees on, a slot
  // phi to the load that reads its slot. The chain is followed because a
  // collapsed phi may name another phi's value, and the two may be decided in
  // either order.
  std::vector<int> resolved(function.values.size(), -1);
  const auto resolveOf = [&resolved](int value) {
    int current = value;
    std::size_t guard = 0;
    while (current >= 0 && static_cast<std::size_t>(current) < resolved.size() &&
           resolved[static_cast<std::size_t>(current)] >= 0 && guard++ < resolved.size()) {
      current = resolved[static_cast<std::size_t>(current)];
    }
    return current;
  };
  for (const PhiDemotion& demotion : demotions) {
    if (demotion.value < 0) continue;
    const int target = demotion.slot >= 0 ? demotion.load : resolveOf(demotion.collapseTo);
    if (target >= 0) resolved[static_cast<std::size_t>(demotion.value)] = target;
  }
  for (Block& block : function.blocks) {
    for (Inst& inst : block.insts) {
      for (int& operand : inst.operands) {
        const int replacement = resolveOf(operand);
        if (replacement >= 0) operand = replacement;
      }
    }
  }

  // The stores, one per operand, on the edge the operand came from. A
  // conditional predecessor is a critical edge: the stores belong to that edge
  // only, so it gets a block of its own.
  for (std::size_t b = 0; b < originalBlocks; ++b) {
    std::vector<const PhiDemotion*> slotPhis;
    for (const PhiDemotion& demotion : demotions) {
      if (demotion.slot >= 0 && static_cast<std::size_t>(demotion.block) == b)
        slotPhis.push_back(&demotion);
    }
    if (slotPhis.empty()) continue;
    const std::vector<int>& preds = cfg.preds[b];
    for (std::size_t k = 0; k < preds.size(); ++k) {
      std::vector<Inst> stores;
      for (const PhiDemotion* demotion : slotPhis) {
        if (k >= demotion->operands.size()) continue;
        Inst store;
        store.op = Op::Store;
        store.operands.push_back(resolveOf(demotion->operands[k]));
        store.operands.push_back(demotion->address);
        stores.push_back(std::move(store));
      }
      if (stores.empty()) continue;
      const int predecessor = preds[k];
      const std::uint32_t bc =
          function.blocks[static_cast<std::size_t>(predecessor)].insts.back().bc;
      for (Inst& store : stores) store.bc = bc;
      if (function.blocks[static_cast<std::size_t>(predecessor)].insts.back().op == Op::Br) {
        Block& pred = function.blocks[static_cast<std::size_t>(predecessor)];
        pred.insts.insert(pred.insts.end() - 1, stores.begin(), stores.end());
        continue;
      }
      Block split;
      split.label = "b" + std::to_string(function.blocks.size());
      split.insts = std::move(stores);
      Inst branch;
      branch.op = Op::Br;
      branch.imm = static_cast<std::int64_t>(b);
      branch.bc = bc;
      split.insts.push_back(std::move(branch));
      const int splitIndex = static_cast<int>(function.blocks.size());
      function.blocks.push_back(std::move(split));
      Inst& patched = function.blocks[static_cast<std::size_t>(predecessor)].insts.back();
      if (patched.imm == static_cast<std::int64_t>(b)) {
        patched.imm = splitIndex;
      } else {
        patched.imm2 = splitIndex;
      }
    }
  }

  for (Block& block : function.blocks) {
    block.insts.erase(std::remove_if(block.insts.begin(), block.insts.end(),
                                     [](const Inst& inst) { return inst.op == Op::Phi; }),
                      block.insts.end());
  }
  compactValues(function);
  reindex(function);
#ifndef NDEBUG
  verifyDefinitionSites(function);
#endif
}

}  // namespace

void demotePhis(Module& module) {
  for (Function& function : module.functions) demoteFunction(function);
  module.slotForm = true;
}

void verifyDefinitionSites(const Function& function) {
  const std::size_t blockCount = function.blocks.size();
  for (std::size_t v = 0; v < function.values.size(); ++v) {
    const Value& value = function.values[v];
    const bool located = value.defBlock >= 0 &&
                         static_cast<std::size_t>(value.defBlock) < blockCount &&
                         value.defIndex >= 0 &&
                         static_cast<std::size_t>(value.defIndex) <
                             function.blocks[static_cast<std::size_t>(value.defBlock)].insts.size();
    if (!located) {
      fail("value " + renderValue(static_cast<int>(v)) +
               " has no definition site (reindex was not run after the last pass)",
           function.name);
    }
    const Inst& inst = function.blocks[static_cast<std::size_t>(value.defBlock)]
                           .insts[static_cast<std::size_t>(value.defIndex)];
    bool defines = false;
    for (int result : inst.results) {
      if (result == static_cast<int>(v)) {
        defines = true;
        break;
      }
    }
    if (!defines) {
      fail("value " + renderValue(static_cast<int>(v)) +
               " has a stale definition site (reindex was not run after the last pass)",
           function.name, function.blocks[static_cast<std::size_t>(value.defBlock)].label, inst.bc);
    }
  }
}

void verify(const Module& module) {
  for (const Function& function : module.functions) {
    verifyDefinitionSites(function);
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
        const int blockCount = static_cast<int>(function.blocks.size());
        const auto checkTarget = [&](std::int64_t raw) {
          if (checkedTarget(raw, blockCount) < 0) {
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
        // A raising row is located so the report names where it failed, but a
        // negative line is the only impossible one: line 0 is a chunk with no
        // source at all (a synthesized proto, a hand-built `Bytecode`), and the
        // bytecode backend reports such a failure without a position too.
        if (raisesAtRuntime(inst.op) && inst.line < 0) {
          fail(std::string(opName(inst.op)) + " carries a negative source position", function.name,
               block.label, inst.bc);
        }
      }
      if (!isTerminator(block.insts.back().op)) {
        fail("block does not end in a terminator", function.name, block.label);
      }
    }
    for (std::size_t v = 0; v < defined.size(); ++v) {
      if (!defined[v]) {
        fail("value " + renderValue(static_cast<int>(v)) + " is never defined", function.name,
             std::string(), 0);
      }
    }

    const Dominators dom = computeDominators(function);
    const Cfg cfg = buildCfg(function);
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
      const Block& block = function.blocks[b];
      std::size_t leadingPhis = 0;
      while (leadingPhis < block.insts.size() && block.insts[leadingPhis].op == Op::Phi)
        ++leadingPhis;
      for (std::size_t i = 0; i < block.insts.size(); ++i) {
        const Inst& inst = block.insts[i];
        if (inst.op == Op::Phi) {
          // One operand per predecessor, and each one is available at the end
          // of the predecessor it came from -- not merely somewhere that
          // dominates this block.
          if (inst.operands.size() != cfg.preds[b].size()) {
            fail("phi has " + std::to_string(inst.operands.size()) + " operands for " +
                     std::to_string(cfg.preds[b].size()) + " predecessors",
                 function.name, block.label, inst.bc);
          }
          for (std::size_t k = 0; k < inst.operands.size(); ++k) {
            const int operand = inst.operands[k];
            const Value& value = function.values[static_cast<std::size_t>(operand)];
            if (!dom.dominates(value.defBlock, cfg.preds[b][k])) {
              fail("phi operand " + renderValue(operand) + " does not dominate predecessor " +
                       function.blocks[static_cast<std::size_t>(cfg.preds[b][k])].label,
                   function.name, block.label, inst.bc);
            }
          }
          if (i >= leadingPhis)
            fail("phi after a non-phi instruction", function.name, block.label, inst.bc);
          continue;
        }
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
        if (inst.op == Op::Param) {
          if (b != 0) fail("param outside the entry block", function.name, block.label, inst.bc);
          if (inst.imm < 0 || inst.imm >= function.numParams) {
            fail("param names an argument the function does not take", function.name, block.label,
                 inst.bc);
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

int FrameLayout::offset(int value) const { return -static_cast<int>(kAotValueSize) * (value + 1); }

FrameLayout layoutFrame(const Function& function) {
  FrameLayout layout;
  layout.slots = function.values.size();
  for (const Block& block : function.blocks) {
    for (const Inst& inst : block.insts) {
      if (inst.op != Op::Call) continue;
      // `Call` carries its argument count in `imm`; the window has to hold the
      // widest one in the function.
      const std::size_t argc = inst.imm > 0 ? static_cast<std::size_t>(inst.imm) : 0;
      layout.window = std::max(layout.window, argc);
    }
  }
  const std::size_t bytes = (layout.slots + layout.window) * kAotValueSize;
  // A prologue of `push rbp; mov rbp, rsp; sub rsp, N` is 16-byte aligned at
  // every call only when N is a multiple of 16.
  layout.bytes = (bytes + 15) / 16 * 16;
  return layout;
}

std::string dump(const Module& module) {
  std::string out;
  out += "; oskel IR (docs/aot-ir.md) -- module " + module.name + "\n";
  std::string form = module.promoted ? "promoted ssa" : "memory ssa";
  if (module.optimized) form += ", optimized";
  if (module.slotForm) form = "slot";
  out += "; form: " + form + "\n";
  out += "; functions: " + std::to_string(module.functions.size()) + "\n";
  for (const Function& function : module.functions) {
    out += "function " + function.name + " (params=" + std::to_string(function.numParams);
    if (function.variadic) out += ", variadic";
    out += ")\n";
    out += "  ; blocks=" + std::to_string(function.blocks.size()) +
           " values=" + std::to_string(function.values.size()) + "\n";
    // The frame the emitter will build: one slot per value plus the widest
    // call's window, which is what the form costs before allocation.
    const FrameLayout layout = layoutFrame(function);
    out += "  ; frame: " + std::to_string(layout.slots) + " values + " +
           std::to_string(layout.window) + " window = " + std::to_string(layout.bytes) + " bytes\n";
    // The slots the emitter keeps in a callee-saved register rather than in the
    // frame, which is the one decision §12.5 makes that a reader cannot see in
    // the instructions: the store and the load are still there, they just do not
    // touch memory.
    const std::vector<int> homes = planSlotHomes(function);
    std::string homed;
    for (std::size_t v = 0; v < homes.size(); ++v) {
      if (homes[v] < 0) continue;
      homed += homed.empty() ? "" : ", ";
      homed += "%" + std::to_string(v) + " -> saved" + std::to_string(homes[v]);
    }
    if (!homed.empty()) out += "  ; homed: " + homed + "\n";
    const std::vector<int> blockRegs = planValueRegisters(function, homes);
    static const char* const kHomeNames[] = {"r9", "r10", "r11", "rbx", "r12"};
    std::string inRegs;
    for (std::size_t v = 0; v < blockRegs.size(); ++v) {
      if (blockRegs[v] < 0) continue;
      inRegs += inRegs.empty() ? "" : ", ";
      const std::size_t home = static_cast<std::size_t>(blockRegs[v]);
      inRegs += "%" + std::to_string(v) + " -> " +
                (home < sizeof(kHomeNames) / sizeof(kHomeNames[0]) ? kHomeNames[home] : "?");
    }
    if (!inRegs.empty()) out += "  ; block regs: " + inRegs + "\n";
    const Cfg cfg = buildCfg(function);
    for (const Block& block : function.blocks) {
      out += "  " + block.label + ":\n";
      const std::size_t blockIndex = static_cast<std::size_t>(&block - function.blocks.data());
      for (const Inst& inst : block.insts) {
        out += "    " + renderInst(inst, cfg.preds[blockIndex], function.blocks);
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
