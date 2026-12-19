// Tests for the AOT register plan (src/frontend/native/register_plan.cpp).
//
// The plan decides which values take `rbx`/`r12`, and a wrong answer does not
// fail a build: the emitters still produce a correct image, just a slower one,
// or -- worse -- a value the plan believes lives in a register while the
// emitter keeps writing its slot. The linear scan is therefore pinned on the
// shapes that matter: one crossing value, two that overlap, two that do not,
// one whose range spans a branch, and more values than there are registers.

#ifdef NDEBUG
#undef NDEBUG
#endif

#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

#include "native/register_plan.h"

namespace {

using oskel::native::RegisterPlan;
using oskel::native::ValueInterval;

Instruction ins(OpCode op, int a = 0, int b = 0, int c = 0) {
  Instruction in;
  in.op = op;
  in.a = a;
  in.b = b;
  in.c = c;
  return in;
}

Instruction jump(OpCode op, int reg, int target) {
  Instruction in = ins(op, reg);
  in.jump = target;
  return in;
}

RegisterPlan planOf(std::initializer_list<Instruction> code) {
  Bytecode proto;
  proto.code.assign(code.begin(), code.end());
  return oskel::native::computeRegisterPlan(proto);
}

// The value the definition at `def` produced in `reg`.
const ValueInterval* valueAt(const RegisterPlan& plan, std::size_t def, int reg) {
  for (const ValueInterval& value : plan.values) {
    if (value.def == def && value.reg == reg) return &value;
  }
  return nullptr;
}

// A call in the middle of a live range is what makes a value a candidate:
// `R0` is defined, `R3` is the argument of `CALL 2 1` (one argument, at
// `a + 1`), and the `ADD` after it is the last read of `R0`.
void testCrossingValueTakesRbx() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::LOADK, 3, 0),
      ins(OpCode::CALL, 2, 1),
      ins(OpCode::ADD, 4, 0, 2),
      ins(OpCode::RETURN, 4),
  });
  assert(plan.crossing == 1);
  assert(plan.allocated == 1);
  const ValueInterval* live = valueAt(plan, 0, 0);
  assert(live != nullptr);
  assert(live->crossesCall);
  assert(live->straightLine);
  assert(live->calleeSaved == 0);
  // The result of the call and the value the `ADD` produces cross nothing.
  assert(valueAt(plan, 2, 2)->calleeSaved == -1);
  assert(valueAt(plan, 3, 4)->calleeSaved == -1);
  std::printf("register_plan_test: crossing value takes rbx\n");
}

// Two values alive across the same call cannot share a register.
void testOverlappingValuesTakeBoth() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::LOADK, 1, 0),
      ins(OpCode::LOADK, 4, 0),
      ins(OpCode::CALL, 3, 1),
      ins(OpCode::ADD, 5, 0, 1),
      ins(OpCode::RETURN, 5),
  });
  assert(plan.crossing == 2);
  assert(plan.allocated == 2);
  assert(valueAt(plan, 0, 0)->calleeSaved == 0);
  assert(valueAt(plan, 1, 1)->calleeSaved == 1);
  std::printf("register_plan_test: overlapping values take rbx and r12\n");
}

// Ranges that do not overlap reuse one register: the scan is keyed by value,
// not by virtual register, so two lives of `R0` are two independent ranges.
void testDisjointValuesShareRbx() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::LOADK, 3, 0),
      ins(OpCode::CALL, 2, 1),
      ins(OpCode::ADD, 4, 0, 2),
      ins(OpCode::LOADK, 5, 0),
      ins(OpCode::LOADK, 7, 0),
      ins(OpCode::CALL, 6, 1),
      ins(OpCode::ADD, 8, 5, 6),
      ins(OpCode::RETURN, 8),
  });
  assert(plan.crossing == 2);
  assert(plan.allocated == 2);
  assert(valueAt(plan, 0, 0)->calleeSaved == 0);
  assert(valueAt(plan, 4, 5)->calleeSaved == 0);
  std::printf("register_plan_test: disjoint values share rbx\n");
}

// A range that spans a branch describes a different value on each path, so it
// keeps its slot even though it crosses the call.
void testBranchInsideRangeKeepsSlot() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::LOADK, 3, 0),
      jump(OpCode::JMP_IF_FALSE, 0, 4),
      ins(OpCode::CALL, 2, 1),
      ins(OpCode::ADD, 4, 0, 2),
      ins(OpCode::RETURN, 4),
  });
  const ValueInterval* live = valueAt(plan, 0, 0);
  assert(live != nullptr);
  assert(live->crossesCall);
  assert(!live->straightLine);
  assert(live->calleeSaved == -1);
  assert(plan.allocated == 0);
  std::printf("register_plan_test: a branch inside the range keeps the slot\n");
}

// Three crossing values compete for two registers; the third keeps its slot.
void testThirdCrossingValueSpills() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::LOADK, 1, 0),
      ins(OpCode::LOADK, 2, 0),
      ins(OpCode::LOADK, 4, 0),
      ins(OpCode::CALL, 3, 1),
      ins(OpCode::ADD, 5, 0, 1),
      ins(OpCode::ADD, 6, 5, 2),
      ins(OpCode::RETURN, 6),
  });
  assert(plan.crossing == 3);
  assert(plan.allocated == 2);
  assert(valueAt(plan, 0, 0)->calleeSaved == 0);
  assert(valueAt(plan, 1, 1)->calleeSaved == 1);
  assert(valueAt(plan, 2, 2)->calleeSaved == -1);
  std::printf("register_plan_test: the third crossing value keeps its slot\n");
}

// A value whose whole life is inside one instruction never competes.
void testShortLivedValueIsNotACandidate() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 0, 0),
      ins(OpCode::ADD, 1, 0, 0),
      ins(OpCode::RETURN, 1),
  });
  assert(plan.crossing == 0);
  assert(plan.allocated == 0);
  assert(valueAt(plan, 0, 0)->calleeSaved == -1);
  std::printf("register_plan_test: a short-lived value keeps its slot\n");
}

// The call that *defines* a value is not a call it crosses: the result does
// not exist on entry. An argument that is read again afterwards does cross,
// and the lowering's argument-window filter is what drops it there.
void testCallResultDoesNotCrossItsOwnCall() {
  const RegisterPlan plan = planOf({
      ins(OpCode::LOADK, 2, 0),
      ins(OpCode::CALL, 1, 1),
      ins(OpCode::ADD, 3, 1, 2),
      ins(OpCode::RETURN, 3),
  });
  const ValueInterval* result = valueAt(plan, 1, 1);
  assert(result != nullptr);
  assert(!result->crossesCall);
  assert(result->calleeSaved == -1);
  const ValueInterval* argument = valueAt(plan, 0, 2);
  assert(argument != nullptr);
  assert(argument->crossesCall);
  assert(argument->calleeSaved == 0);
  std::printf("register_plan_test: a call result does not cross its own call\n");
}

}  // namespace

int main() {
  testCrossingValueTakesRbx();
  testOverlappingValuesTakeBoth();
  testDisjointValuesShareRbx();
  testBranchInsideRangeKeepsSlot();
  testThirdCrossingValueSpills();
  testShortLivedValueIsNotACandidate();
  testCallResultDoesNotCrossItsOwnCall();
  std::printf("register_plan_test: ok\n");
  return 0;
}
