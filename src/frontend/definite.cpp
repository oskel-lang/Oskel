#include "definite.h"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace definite {
namespace {

/**
 * The registers an instruction reads and writes.
 *
 * The table is the effect column of `include/bytecode.h`, one case per opcode,
 * so a new opcode has to be classified here before it compiles: the reads name
 * every operand the engine touches, and the writes name the destination.
 */
struct Uses {
  std::vector<int> reads;
  std::vector<int> writes;
};

void addRead(Uses& uses, int reg) {
  if (reg >= 0) uses.reads.push_back(reg);
}

void addWrite(Uses& uses, int reg) {
  if (reg >= 0) uses.writes.push_back(reg);
}

Uses usesOf(const Instruction& in) {
  Uses uses;
  switch (in.op) {
    case OpCode::LOADK:
      addWrite(uses, in.a);
      break;
    case OpCode::MOVE:
      addRead(uses, in.b);
      addWrite(uses, in.a);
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
      addRead(uses, in.b);
      addRead(uses, in.c);
      addWrite(uses, in.a);
      break;
    case OpCode::UNOP:
      addRead(uses, in.b);
      addWrite(uses, in.a);
      break;
    case OpCode::JMP:
      break;
    case OpCode::JMP_IF_FALSE:
    case OpCode::JMP_IF_TRUE:
      addRead(uses, in.a);
      break;
    case OpCode::SETGLOBAL:
      // `b` is a constant index (the global's name), not a register.
      addRead(uses, in.a);
      break;
    case OpCode::GETGLOBAL:
      addWrite(uses, in.a);
      break;
    case OpCode::DECLLOCAL:
    case OpCode::SETLOCAL:
      addRead(uses, in.a);
      break;
    case OpCode::GETLOCAL:
      addWrite(uses, in.a);
      break;
    case OpCode::CALL: {
      // `b` is the argument count: the window is the contiguous run that
      // starts after the callee, and `a` receives the result.
      addRead(uses, in.a);
      for (int i = 1; i <= in.b; ++i) addRead(uses, in.a + i);
      addWrite(uses, in.a);
      break;
    }
    case OpCode::RETURN:
      addRead(uses, in.a);
      break;
    case OpCode::CLOSURE:
      // `b` indexes the child proto.
      addWrite(uses, in.a);
      break;
    case OpCode::GETUPVAL:
      addWrite(uses, in.a);
      break;
    case OpCode::SETUPVAL:
      addRead(uses, in.a);
      break;
    case OpCode::NEWTABLE:
      addWrite(uses, in.a);
      break;
    case OpCode::GETTABLE:
      addRead(uses, in.b);
      if (in.c >= 0) addRead(uses, in.c);
      addWrite(uses, in.a);
      break;
    case OpCode::SETTABLE:
      addRead(uses, in.a);
      addRead(uses, in.b);
      if (in.c >= 0) addRead(uses, in.c);
      break;
    case OpCode::ITER:
      // The compiler seeds the cursor (`c`) with nil before the loop, so a body
      // that reaches ITER with an unwritten cursor is a defect like any other.
      addRead(uses, in.b);
      addRead(uses, in.c);
      addWrite(uses, in.a);
      addWrite(uses, in.c);
      addWrite(uses, in.d);
      addWrite(uses, in.e);
      break;
    case OpCode::ARENA_MARK:
      addWrite(uses, in.a);
      break;
    case OpCode::ARENA_RELEASE:
      addRead(uses, in.a);
      break;
    case OpCode::HALT:
      break;
  }
  return uses;
}

/** The local cell an instruction reads, or -1. */
int localRead(const Instruction& in) {
  return in.op == OpCode::SETLOCAL || in.op == OpCode::GETLOCAL ? in.b : -1;
}

/** The local cell an instruction declares, or -1. */
int localWrite(const Instruction& in) { return in.op == OpCode::DECLLOCAL ? in.b : -1; }

/** True when control leaves the instruction through its own jump only. */
bool endsFlow(const OpCode& op) {
  return op == OpCode::HALT || op == OpCode::RETURN || op == OpCode::JMP;
}

/** True when the instruction branches to `jump`. */
bool branches(const OpCode& op) {
  return op == OpCode::JMP || op == OpCode::JMP_IF_FALSE || op == OpCode::JMP_IF_TRUE;
}

/** One set of registers or local cells, as a bitset. */
struct BitSet {
  std::vector<std::uint64_t> words;

