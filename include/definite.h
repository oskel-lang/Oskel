#pragma once

#include <string>
#include <vector>

#include "bytecode.h"

/**
 * Definite assignment over a proto's register file.
 *
 * Every register a body reads must have been written on **every** path to that
 * instruction. The VM's register file is a stack array and the AOT backends
 * address a slot, so a read of an unwritten register is not a `nil`: it is
 * whatever the frame held -- a value of the previous frame that used the slot,
 * or bytes the arena collector recycled. BACKLOG §6 item 72 is what that looks
 * like at run time: a hosted image that crashes between runs of itself and
 * reads a *previous* allocation's text, and `oskeldoc --out` dying of a
 * segmentation fault on `macos-15-intel`.
 *
 * The check is a forward must-analysis. The state is the set of registers
 * written on every path to a program point, an instruction adds its writes, and
 * a join intersects the states of its predecessors. A read outside the state is
 * a violation, and so is a read of a local cell the frame never declared.
 *
 * It is deliberately *not* a dominance check over the lifted SSA: `ir::verify`
 * already does that, and it passes a body whose operand was lifted from a
 * register nothing wrote -- the lift seeds a value for the slot, so dominance
 * holds and the emitter reads the slot anyway. This check is about the slot.
 */
namespace definite {

/** What the check found. */
enum class Kind {
  /** A register no path wrote. */
  Unwritten,
  /** A register outside the frame the proto declares, which reads the caller. */
  OutsideFrame,
};

/** One read of a register or a local cell that no path wrote. */
struct Report {
  Kind kind = Kind::Unwritten;
  /** The proto the instruction belongs to (`<main>` for the root chunk). */
  std::string proto;
  /** The instruction's index in its proto. */
  int pc = 0;
  /** The position the compiler recorded for the instruction. */
  int line = 0;
  int col = 0;
  /** The register the instruction reads, or -1 for a local cell. */
  int reg = -1;
  /** The local cell the instruction reads, or -1 for a register. */
  int local = -1;
};

/**
 * The first violation of `chunk` or of any proto below it.
 *
 * Protos are visited in tree order (a parent before its children), and the
 * instructions of one proto in index order, so the report is deterministic.
 *
 * @return true when a violation was found and `report` names it
 */
bool check(const Bytecode& chunk, Report& report);

/** Every violation of `chunk` and its protos, in the order `check` reports. */
std::vector<Report> checkAll(const Bytecode& chunk);

/**
 * The registers some instruction of `proto` writes before `pc`.
 *
 * The async splitter asks this while it is still emitting a proto (`pc` is then
 * `code.size()`), to decide what it can spill: a register no instruction has
 * written yet holds nothing -- it is the caller's stack, not a value -- so the
 * spill stores `nil` for it instead of copying whatever was there into a map
 * the collector then scans. A register that *has* been written keeps its slot
 * even when the write was on another branch: that case is no worse than
 * spilling every allocated register, and the alternative would drop a value a
 * resumed body still reads.
 */
std::vector<bool> everWritten(const Bytecode& proto, int pc);

}  // namespace definite