  explicit BitSet(int bits = 0) : words(static_cast<std::size_t>((bits + 63) / 64), 0) {}

  bool has(int bit) const {
    const auto word = static_cast<std::size_t>(bit) / 64;
    if (word >= words.size()) return false;
    return (words[word] >> (bit % 64)) & 1ULL;
  }

  void add(int bit) {
    const auto word = static_cast<std::size_t>(bit) / 64;
    if (word >= words.size()) words.resize(word + 1, 0);
    words[word] |= 1ULL << (bit % 64);
  }

  /** Keeps only the bits both sets have, which is what a join does. */
  void intersectWith(const BitSet& other) {
    for (std::size_t i = 0; i < words.size(); ++i) {
      words[i] &= i < other.words.size() ? other.words[i] : 0ULL;
    }
  }

  bool operator==(const BitSet& other) const {
    const std::size_t n = std::max(words.size(), other.words.size());
    for (std::size_t i = 0; i < n; ++i) {
      const std::uint64_t a = i < words.size() ? words[i] : 0ULL;
      const std::uint64_t b = i < other.words.size() ? other.words[i] : 0ULL;
      if (a != b) return false;
    }
    return true;
  }
};

/** What is written on every path to a program point. */
struct State {
  BitSet regs;
  BitSet cells;
};

/** The registers a proto can address, with room for a stray index. */
int registerCount(const Bytecode& proto) {
  int max = proto.frameRegisters();
  for (const Instruction& in : proto.code) {
    const Uses uses = usesOf(in);
    for (const int reg : uses.writes) max = std::max(max, reg + 1);
    for (const int reg : uses.reads) max = std::max(max, reg + 1);
  }
  return max;
}

/** The local cells a proto can address, with room for a stray index. */
int localCount(const Bytecode& proto) {
  int max = proto.numLocals;
  for (const Instruction& in : proto.code) {
    max = std::max(max, localRead(in) + 1);
    max = std::max(max, localWrite(in) + 1);
  }
  return max;
}

/**
 * The must-analysis over the first `limit` instructions.
 *
 * `states[i]` is the state on entry to instruction `i`, `states[limit]` the
 * state at the boundary after the last one, and `std::nullopt` means no path
 * reaches that point (dead code the compiler emitted and never patched a jump
 * to). A jump to `-1` is a forward jump still waiting for `patchJump`, so it is
 * not a successor: the code it will name has not been emitted yet.
 */
std::vector<std::optional<State>> forwardStates(const Bytecode& proto, int limit, int root = 0) {
  const int registers = registerCount(proto);
  const int locals = localCount(proto);
  std::vector<std::optional<State>> states(static_cast<std::size_t>(limit) + 1);
  if (limit <= 0 || root < 0 || root >= limit) return states;
  // A function proto starts with its parameters already in the register file:
  // the frame binds them, so R0..R(numParams-1) are written before the first
  // instruction runs. The root chunk has no parameters and starts empty.
  State entry{BitSet(registers), BitSet(locals)};
  for (int i = 0; i < proto.numParams; ++i) entry.regs.add(i);
  states[static_cast<std::size_t>(root)] = std::move(entry);

  // The transfer is monotone and the lattice has finite height, so the loop
  // reaches a fixed point; `changed` only re-runs it while a join shrank a set.
  bool changed = true;
  while (changed) {
    changed = false;
    for (int i = 0; i < limit; ++i) {
      auto& slot = states[static_cast<std::size_t>(i)];
      if (!slot.has_value()) continue;
      const Instruction& in = proto.code[static_cast<std::size_t>(i)];
      State out = *slot;
      for (const int reg : usesOf(in).writes) out.regs.add(reg);
      if (const int cell = localWrite(in); cell >= 0) out.cells.add(cell);

      const auto merge = [&](int successor) {
        if (successor < 0 || successor > limit) return;
        auto& target = states[static_cast<std::size_t>(successor)];
        if (!target.has_value()) {
          target = out;
          changed = true;
          return;
        }
        BitSet mergedRegs = target->regs;
        mergedRegs.intersectWith(out.regs);
        BitSet mergedCells = target->cells;
        mergedCells.intersectWith(out.cells);
        if (!(mergedRegs == target->regs)) {
          target->regs = std::move(mergedRegs);
          changed = true;
        }
        if (!(mergedCells == target->cells)) {
          target->cells = std::move(mergedCells);
          changed = true;
        }
      };
      if (!endsFlow(in.op)) merge(i + 1);
      if (branches(in.op)) merge(in.jump);
    }
  }
  return states;
}

void fillReport(Report& report, Kind kind, const Bytecode& proto, int pc, const Instruction& in,
                int reg, int local) {
  report.kind = kind;
  report.proto = proto.name;
  report.pc = pc;
  report.line = in.line;
  report.col = in.col;
  report.reg = reg;
  report.local = local;
}

bool checkProto(const Bytecode& proto, Report& report) {
  const auto limit = static_cast<int>(proto.code.size());
  const auto states = forwardStates(proto, limit);
  const int frame = proto.frameRegisters();
  for (int i = 0; i < limit; ++i) {
    if (!states[static_cast<std::size_t>(i)].has_value()) continue;
    const Instruction& in = proto.code[static_cast<std::size_t>(i)];
    const State& state = *states[static_cast<std::size_t>(i)];
    const Uses uses = usesOf(in);
    // A register the frame does not hold is the caller's stack: the emitted
    // code addresses `rsp`/`rbp` relative to a frame sized from
    // `numRegisters`, so an operand past it reads whatever the caller left
    // there -- the shape BACKLOG §6 item 72 reports as a stale value.
    for (const int reg : uses.writes) {
      if (reg < frame) continue;
      fillReport(report, Kind::OutsideFrame, proto, i, in, reg, -1);
      return true;
    }
    for (const int reg : uses.reads) {
      if (reg >= frame) {
        fillReport(report, Kind::OutsideFrame, proto, i, in, reg, -1);
        return true;
      }
      if (state.regs.has(reg)) continue;
      fillReport(report, Kind::Unwritten, proto, i, in, reg, -1);
      return true;
    }
    const int cell = localRead(in);
    if (cell >= 0 && !state.cells.has(cell)) {
      fillReport(report, Kind::Unwritten, proto, i, in, -1, cell);
      return true;
    }
  }
  return false;
}

bool checkTree(const Bytecode& chunk, Report& report) {
  if (checkProto(chunk, report)) return true;
  for (const auto& child : chunk.children) {
    if (child && checkTree(*child, report)) return true;
  }
  return false;
}

void collectTree(const Bytecode& chunk, std::vector<Report>& out) {
  Report report;
  if (checkProto(chunk, report)) out.push_back(std::move(report));
  for (const auto& child : chunk.children) {
    if (child) collectTree(*child, out);
  }
}

}  // namespace

bool check(const Bytecode& chunk, Report& report) { return checkTree(chunk, report); }

std::vector<Report> checkAll(const Bytecode& chunk) {
  std::vector<Report> reports;
  collectTree(chunk, reports);
  return reports;
}

std::vector<bool> everWritten(const Bytecode& proto, int pc) {
  std::vector<bool> written(static_cast<std::size_t>(registerCount(proto)), false);
  const int limit = std::min(pc, static_cast<int>(proto.code.size()));
  for (int i = 0; i < limit; ++i) {
    for (const int reg : usesOf(proto.code[static_cast<std::size_t>(i)]).writes) {
      if (reg >= 0) written[static_cast<std::size_t>(reg)] = true;
    }
  }
  return written;
}

}  // namespace definite
