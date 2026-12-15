#include "native/arm64_lower.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "native/arm64.h"
#include "native/lower.h"
#include "native/value.h"

namespace arm64 {
namespace {

constexpr int kRegFileBase = 19;         // x19 holds the register-file base
constexpr int kGlobalsBase = 22;         // x22 holds the globals-table base
constexpr int kMaxFileRegisters = 2047;  // kSlotSize * (n - 1) + kSlotPayload fits a scaled uoff

// The boxed value layout (see `native/value.h`): a slot is a tag word then a
// payload word, and every stride and payload offset below names these instead
// of repeating the number.
constexpr std::int64_t kSlotSize = static_cast<std::int64_t>(kAotValueSize);
constexpr std::int64_t kSlotPayload = static_cast<std::int64_t>(kAotValuePayloadOffset);

constexpr std::uint64_t kTagNil = static_cast<std::uint64_t>(AotTag::Nil);
constexpr std::uint64_t kTagBool = static_cast<std::uint64_t>(AotTag::Bool);
constexpr std::uint64_t kTagInt = static_cast<std::uint64_t>(AotTag::Int);
constexpr std::uint64_t kTagFloat = static_cast<std::uint64_t>(AotTag::Float);
constexpr std::uint64_t kTagDouble = static_cast<std::uint64_t>(AotTag::Double);
constexpr std::uint64_t kTagStr = static_cast<std::uint64_t>(AotTag::Str);
constexpr std::uint64_t kTagArray = static_cast<std::uint64_t>(AotTag::Array);
constexpr std::uint64_t kTagMap = static_cast<std::uint64_t>(AotTag::Map);
constexpr std::uint64_t kTagRange = static_cast<std::uint64_t>(AotTag::Range);
constexpr std::uint64_t kTagError = static_cast<std::uint64_t>(AotTag::Error);
constexpr std::uint64_t kTagPtr = static_cast<std::uint64_t>(AotTag::Ptr);
constexpr std::uint64_t kTagFunc = static_cast<std::uint64_t>(AotTag::Func);
constexpr std::uint64_t kTagUnset = static_cast<std::uint64_t>(AotTag::Unset);

// `add`/`sub` on sp by an arbitrary amount, split when the 12-bit immediate is
// too small.
void adjustStack(Encoder& e, std::uint32_t amount, bool add) {
  const std::uint32_t high = amount >> 12;
  const std::uint32_t low = amount & 0xFFFu;
  if (add) {
    if (high != 0) e.addImm(31, 31, high, true);
    if (low != 0) e.addImm(31, 31, low);
  } else {
    if (high != 0) e.subImm(31, 31, high, true);
    if (low != 0) e.subImm(31, 31, low);
  }
}

// `rd = rn + value` for any 32-bit value, split across the shifted immediate.
void addConstant(Encoder& e, int rd, int rn, std::uint32_t value) {
  const std::uint32_t high = value >> 12;
  const std::uint32_t low = value & 0xFFFu;
  if (high != 0) e.addImm(rd, rn, high, true);
  if (low != 0) e.addImm(rd, high != 0 ? rd : rn, low);
  if (high == 0 && low == 0) e.addImm(rd, rn, 0);
}

// A blob of bytes emitted after the code: a string constant (with its
// `AotString` header) or a message.
struct Blob {
  Encoder::Label label;
  std::string bytes;
};

struct Message {
  Encoder::Label label;
  std::string text;
};

// The runtime helpers a lowered program calls. Every label is bound by
// `lowerArm64Program`; `lowerArm64Chunk` leaves `Plan::rt` null and rejects the
// opcodes that need one.
struct Runtime {
  Encoder::Label write;
  Encoder::Label exit;
  Encoder::Label fail;
  Encoder::Label arityFail;
  Encoder::Label call;
  Encoder::Label closure;  // AotClosure* oskel_closure(void* code, long arity, long upvalueCount)
  Encoder::Label cellNew;  // AotValue* oskel_cell_new(AotValue v)
  Encoder::Label add;
  Encoder::Label sub;
  Encoder::Label mul;
  Encoder::Label div;
  Encoder::Label mod;
  Encoder::Label eq;
  Encoder::Label neq;
  Encoder::Label lt;
  Encoder::Label lte;
  Encoder::Label gt;
  Encoder::Label gte;
  Encoder::Label neg;
  Encoder::Label notOp;
  Encoder::Label bnot;
  Encoder::Label printBody;
  Encoder::Label toStr;  // str()/$str() builtin body
  Encoder::Label slice;  // $slice() builtin body
  Encoder::Label formatDouble;
  Encoder::Label packRest;
  Encoder::Label arrayNew;    // AotArray* oskel_array_new(long capacity)
  Encoder::Label arrayGrow;   // void oskel_array_grow(AotArray* header, long needed)
  Encoder::Label arraySet;    // void oskel_array_set(AotArray*, long index, long tag, long payload)
  Encoder::Label arrayGet;    // (AotArray*, long index) -> x0 tag, x1 payload
  Encoder::Label mapNew;      // AotMap* oskel_map_new(long capacity)
  Encoder::Label mapGrow;     // void oskel_map_grow(AotMap* map, long needed)
  Encoder::Label mapGet;      // (AotMap*, AotString* key) -> x0 tag, x1 payload
  Encoder::Label mapSet;      // void oskel_map_set(AotMap*, AotString*, long tag, long payload)
  Encoder::Label strEq;       // long oskel_string_equal(AotString* a, AotString* b)
  Encoder::Label concat;      // (aTag, aStr, bTag, bStr) -> x0 tag, x1 AotString*
  Encoder::Label utf8Length;  // long oskel_utf8_length(AotString* s)
  Encoder::Label stringIndex;    // (AotString* s, long i) -> x0 AotString*
  Encoder::Label stringStep;     // (AotString* s, long at) -> x0 nextAt| -1, x1 AotString*
  Encoder::Label stringCompare;  // (AotString* a, AotString* b) -> x0 -1/0/1
  Encoder::Label strFind;        // (AotString* hay, AotString* needle) -> x0 offset|-1
  Encoder::Label strContains;    // (hay, needle) -> x0 tag, x1 bool
  Encoder::Label strStartsWith;
  Encoder::Label strEndsWith;
  Encoder::Label strIndexOf;
  Encoder::Label strRepeat;
  Encoder::Label strReverse;
  Encoder::Label strTrim;
  Encoder::Label strSubstr;
  Encoder::Label decodeCodePoint;
  Encoder::Label isSpace;
  Message notCallable;
  Message badArith;
  Message divZero;
  Message undefinedVar;
  Message printBad;
  Message toStrBad;
  Message sliceNotSliceable;
  Message sliceStartInt;
  Message sliceEndInt;
  Message sliceStepInt;
  Message sliceStepZero;
  Message sliceArity;
  Message indexFail;
  Message memberFail;
  Message boundsFail;
  Message lenMember;
  Message indexTypeFail;
  Message iterFail;
  Message mapKeyTypeFail;
  Message strBoundsFail;
  Message methodUnsupported;
  Message methodArgType;
  Message repeatNegative;
  Message repeatLarge;
  Message strIndexTypeFail;
};

struct Plan {
  const Runtime* rt = nullptr;
  const std::unordered_map<std::string, int>* globals = nullptr;
  std::vector<Encoder::Label>* stringLabels = nullptr;
  std::vector<Blob>* blobs = nullptr;
};

// The stack frame a proto runs in: the register file at x19, the locals at x20
// and, for a function, the `AotClosure*` it was entered with (the `self` slot)
// after the locals. A local a direct child captures holds a cell pointer
// instead of an inline `AotValue`, shared with every closure that captured it.
struct Frame {
  bool isRoot = true;
  int registers = 0;
  int localCount = 0;
  std::uint32_t fileBytes = 0;
  std::uint32_t localsBytes = 0;
  std::uint32_t selfOffset = 0;
  std::uint32_t frameBytes = 0;
  std::unordered_set<int> capturedSlots;
  const std::vector<Encoder::Label>* childLabels = nullptr;
  const std::vector<const Bytecode*>* children = nullptr;
  const std::vector<Encoder::Label>* displayLabels = nullptr;
  const Message* arity = nullptr;
};

Frame frameFor(const Bytecode& proto, bool isRoot, const std::vector<Encoder::Label>* childLabels,
               const std::vector<const Bytecode*>* children,
               const std::vector<Encoder::Label>* displayLabels, const Message* arity) {
  Frame frame;
  frame.isRoot = isRoot;
  frame.registers = proto.frameRegisters();
  if (frame.registers > kMaxFileRegisters) {
    throw LoweringError("arm64: " + std::to_string(frame.registers) +
                        " registers exceed the register-file addressing range");
  }
  frame.localCount = proto.frameLocals();
  for (const Instruction& ins : proto.code) {
    if (ins.op == OpCode::DECLLOCAL || ins.op == OpCode::SETLOCAL || ins.op == OpCode::GETLOCAL) {
      if (ins.b < 0) throw LoweringError("arm64: negative local index");
      if (ins.b + 1 > frame.localCount) frame.localCount = ins.b + 1;
    }
  }
  if (frame.localCount > kMaxFileRegisters + 1) {
    throw LoweringError("arm64: too many locals for the frame");
  }
  if (children != nullptr) {
    for (const Bytecode* child : *children) {
      for (const UpvalDesc& up : child->upvalues) {
        if (up.boxed) {
          throw LoweringError("arm64: boxed upvalues are not lowered yet");
        }
        if (up.inParentLocal) frame.capturedSlots.insert(up.index);
      }
    }
  }
  frame.fileBytes = static_cast<std::uint32_t>(kSlotSize * frame.registers);
  frame.localsBytes = static_cast<std::uint32_t>(kSlotSize * frame.localCount);
  frame.selfOffset = frame.fileBytes + frame.localsBytes;
  frame.frameBytes =
      frame.fileBytes + frame.localsBytes + (isRoot ? 0u : static_cast<std::uint32_t>(kSlotSize));
  frame.childLabels = childLabels;
  frame.children = children;
  frame.displayLabels = displayLabels;
  frame.arity = arity;
  return frame;
}

struct GlobalPlan {
  std::unordered_map<std::string, int> slot;
  int count = 0;
  int printSlot = -1;
  int strSlot = -1;
  int dollarStrSlot = -1;
  int sliceSlot = -1;
};

const std::string& nameOf(const Bytecode& proto, int index) {
  const Value& name = proto.constants.at(static_cast<std::size_t>(index));
  if (!name.isStr()) {
    throw LoweringError("arm64: global name is not a string constant");
  }
  return name.asStr();
}

Message addMessage(Encoder& e, std::vector<Blob>& blobs, std::string text) {
  Message message;
  message.label = e.newLabel();
  message.text = std::move(text);
  blobs.push_back(Blob{message.label, message.text});
  return message;
}

Encoder::Label addString(Encoder& e, std::vector<Blob>& blobs, const std::string& text) {
  Blob blob;
  blob.label = e.newLabel();
  blob.bytes.assign(8, '\0');
  const std::uint64_t length = text.size();
  for (int i = 0; i < 8; ++i) {
    blob.bytes[static_cast<std::size_t>(i)] = static_cast<char>((length >> (8 * i)) & 0xFFu);
  }
  blob.bytes += text;
  blobs.push_back(std::move(blob));
  return blobs.back().label;
}

void emitBlobs(Encoder& e, const std::vector<Blob>& blobs) {
  for (const Blob& blob : blobs) {
    e.align(8);
    e.bind(blob.label);
    e.rawBytes(blob.bytes);
  }
}

void emitStore(Encoder& e, int reg, int tagReg, int payloadReg) {
  e.strUoff(tagReg, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * reg));
  e.strUoff(payloadReg, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * reg + kSlotPayload));
}

// `adr x0, message; mov x1, len; b fail` -- a tail call, so the helper never
// returns and the stack is left for `exit` to discard.
void emitFailCall(Encoder& e, Encoder::Label fail, const Message& message) {
  e.adr(0, message.label);
  e.movImm64(1, message.text.size());
  e.b(fail);
}

// The arity guard keeps the caller's count in x1; move it out of the way before
// the message pointer and length take x0/x1, then tail-call the helper that
// appends `, got N`.
void emitArityFailCall(Encoder& e, Encoder::Label arityFail, const Message& message) {
  e.movReg(2, 1);
  e.adr(0, message.label);
  e.movImm64(1, message.text.size());
  e.b(arityFail);
}

void addOp(Encoder& e) { e.addReg(1, 1, 3); }
void subOp(Encoder& e) { e.subReg(1, 1, 3); }
void mulOp(Encoder& e) { e.mul(1, 1, 3); }

// Converts a validated numeric value in (tagReg, payloadReg) to d<fp>. An Int
// widens with `scvtf`; a Float/Double already carries the binary64 payload.
void emitNumberToDouble(Encoder& e, int fp, int tagReg, int payloadReg) {
  Encoder::Label asInt = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.cmpImm(tagReg, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, asInt);
  e.fmovToFp(fp, payloadReg);
  e.b(done);
  e.bind(asInt);
  e.scvtf(fp, payloadReg);
  e.bind(done);
}

// Branches to `bad` unless `tagReg` holds Int, Float or Double.
void emitRequireNumber(Encoder& e, int tagReg, Encoder::Label bad) {
  Encoder::Label ok = e.newLabel();
  e.cmpImm(tagReg, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, ok);
  e.cmpImm(tagReg, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, ok);
  e.cmpImm(tagReg, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, ok);
  e.b(bad);
  e.bind(ok);
}

// ADD/SUB/MUL: the int/int fast path keeps the wrapping integer arithmetic;
// any Float/Double operand promotes to binary64, and a result that stays in
// binary32 is rounded back (`fcvtToSingle`/`fcvtToDouble`), matching the VM's
// `makeNumeric`.
void emitNumericBinary(Encoder& e, Encoder::Label label, const Runtime& rt, const Message& message,
                       void (*intOp)(Encoder&), void (*fpOp)(Encoder&)) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label numeric = e.newLabel();
  Encoder::Label doubleResult = e.newLabel();
  e.bind(label);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  intOp(e);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(numeric);
  emitRequireNumber(e, 0, bad);
  emitRequireNumber(e, 2, bad);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  fpOp(e);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, doubleResult);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, doubleResult);
  e.fcvtToSingle(0, 0);
  e.fcvtToDouble(0, 0);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.ret();
  e.bind(doubleResult);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, message);
}

void emitDiv(Encoder& e, const Runtime& rt) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label numeric = e.newLabel();
  Encoder::Label zero = e.newLabel();
  Encoder::Label doubleResult = e.newLabel();
  e.bind(rt.div);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cbz(3, zero);
  e.sdiv(1, 1, 3);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(numeric);
  emitRequireNumber(e, 0, bad);
  emitRequireNumber(e, 2, bad);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  e.fcmpZero(1);
  e.bCond(Encoder::Eq, zero);
  e.fdiv(0, 0, 1);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, doubleResult);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, doubleResult);
  e.fcvtToSingle(0, 0);
  e.fcvtToDouble(0, 0);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.ret();
  e.bind(doubleResult);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.badArith);
  e.bind(zero);
  emitFailCall(e, rt.fail, rt.divZero);
}

// `%` on a float/double calls libSystem's `fmod`, which is `std::fmod` (the
// truncated remainder, sign of the dividend). The rank has to survive the call,
// so it is parked in x19 and the helper keeps a frame.
std::size_t emitMod(Encoder& e, const Runtime& rt) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label numeric = e.newLabel();
  Encoder::Label zero = e.newLabel();
  Encoder::Label doubleResult = e.newLabel();
  Encoder::Label callFmod = e.newLabel();
  Encoder::Label setDouble = e.newLabel();
  e.bind(rt.mod);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cbz(3, zero);
  e.sdiv(4, 1, 3);
  e.msub(1, 4, 3, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(numeric);
  emitRequireNumber(e, 0, bad);
  emitRequireNumber(e, 2, bad);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  e.fcmpZero(1);
  e.bCond(Encoder::Eq, zero);
  e.movz(19, 0);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, setDouble);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Ne, callFmod);
  e.bind(setDouble);
  e.movz(19, 1);
  e.bind(callFmod);
  const std::size_t fmodCall = e.blExternal();
  e.cbnz(19, doubleResult);
  e.fcvtToSingle(0, 0);
  e.fcvtToDouble(0, 0);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(doubleResult);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.badArith);
  e.bind(zero);
  emitFailCall(e, rt.fail, rt.divZero);
  return fmodCall;
}

// The VM lowers `<=` to `!lessThan(b, a)` and `>=` to `!lessThan(a, b)`, so an
// unordered pair answers true for those two (the same quirk the x86-64 backend
// reproduces with `setae`). `MI` is the ordered less-than and `PL` its negation.
void emitCompare(Encoder& e, Encoder::Label label, const Runtime& rt, const Message& message,
                 Encoder::Cond cond) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label numeric = e.newLabel();
  e.bind(label);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpReg(1, 3);
  e.cset(1, cond);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();
  e.bind(numeric);
  Encoder::Label strCase = e.newLabel();
  Encoder::Label numbers = e.newLabel();
  e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strCase);
  e.b(numbers);
  e.bind(strCase);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, numbers);
  // The helper is a leaf otherwise, so the `bl` needs its own saved LR.
  e.stpPre(29, 30, 31, -2);
  e.movReg(0, 1);
  e.movReg(1, 3);
  e.bl(rt.stringCompare);
  e.cmpImm(0, 0);
  e.cset(1, cond);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(numbers);
  emitRequireNumber(e, 0, bad);
  emitRequireNumber(e, 2, bad);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  if (cond == Encoder::Lt) {
    e.fcmp(0, 1);
    e.cset(1, Encoder::Mi);
  } else if (cond == Encoder::Gt) {
    e.fcmp(1, 0);
    e.cset(1, Encoder::Mi);
  } else if (cond == Encoder::Le) {
    e.fcmp(1, 0);
    e.cset(1, Encoder::Pl);
  } else {
    e.fcmp(0, 1);
    e.cset(1, Encoder::Pl);
  }
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, message);
}

// R[a] == R[b] (or !=): ints, bools and functions compare by value, nil equals
// nil, strings byte for byte, and a pair of different scalar types answers
// false (true for `!=`) exactly like the VM's structural `==`. A float, a
// double or a container is not comparable yet and fails at run time rather than
// answering a wrong `false`.
void emitEquality(Encoder& e, Encoder::Label label, const Runtime& rt, Encoder::Cond cond,
                  std::uint64_t nilResult) {
  Encoder::Label valueCase = e.newLabel();
  Encoder::Label nilCase = e.newLabel();
  Encoder::Label strCase = e.newLabel();
  Encoder::Label different = e.newLabel();
  Encoder::Label scalarPair = e.newLabel();
  Encoder::Label byteLoop = e.newLabel();
  Encoder::Label strEqual = e.newLabel();
  Encoder::Label notEqual = e.newLabel();
  Encoder::Label numericCase = e.newLabel();
  Encoder::Label leftNumber = e.newLabel();
  Encoder::Label unsupported = e.newLabel();
  e.bind(label);
  e.cmpReg(0, 2);
  e.bCond(Encoder::Ne, different);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, valueCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, valueCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, valueCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, nilCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, numericCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, numericCase);
  e.b(unsupported);

  e.bind(valueCase);
  e.cmpReg(1, 3);
  e.cset(1, cond);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  e.bind(nilCase);
  e.movImm64(1, nilResult);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  // Both operands are `AotString`: an 8-byte length followed by the bytes.
  e.bind(strCase);
  e.ldrUoff(9, 1, 0);   // x9 = len(a)
  e.ldrUoff(10, 3, 0);  // x10 = len(b)
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  e.movz(11, 0);  // index
  e.bind(byteLoop);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Eq, strEqual);
  e.addReg(14, 1, 11);
  e.addReg(15, 3, 11);
  e.ldrb(12, 14, 8);
  e.ldrb(13, 15, 8);
  e.cmpReg(12, 13);
  e.bCond(Encoder::Ne, notEqual);
  e.addImm(11, 11, 1);
  e.b(byteLoop);

  e.bind(strEqual);
  e.movz(1, cond == Encoder::Eq ? 1 : 0);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  e.bind(notEqual);
  e.movz(1, cond == Encoder::Eq ? 0 : 1);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  // Different tags: a number compares numerically with another number, while a
  // Float/Double against a non-number is simply unequal (the VM's `equals`
  // answers false for two different types). Containers stay unsupported.
  e.bind(different);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, leftNumber);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, leftNumber);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, leftNumber);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, scalarPair);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, scalarPair);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, scalarPair);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, scalarPair);
  e.b(unsupported);
  e.bind(leftNumber);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, numericCase);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, numericCase);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, numericCase);
  e.b(scalarPair);
  e.bind(scalarPair);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, notEqual);
  e.b(unsupported);

  e.bind(numericCase);
  emitRequireNumber(e, 0, unsupported);
  emitRequireNumber(e, 2, unsupported);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  e.fcmp(0, 1);
  e.cset(1, cond);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  e.bind(unsupported);
  emitFailCall(e, rt.fail, rt.badArith);
}

void emitNeg(Encoder& e, const Runtime& rt) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label numeric = e.newLabel();
  Encoder::Label fp = e.newLabel();
  e.bind(rt.neg);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.neg(1, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(numeric);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, fp);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, fp);
  e.b(bad);
  e.bind(fp);
  e.fmovToFp(0, 1);
  e.fneg(0, 0);
  e.fmovFromFp(1, 0);
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.badArith);
}

void emitNot(Encoder& e, const Runtime& rt) {
  Encoder::Label notBool = e.newLabel();
  Encoder::Label falseCase = e.newLabel();
  e.bind(rt.notOp);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Ne, notBool);
  e.cmpImm(1, 0);
  e.cset(1, Encoder::Eq);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();
  e.bind(notBool);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Ne, falseCase);
  e.movz(1, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();
  e.bind(falseCase);
  e.movz(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();
}

void emitBnot(Encoder& e, const Runtime& rt) {
  Encoder::Label bad = e.newLabel();
  e.bind(rt.bnot);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, bad);
  e.mvn(1, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.badArith);
}

// `AotValue oskel_call(AotValue callee, long argc, AotValue* args)` with the
// tag in x0, the closure in x1, the count in x2 and the window in x3. A
// function is entered with the lowering's own convention `(args, argc, self)`.
void emitCall(Encoder& e, const Runtime& rt) {
  Encoder::Label bad = e.newLabel();
  e.bind(rt.call);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Ne, bad);
  e.movReg(9, 1);       // closure
  e.ldrUoff(10, 9, 0);  // code
  e.movReg(0, 3);       // args
  e.movReg(1, 2);       // argc
  e.movReg(2, 9);       // self
  e.blr(10);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(bad);
  e.ldpPost(29, 30, 31, 2);
  emitFailCall(e, rt.fail, rt.notCallable);
}

// `print` over the scalar values the lowering supports: `str`, `int`, `bool`
// and `nil`. Arguments are separated by a space and the line ends with `\n`,
// exactly like the VM's builtin.
void emitPrint(Encoder& e, const Runtime& rt, const Message& space, const Message& newline,
               const Message& trueText, const Message& falseText, const Message& nilText,
               const Message& fnText) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label noSpace = e.newLabel();
  Encoder::Label printStr = e.newLabel();
  Encoder::Label printInt = e.newLabel();
  Encoder::Label printBool = e.newLabel();
  Encoder::Label printNil = e.newLabel();
  Encoder::Label printFunc = e.newLabel();
  Encoder::Label printFuncPlain = e.newLabel();
  Encoder::Label printNumber = e.newLabel();
  Encoder::Label printFalse = e.newLabel();
  Encoder::Label printLiteral = e.newLabel();
  Encoder::Label printBad = e.newLabel();
  Encoder::Label next = e.newLabel();
  Encoder::Label positive = e.newLabel();
  Encoder::Label digits = e.newLabel();
  Encoder::Label digitLoop = e.newLabel();
  Encoder::Label noSign = e.newLabel();

  e.bind(rt.printBody);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 64);  // the decimal buffer
  e.movReg(19, 0);       // args
  e.movReg(20, 1);       // argc
  e.movz(21, 0);         // index

  e.bind(loop);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.cbz(21, noSpace);
  e.movz(0, 1);
  e.adr(1, space.label);
  e.movImm64(2, space.text.size());
  e.bl(rt.write);
  e.bind(noSpace);
  e.lslImm(9, 21, 4);
  e.addReg(9, 19, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, printStr);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, printInt);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, printBool);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, printNil);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, printFunc);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, printNumber);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, printNumber);
  e.b(printBad);
  e.bind(next);
  e.addImm(21, 21, 1);
  e.b(loop);

  e.bind(done);
  e.movz(0, 1);
  e.adr(1, newline.label);
  e.movImm64(2, newline.text.size());
  e.bl(rt.write);
  e.movz(0, 0);
  e.movz(1, 0);
  e.addImm(31, 31, 64);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(printStr);
  e.movReg(9, 1);
  e.ldrUoff(2, 9, 0);  // length
  e.addImm(1, 9, 8);   // bytes
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printInt);
  e.addImm(10, 31, 64);  // end of the buffer
  e.movReg(11, 10);      // cursor
  e.movReg(12, 1);       // value
  e.cmpImm(12, 0);
  e.bCond(Encoder::Ge, positive);
  e.movz(13, 1);
  e.neg(12, 12);
  e.b(digits);
  e.bind(positive);
  e.movz(13, 0);
  e.bind(digits);
  e.movz(14, 10);
  e.bind(digitLoop);
  e.udiv(15, 12, 14);
  e.msub(16, 15, 14, 12);
  e.addImm(16, 16, 48);
  e.subImm(11, 11, 1);
  e.strb(16, 11, 0);
  e.movReg(12, 15);
  e.cbnz(12, digitLoop);
  e.cbz(13, noSign);
  e.subImm(11, 11, 1);
  e.movz(16, 45);  // '-'
  e.strb(16, 11, 0);
  e.bind(noSign);
  e.movReg(1, 11);
  e.subReg(2, 10, 11);
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printBool);
  e.cbz(1, printFalse);
  e.adr(1, trueText.label);
  e.movImm64(2, trueText.text.size());
  e.b(printLiteral);
  e.bind(printFalse);
  e.adr(1, falseText.label);
  e.movImm64(2, falseText.text.size());
  e.bind(printLiteral);
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printNil);
  e.adr(1, nilText.label);
  e.movImm64(2, nilText.text.size());
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  // A function renders the `AotString` display the closure carries (`<fn name>`);
  // a closure built without one (the seeded `print`) falls back to `<fn>`.
  e.bind(printFunc);
  e.ldrUoff(9, 1, 24);
  e.cbz(9, printFuncPlain);
  e.ldrUoff(2, 9, 0);
  e.addImm(1, 9, 8);
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printFuncPlain);
  e.adr(1, fnText.label);
  e.movImm64(2, fnText.text.size());
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  // A Float/Double renders through the shortest round-trip formatter into the
  // frame's 64-byte scratch buffer.
  e.bind(printNumber);
  e.addImm(2, 31, 0);
  e.bl(rt.formatDouble);
  e.movReg(2, 0);
  e.addImm(1, 31, 0);
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printBad);
  emitFailCall(e, rt.fail, rt.printBad);
}

// `AotValue oskel_to_str(AotValue* args, long argc, AotValue self)`: the
// `str`/`$str` builtin. It renders its one argument exactly like `print`
// renders a value (a string is shared, everything else is formatted into a
// fresh `AotString`) and answers `(Str, AotString*)`.
std::size_t emitToStr(Encoder& e, const Runtime& rt, const Message& trueText,
                      const Message& falseText, const Message& nilText, const Message& fnText,
                      const Message& arity) {
  Encoder::Label isStr = e.newLabel();
  Encoder::Label isInt = e.newLabel();
  Encoder::Label isFloat = e.newLabel();
  Encoder::Label isBool = e.newLabel();
  Encoder::Label boolFalse = e.newLabel();
  Encoder::Label isNil = e.newLabel();
  Encoder::Label isFunc = e.newLabel();
  Encoder::Label funcPlain = e.newLabel();
  Encoder::Label build = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label finish = e.newLabel();
  Encoder::Label bad = e.newLabel();
  Encoder::Label arityFail = e.newLabel();
  Encoder::Label intPositive = e.newLabel();
  Encoder::Label intDigits = e.newLabel();
  Encoder::Label intLoop = e.newLabel();
  Encoder::Label intNoSign = e.newLabel();

  e.bind(rt.toStr);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 96);  // the number buffer
  e.movReg(19, 0);       // args
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, arityFail);
  e.ldrUoff(20, 19, 0);  // tag
  e.ldrUoff(21, 19, 8);  // payload
  e.cmpImm(20, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, isStr);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, isInt);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, isBool);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, isNil);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, isFunc);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, isFloat);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, isFloat);
  e.b(bad);

  // A string is already its own text; share it instead of copying.
  e.bind(isStr);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 21);
  e.b(finish);

  e.bind(isInt);
  e.addImm(10, 31, 96);  // end of the buffer
  e.movReg(11, 10);      // cursor
  e.movReg(12, 21);      // value
  e.cmpImm(12, 0);
  e.bCond(Encoder::Ge, intPositive);
  e.movz(13, 1);
  e.neg(12, 12);
  e.b(intDigits);
  e.bind(intPositive);
  e.movz(13, 0);
  e.bind(intDigits);
  e.movz(14, 10);
  e.bind(intLoop);
  e.udiv(15, 12, 14);
  e.msub(16, 15, 14, 12);
  e.addImm(16, 16, 48);
  e.subImm(11, 11, 1);
  e.strb(16, 11, 0);
  e.movReg(12, 15);
  e.cbnz(12, intLoop);
  e.cbz(13, intNoSign);
  e.subImm(11, 11, 1);
  e.movz(16, 45);  // '-'
  e.strb(16, 11, 0);
  e.bind(intNoSign);
  e.movReg(1, 11);
  e.subReg(2, 10, 11);
  e.b(build);

  e.bind(isFloat);
  e.movReg(0, 20);
  e.movReg(1, 21);
  e.addImm(2, 31, 0);
  e.bl(rt.formatDouble);
  e.movReg(2, 0);
  e.addImm(1, 31, 0);
  e.b(build);

  e.bind(isBool);
  e.cbz(21, boolFalse);
  e.adr(1, trueText.label);
  e.movImm64(2, trueText.text.size());
  e.b(build);
  e.bind(boolFalse);
  e.adr(1, falseText.label);
  e.movImm64(2, falseText.text.size());
  e.b(build);

  e.bind(isNil);
  e.adr(1, nilText.label);
  e.movImm64(2, nilText.text.size());
  e.b(build);

  e.bind(isFunc);
  e.ldrUoff(9, 21, 24);
  e.cbz(9, funcPlain);
  e.ldrUoff(2, 9, 0);
  e.addImm(1, 9, 8);
  e.b(build);
  e.bind(funcPlain);
  e.adr(1, fnText.label);
  e.movImm64(2, fnText.text.size());
  e.b(build);

  // Copy `(x1, x2)` into a fresh `AotString` and answer `(Str, string)`.
  e.bind(build);
  e.movReg(22, 1);
  e.movReg(23, 2);
  e.addImm(0, 23, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(24, 0);
  e.strUoff(23, 24, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(11, 0);
  e.bind(copyLoop);
  e.cmpReg(11, 23);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(12, 22, 11);
  e.ldrb(13, 12, 0);
  e.addReg(14, 24, 11);
  e.strb(13, 14, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 24);
  e.b(finish);

  e.bind(finish);
  e.addImm(31, 31, 96);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(arityFail);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.toStrBad);
  return mallocCall;
}

// AotValue oskel_slice(AotValue* args, long argc, AotValue self): the `$slice`
// builtin. `$slice(receiver, start, end, step)` follows Python's slice rule
// over an array's items or a string's code points: a nil bound is "absent", a
// negative bound counts from the end, the step defaults to 1 and a negative
// step reverses. An array answers a fresh array, a string a fresh string.
std::size_t emitSlice(Encoder& e, const Runtime& rt, const Message& notSliceable,
                      const std::vector<std::pair<std::uint32_t, Message>>& receiverFails,
                      const Message& startInt, const Message& endInt, const Message& stepInt,
                      const Message& stepZero, const Message& arity) {
  constexpr std::uint32_t kHasStart = 0, kStart = 8, kHasEnd = 16, kEnd = 24, kHasStep = 32,
                          kStep = 40;

  Encoder::Label failArity = e.newLabel();
  Encoder::Label failNotSliceable = e.newLabel();
  Encoder::Label failStartInt = e.newLabel();
  Encoder::Label failEndInt = e.newLabel();
  Encoder::Label failStepInt = e.newLabel();
  Encoder::Label failStepZero = e.newLabel();
  Encoder::Label arrayPath = e.newLabel();
  Encoder::Label strPath = e.newLabel();
  Encoder::Label lengthDone = e.newLabel();
  Encoder::Label clampDone = e.newLabel();
  Encoder::Label stepPresent = e.newLabel();
  Encoder::Label startPresent = e.newLabel();
  Encoder::Label startLow = e.newLabel();
  Encoder::Label startHigh = e.newLabel();
  Encoder::Label startNoPos = e.newLabel();
  Encoder::Label startSet = e.newLabel();
  Encoder::Label endPresent = e.newLabel();
  Encoder::Label endLow = e.newLabel();
  Encoder::Label endHigh = e.newLabel();
  Encoder::Label endNoPos = e.newLabel();
  Encoder::Label endSet = e.newLabel();
  Encoder::Label arrayLoop = e.newLabel();
  Encoder::Label arrayDone = e.newLabel();
  Encoder::Label arrayNeg = e.newLabel();
  Encoder::Label arrayBody = e.newLabel();
  Encoder::Label strForward = e.newLabel();
  Encoder::Label fwdLoop = e.newLabel();
  Encoder::Label fwdLenDone = e.newLabel();
  Encoder::Label fwdSkip = e.newLabel();
  Encoder::Label fwdCopyLoop = e.newLabel();
  Encoder::Label fwdCopyDone = e.newLabel();
  Encoder::Label bwdLoop = e.newLabel();
  Encoder::Label bwdCopyLoop = e.newLabel();
  Encoder::Label bwdCopyDone = e.newLabel();
  Encoder::Label strDone = e.newLabel();
  Encoder::Label finish = e.newLabel();

  e.bind(rt.slice);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.subImm(31, 31, 96);
  e.movReg(19, 0);  // args

  e.cmpImm(1, 4);
  e.bCond(Encoder::Ne, failArity);

  e.ldrUoff(21, 19, 0);  // receiver tag
  e.ldrUoff(22, 19, 8);  // receiver payload
  e.cmpImm(21, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, arrayPath);
  e.cmpImm(21, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strPath);
  std::vector<std::pair<Encoder::Label, Message>> recvFails;
  for (const auto& entry : receiverFails) {
    Encoder::Label target = e.newLabel();
    recvFails.push_back({target, entry.second});
    e.cmpImm(21, entry.first);
    e.bCond(Encoder::Eq, target);
  }
  e.b(failNotSliceable);

  // Parse a bound: nil is "absent", an int is the value, anything else fails.
  const auto parseBound = [&](int argIndex, std::uint32_t hasSlot, std::uint32_t valueSlot,
                              Encoder::Label failLabel) {
    const std::uint32_t off = static_cast<std::uint32_t>(16 * argIndex);
    Encoder::Label absent = e.newLabel();
    Encoder::Label ok = e.newLabel();
    e.ldrUoff(9, 19, off);
    e.ldrUoff(10, 19, off + 8);
    e.cmpImm(9, static_cast<std::uint32_t>(kTagNil));
    e.bCond(Encoder::Eq, absent);
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    e.bCond(Encoder::Ne, failLabel);
    e.movz(11, 1);
    e.strUoff(11, 31, hasSlot);
    e.strUoff(10, 31, valueSlot);
    e.b(ok);
    e.bind(absent);
    e.movz(11, 0);
    e.strUoff(11, 31, hasSlot);
    e.movz(10, 0);
    e.strUoff(10, 31, valueSlot);
    e.bind(ok);
  };

  e.bind(arrayPath);
  parseBound(1, kHasStart, kStart, failStartInt);
  parseBound(2, kHasEnd, kEnd, failEndInt);
  parseBound(3, kHasStep, kStep, failStepInt);
  e.ldrUoff(23, 22, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.b(lengthDone);

  e.bind(strPath);
  parseBound(1, kHasStart, kStart, failStartInt);
  parseBound(2, kHasEnd, kEnd, failEndInt);
  parseBound(3, kHasStep, kStep, failStepInt);
  e.movReg(0, 22);
  e.bl(rt.utf8Length);
  e.movReg(23, 0);
  e.b(lengthDone);

  e.bind(lengthDone);
  // step = hasStep ? value : 1; a present 0 is an error.
  e.ldrUoff(12, 31, kHasStep);
  e.cbnz(12, stepPresent);
  e.movz(26, 1);
  e.b(clampDone);
  e.bind(stepPresent);
  e.ldrUoff(26, 31, kStep);
  e.cbnz(26, clampDone);
  e.b(failStepZero);
  e.bind(clampDone);

  // lower (x10) and upper (x11) depend on the step sign.
  Encoder::Label lowerDone = e.newLabel();
  Encoder::Label lowerPos = e.newLabel();
  e.cmpImm(26, 0);
  e.bCond(Encoder::Gt, lowerPos);
  e.movz(10, 0);
  e.subImm(10, 10, 1);  // lower = -1
  e.subImm(11, 23, 1);  // upper = length - 1
  e.b(lowerDone);
  e.bind(lowerPos);
  e.movz(10, 0);     // lower = 0
  e.movReg(11, 23);  // upper = length
  e.bind(lowerDone);

  // from = clamp(start, hasStart, isStart=true)
  e.ldrUoff(12, 31, kHasStart);
  e.cbnz(12, startPresent);
  e.cmpImm(26, 0);
  e.bCond(Encoder::Gt, startNoPos);
  e.movReg(24, 11);
  e.b(startSet);
  e.bind(startNoPos);
  e.movReg(24, 10);
  e.b(startSet);
  e.bind(startPresent);
  e.ldrUoff(24, 31, kStart);
  e.cmpImm(24, 0);
  e.bCond(Encoder::Ge, startLow);
  e.addReg(24, 24, 23);
  e.bind(startLow);
  e.cmpReg(24, 10);
  e.bCond(Encoder::Ge, startHigh);
  e.movReg(24, 10);
  e.bind(startHigh);
  e.cmpReg(24, 11);
  e.bCond(Encoder::Le, startSet);
  e.movReg(24, 11);
  e.bind(startSet);

  // to = clamp(end, hasEnd, isStart=false)
  e.ldrUoff(12, 31, kHasEnd);
  e.cbnz(12, endPresent);
  e.cmpImm(26, 0);
  e.bCond(Encoder::Gt, endNoPos);
  e.movReg(25, 10);
  e.b(endSet);
  e.bind(endNoPos);
  e.movReg(25, 11);
  e.b(endSet);
  e.bind(endPresent);
  e.ldrUoff(25, 31, kEnd);
  e.cmpImm(25, 0);
  e.bCond(Encoder::Ge, endLow);
  e.addReg(25, 25, 23);
  e.bind(endLow);
  e.cmpReg(25, 10);
  e.bCond(Encoder::Ge, endHigh);
  e.movReg(25, 10);
  e.bind(endHigh);
  e.cmpReg(25, 11);
  e.bCond(Encoder::Le, endSet);
  e.movReg(25, 11);
  e.bind(endSet);

  // Which receiver?
  e.cmpImm(21, static_cast<std::uint32_t>(kTagArray));
  Encoder::Label toArray = e.newLabel();
  Encoder::Label toStr = e.newLabel();
  e.bCond(Encoder::Eq, toArray);
  e.b(toStr);

  e.bind(toArray);
  e.movReg(0, 23);
  e.bl(rt.arrayNew);
  e.movReg(27, 0);  // result
  e.movz(28, 0);    // k
  e.movReg(9, 24);  // i = from
  e.bind(arrayLoop);
  e.cmpImm(26, 0);
  e.bCond(Encoder::Le, arrayNeg);
  e.cmpReg(9, 25);
  e.bCond(Encoder::Ge, arrayDone);
  e.b(arrayBody);
  e.bind(arrayNeg);
  e.cmpReg(9, 25);
  e.bCond(Encoder::Le, arrayDone);
  e.bind(arrayBody);
  e.ldrUoff(10, 22, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(11, 9, 4);
  e.addReg(11, 10, 11);
  e.ldrUoff(12, 11, 0);
  e.ldrUoff(13, 11, 8);
  e.ldrUoff(14, 27, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(15, 28, 4);
  e.addReg(15, 14, 15);
  e.strUoff(12, 15, 0);
  e.strUoff(13, 15, 8);
  e.addImm(28, 28, 1);
  e.addReg(9, 9, 26);
  e.b(arrayLoop);
  e.bind(arrayDone);
  e.strUoff(28, 27, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 27);
  e.b(finish);

  e.bind(toStr);
  // Allocate the result with the source's byte length as the upper bound.
  e.ldrUoff(10, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 10, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(27, 0);
  e.movz(28, 0);  // cursor
  e.cmpImm(26, 0);
  e.bCond(Encoder::Gt, strForward);
  // Negative step: walk the selected indices with string_index (rare).
  e.movReg(23, 24);  // i = from (callee-saved across the call)
  e.bind(bwdLoop);
  e.cmpReg(23, 25);
  e.bCond(Encoder::Le, strDone);
  e.movReg(0, 22);
  e.movReg(1, 23);
  e.bl(rt.stringIndex);
  e.movReg(11, 0);  // tmp
  e.ldrUoff(14, 11, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(16, 0);
  e.bind(bwdCopyLoop);
  e.cmpReg(16, 14);
  e.bCond(Encoder::Ge, bwdCopyDone);
  e.addReg(15, 11, 16);
  e.ldrb(12, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(15, 27, 28);
  e.addReg(15, 15, 16);
  e.strb(12, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(16, 16, 1);
  e.b(bwdCopyLoop);
  e.bind(bwdCopyDone);
  e.addReg(28, 28, 14);
  e.addReg(23, 23, 26);
  e.b(bwdLoop);

  e.bind(strForward);
  // Forward walk over the source's code points, selecting `from, from+step, ...`
  // while the index is below `to`.
  e.ldrUoff(10, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));  // byteLen
  e.movz(9, 0);                                                           // bytePos
  e.movz(12, 0);                                                          // j
  e.movReg(13, 24);                                                       // nextSel = from
  e.bind(fwdLoop);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ge, strDone);
  e.addReg(15, 22, 9);
  e.ldrb(11, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(14, 1);
  e.movz(16, 0x80);
  e.andReg(16, 11, 16);
  e.cbz(16, fwdLenDone);
  e.movz(14, 2);
  e.movz(16, 0xE0);
  e.andReg(16, 11, 16);
  e.cmpImm(16, 0xC0);
  e.bCond(Encoder::Eq, fwdLenDone);
  e.movz(14, 3);
  e.movz(16, 0xF0);
  e.andReg(16, 11, 16);
  e.cmpImm(16, 0xE0);
  e.bCond(Encoder::Eq, fwdLenDone);
  e.movz(14, 4);
  e.bind(fwdLenDone);
  e.cmpReg(12, 13);
  e.bCond(Encoder::Ne, fwdSkip);
  e.cmpReg(13, 25);
  e.bCond(Encoder::Ge, fwdSkip);
  e.movz(16, 0);
  e.bind(fwdCopyLoop);
  e.cmpReg(16, 14);
  e.bCond(Encoder::Ge, fwdCopyDone);
  e.addReg(15, 22, 9);
  e.addReg(15, 15, 16);
  e.ldrb(11, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(15, 27, 28);
  e.addReg(15, 15, 16);
  e.strb(11, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(16, 16, 1);
  e.b(fwdCopyLoop);
  e.bind(fwdCopyDone);
  e.addReg(28, 28, 14);
  e.addReg(13, 13, 26);
  e.bind(fwdSkip);
  e.addReg(9, 9, 14);
  e.addImm(12, 12, 1);
  e.b(fwdLoop);

  e.bind(strDone);
  e.strUoff(28, 27, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 27);
  e.b(finish);

  e.bind(finish);
  e.addImm(31, 31, 96);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failNotSliceable);
  emitFailCall(e, rt.fail, notSliceable);
  for (const auto& entry : recvFails) {
    e.bind(entry.first);
    emitFailCall(e, rt.fail, entry.second);
  }
  e.bind(failStartInt);
  emitFailCall(e, rt.fail, startInt);
  e.bind(failEndInt);
  emitFailCall(e, rt.fail, endInt);
  e.bind(failStepInt);
  emitFailCall(e, rt.fail, stepInt);
  e.bind(failStepZero);
  emitFailCall(e, rt.fail, stepZero);
  return mallocCall;
}

// x0 = hay (AotString*), x1 = needle (AotString*) -> x0 = byte offset of the
// first occurrence, or -1. A byte search, so `contains`/`indexOf` agree with
// the VM, whose `std::string::find` works on bytes.
std::size_t emitStrFind(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);       // hay
  e.movReg(20, 1);       // needle
  e.ldrUoff(21, 19, 0);  // hayLen
  e.ldrUoff(22, 20, 0);  // needleLen
  Encoder::Label notFound = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.cmpReg(22, 21);
  e.bCond(Encoder::Gt, notFound);  // needle longer than hay
  e.subReg(23, 21, 22);            // limit = hayLen - needleLen
  e.movz(9, 0);                    // i
  Encoder::Label loop = e.newLabel();
  Encoder::Label cmpLoop = e.newLabel();
  Encoder::Label mismatch = e.newLabel();
  e.bind(loop);
  e.cmpReg(9, 23);
  e.bCond(Encoder::Gt, notFound);
  e.movz(10, 0);  // j
  e.bind(cmpLoop);
  e.cmpReg(10, 22);
  e.bCond(Encoder::Ge, found);
  e.addReg(11, 19, 9);
  e.addReg(11, 11, 10);
  e.addImm(11, 11, 8);  // hay + 8 + i + j
  e.ldrb(12, 11, 0);
  e.addReg(13, 20, 10);
  e.addImm(13, 13, 8);  // needle + 8 + j
  e.ldrb(14, 13, 0);
  e.cmpReg(12, 14);
  e.bCond(Encoder::Ne, mismatch);
  e.addImm(10, 10, 1);
  e.b(cmpLoop);
  e.bind(mismatch);
  e.addImm(9, 9, 1);
  e.b(loop);
  e.bind(found);
  e.movReg(0, 9);
  e.b(done);
  e.bind(notFound);
  e.movImm64(0, static_cast<std::uint64_t>(-1));
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// x0 = hay, x1 = needle -> (x0 = tag, x1 = payload) of the boolean answer.
std::size_t emitStringContains(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.strFind);
  e.movImm64(1, 0);  // payload = false
  Encoder::Label notNeg = e.newLabel();
  e.movImm64(9, static_cast<std::uint64_t>(-1));
  e.cmpReg(0, 9);
  e.bCond(Encoder::Ne, notNeg);
  Encoder::Label done = e.newLabel();
  e.b(done);
  e.bind(notNeg);
  e.movImm64(1, 1);  // payload = true
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// x0 = hay, x1 = needle -> boolean. `x4` selects the end (endsWith) or the
// start (startsWith) of `hay` as the comparison origin.
std::size_t emitStringAffix(Encoder& e, Encoder::Label label, bool fromEnd) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);       // hay
  e.movReg(20, 1);       // needle
  e.ldrUoff(9, 19, 0);   // hayLen
  e.ldrUoff(10, 20, 0);  // needleLen
  e.movImm64(1, 0);      // payload = false
  Encoder::Label done = e.newLabel();
  e.cmpReg(10, 9);
  e.bCond(Encoder::Gt, done);  // needle longer -> false
  e.movz(11, 0);               // origin
  if (fromEnd) {
    e.subReg(11, 9, 10);  // origin = hayLen - needleLen
  }
  e.movz(12, 0);  // i
  Encoder::Label loop = e.newLabel();
  Encoder::Label success = e.newLabel();
  e.bind(loop);
  e.cmpReg(12, 10);
  e.bCond(Encoder::Ge, success);
  e.addReg(13, 19, 11);
  e.addReg(13, 13, 12);
  e.addImm(13, 13, 8);  // hay + 8 + origin + i
  e.ldrb(14, 13, 0);
  e.addReg(15, 20, 12);
  e.addImm(15, 15, 8);  // needle + 8 + i
  e.ldrb(16, 15, 0);
  e.cmpReg(14, 16);
  e.bCond(Encoder::Ne, done);  // mismatch -> false
  e.addImm(12, 12, 1);
  e.b(loop);
  e.bind(success);
  e.movImm64(1, 1);  // payload = true
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// x0 = hay, x1 = needle -> (x0 = tag, x1 = payload) of the code-point index of
// the first byte match, or -1. The VM counts the code points in the prefix.
std::size_t emitStringIndexOf(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.strFind);
  Encoder::Label neg = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.movImm64(9, static_cast<std::uint64_t>(-1));
  e.cmpReg(0, 9);
  e.bCond(Encoder::Eq, neg);
  e.movReg(21, 0);  // byte offset of the match
  e.addImm(22, 19, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(9, 0);   // i
  e.movz(10, 0);  // code point count
  Encoder::Label loop = e.newLabel();
  Encoder::Label countDone = e.newLabel();
  Encoder::Label skip = e.newLabel();
  e.bind(loop);
  e.cmpReg(9, 21);
  e.bCond(Encoder::Ge, countDone);
  e.addReg(11, 22, 9);
  e.ldrb(12, 11, 0);
  e.movz(13, 0xC0);
  e.andReg(12, 12, 13);
  e.cmpImm(12, 0x80);
  e.bCond(Encoder::Eq, skip);  // a continuation byte is not a new code point
  e.addImm(10, 10, 1);
  e.bind(skip);
  e.addImm(9, 9, 1);
  e.b(loop);
  e.bind(countDone);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 10);
  e.b(done);
  e.bind(neg);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movImm64(1, static_cast<std::uint64_t>(-1));
  e.bind(done);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// x0 = receiver, x1 = count -> (x0 tag, x1 payload). Negative counts and a
// result over 64 MiB fail like the VM; an empty receiver or a zero count is "".
// Returns the two `malloc` call offsets (empty, non-empty) for `ExternalRef`.
std::pair<std::size_t, std::size_t> emitStringRepeat(Encoder& e, const Runtime& rt,
                                                     Encoder::Label label) {
  std::size_t emptyMalloc = 0;
  std::size_t mallocCall = 0;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);  // receiver
  e.movReg(20, 1);  // count
  e.movz(9, 0);
  e.cmpReg(20, 9);
  Encoder::Label countOk = e.newLabel();
  e.bCond(Encoder::Ge, countOk);
  emitFailCall(e, rt.fail, rt.repeatNegative);
  e.bind(countOk);
  e.ldrUoff(21, 19, 0);  // len
  Encoder::Label empty = e.newLabel();
  Encoder::Label nonEmpty = e.newLabel();
  e.cbz(20, empty);
  e.cbz(21, empty);
  e.b(nonEmpty);
  e.bind(empty);
  e.movz(0, static_cast<std::uint32_t>(kAotStringHeaderSize));
  emptyMalloc = e.blExternal();
  e.movReg(23, 0);
  e.movz(9, 0);
  e.strUoff(9, 23, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 23);
  Encoder::Label done = e.newLabel();
  e.b(done);
  e.bind(nonEmpty);
  e.mul(22, 21, 20);  // total = len * count
  e.movImm64(9, 64ull * 1024ull * 1024ull);
  e.cmpReg(22, 9);
  Encoder::Label sizeOk = e.newLabel();
  e.bCond(Encoder::Ls, sizeOk);
  emitFailCall(e, rt.fail, rt.repeatLarge);
  e.bind(sizeOk);
  e.addImm(0, 22, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocCall = e.blExternal();
  e.movReg(23, 0);  // result
  e.strUoff(22, 23, 0);
  e.movz(10, 0);                                                       // k
  e.addImm(24, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // src
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(copyLoop);
  e.cmpReg(10, 20);
  e.bCond(Encoder::Ge, copyDone);
  e.mul(11, 10, 21);
  e.addReg(11, 23, 11);
  e.addImm(11, 11, static_cast<std::uint32_t>(kAotStringDataOffset));  // dst
  e.movz(12, 0);                                                       // j
  Encoder::Label byteLoop = e.newLabel();
  Encoder::Label byteDone = e.newLabel();
  e.bind(byteLoop);
  e.cmpReg(12, 21);
  e.bCond(Encoder::Ge, byteDone);
  e.addReg(13, 24, 12);
  e.ldrb(14, 13, 0);
  e.addReg(15, 11, 12);
  e.strb(14, 15, 0);
  e.addImm(12, 12, 1);
  e.b(byteLoop);
  e.bind(byteDone);
  e.addImm(10, 10, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 23);
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return {emptyMalloc, mallocCall};
}

// x0 = receiver -> (x0 tag, x1 payload). Reverses code points, not bytes.
// Returns the `malloc` call offset for `ExternalRef`.
std::size_t emitStringReverse(Encoder& e, Encoder::Label label) {
  std::size_t mallocCall = 0;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, 0);  // len
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocCall = e.blExternal();
  e.movReg(21, 0);  // out
  e.strUoff(20, 21, 0);
  e.addImm(22, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // src
  e.addImm(23, 21, static_cast<std::uint32_t>(kAotStringDataOffset));  // dst
  e.movReg(24, 20);  // end (byte index, exclusive)
  e.movz(9, 0);      // outPos
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(loop);
  e.cbz(24, done);
  e.subImm(10, 24, 1);  // start = end - 1
  Encoder::Label backLoop = e.newLabel();
  Encoder::Label backDone = e.newLabel();
  e.bind(backLoop);
  e.cbz(10, backDone);
  e.addReg(11, 22, 10);
  e.ldrb(12, 11, 0);
  e.movz(13, 0xC0);
  e.andReg(12, 12, 13);
  e.cmpImm(12, 0x80);
  e.bCond(Encoder::Ne, backDone);
  e.subImm(10, 10, 1);
  e.b(backLoop);
  e.bind(backDone);
  e.movReg(11, 10);  // j = start
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(copyLoop);
  e.cmpReg(11, 24);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(12, 22, 11);
  e.ldrb(13, 12, 0);
  e.addReg(14, 23, 9);
  e.strb(13, 14, 0);
  e.addImm(11, 11, 1);
  e.addImm(9, 9, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movReg(24, 10);  // end = start
  e.b(loop);
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 21);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = byte pointer -> x0 = code point, x1 = length in bytes. Assumes valid UTF-8.
std::size_t emitDecodeCodePoint(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.ldrb(9, 0, 0);  // b0
  e.cmpImm(9, 0x80);
  Encoder::Label two = e.newLabel();
  Encoder::Label three = e.newLabel();
  Encoder::Label four = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bCond(Encoder::Cs, two);  // b0 >= 0x80
  e.movReg(0, 9);
  e.movz(1, 1);
  e.b(done);
  e.bind(two);
  e.movz(10, 0xE0);
  e.andReg(11, 9, 10);
  e.cmpImm(11, 0xC0);
  e.bCond(Encoder::Ne, three);
  e.ldrb(12, 0, 1);
  e.movz(13, 0x1F);
  e.andReg(9, 9, 13);
  e.lslImm(9, 9, 6);
  e.movz(13, 0x3F);
  e.andReg(12, 12, 13);
  e.orrReg(0, 9, 12);
  e.movz(1, 2);
  e.b(done);
  e.bind(three);
  e.movz(10, 0xF0);
  e.andReg(11, 9, 10);
  e.cmpImm(11, 0xE0);
  e.bCond(Encoder::Ne, four);
  e.ldrb(12, 0, 1);
  e.ldrb(14, 0, 2);
  e.movz(13, 0x0F);
  e.andReg(9, 9, 13);
  e.lslImm(9, 9, 12);
  e.movz(13, 0x3F);
  e.andReg(12, 12, 13);
  e.lslImm(12, 12, 6);
  e.orrReg(9, 9, 12);
  e.andReg(14, 14, 13);
  e.orrReg(0, 9, 14);
  e.movz(1, 3);
  e.b(done);
  e.bind(four);
  e.ldrb(12, 0, 1);
  e.ldrb(14, 0, 2);
  e.ldrb(15, 0, 3);
  e.movz(13, 0x07);
  e.andReg(9, 9, 13);
  e.lslImm(9, 9, 18);
  e.movz(13, 0x3F);
  e.andReg(12, 12, 13);
  e.lslImm(12, 12, 12);
  e.orrReg(9, 9, 12);
  e.andReg(14, 14, 13);
  e.lslImm(14, 14, 6);
  e.orrReg(9, 9, 14);
  e.andReg(15, 15, 13);
  e.orrReg(0, 9, 15);
  e.movz(1, 4);
  e.bind(done);
  e.ret();
  return 0;
}

// x0 = code point -> x0 = 1 if Unicode White_Space, else 0 (kUnicodeSpaceRanges).
std::size_t emitIsSpace(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.movReg(1, 0);  // cp
  e.movz(0, 0);    // result
  Encoder::Label space = e.newLabel();
  Encoder::Label l20 = e.newLabel();
  Encoder::Label l2028 = e.newLabel();
  Encoder::Label l202f = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.cmpImm(1, 0x09);
  e.bCond(Encoder::Cc, l20);
  e.cmpImm(1, 0x0D);
  e.bCond(Encoder::Ls, space);
  e.bind(l20);
  e.cmpImm(1, 0x20);
  e.bCond(Encoder::Eq, space);
  e.cmpImm(1, 0x85);
  e.bCond(Encoder::Eq, space);
  e.cmpImm(1, 0xA0);
  e.bCond(Encoder::Eq, space);
  e.movImm64(9, 0x1680);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Eq, space);
  e.movImm64(9, 0x2000);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Cc, l2028);
  e.movImm64(9, 0x200A);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Ls, space);
  e.bind(l2028);
  e.movImm64(9, 0x2028);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Cc, l202f);
  e.movImm64(9, 0x2029);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Ls, space);
  e.bind(l202f);
  e.movImm64(9, 0x202F);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Eq, space);
  e.movImm64(9, 0x205F);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Eq, space);
  e.movImm64(9, 0x3000);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Eq, space);
  e.b(done);
  e.bind(space);
  e.movz(0, 1);
  e.bind(done);
  e.ret();
  return 0;
}

// x0 = receiver, x1 = side (0 both, 1 start, 2 end) -> (x0 tag, x1 payload).
// Returns the `malloc` call offset for `ExternalRef`.
std::size_t emitStringTrim(Encoder& e, const Runtime& rt, Encoder::Label label) {
  std::size_t mallocCall = 0;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                     // receiver
  e.movReg(20, 1);                                                     // side
  e.ldrUoff(21, 19, 0);                                                // len
  e.addImm(22, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // data
  Encoder::Label beginDone = e.newLabel();
  e.cmpImm(20, 2);
  e.bCond(Encoder::Eq, beginDone);  // side == end only
  e.movz(23, 0);                    // begin
  Encoder::Label beginLoop = e.newLabel();
  e.bind(beginLoop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, beginDone);
  e.addReg(26, 22, 23);
  e.movReg(0, 26);
  e.bl(rt.decodeCodePoint);
  e.movReg(25, 1);  // save length
  e.bl(rt.isSpace);
  e.cbz(0, beginDone);
  e.addReg(23, 23, 25);
  e.b(beginLoop);
  e.bind(beginDone);
  Encoder::Label endDone = e.newLabel();
  e.movReg(24, 21);  // end
  e.cmpImm(20, 1);
  e.bCond(Encoder::Eq, endDone);  // side == start only
  Encoder::Label endLoop = e.newLabel();
  e.bind(endLoop);
  e.cmpReg(24, 23);
  e.bCond(Encoder::Ls, endDone);
  e.subImm(25, 24, 1);  // start of last code point
  Encoder::Label backLoop = e.newLabel();
  Encoder::Label backDone = e.newLabel();
  e.bind(backLoop);
  e.cbz(25, backDone);
  e.addReg(26, 22, 25);
  e.ldrb(27, 26, 0);
  e.movz(9, 0xC0);
  e.andReg(27, 27, 9);
  e.cmpImm(27, 0x80);
  e.bCond(Encoder::Ne, backDone);
  e.subImm(25, 25, 1);
  e.b(backLoop);
  e.bind(backDone);
  e.addReg(26, 22, 25);
  e.movReg(0, 26);
  e.bl(rt.decodeCodePoint);
  e.bl(rt.isSpace);
  e.cbz(0, endDone);
  e.movReg(24, 25);  // end = start
  e.b(endLoop);
  e.bind(endDone);
  e.subReg(28, 24, 23);  // count = end - begin
  e.addImm(0, 28, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocCall = e.blExternal();
  e.movReg(10, 0);  // result
  e.strUoff(28, 10, 0);
  e.addImm(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));  // dst
  e.addReg(12, 22, 23);                                                // src = data + begin
  e.movz(13, 0);                                                       // j
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(copyLoop);
  e.cmpReg(13, 28);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(14, 12, 13);
  e.ldrb(15, 14, 0);
  e.addReg(14, 11, 13);
  e.strb(15, 14, 0);
  e.addImm(13, 13, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 10);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = receiver, x1 = start, x2 = hasLength, x3 = length -> (x0 tag, x1 payload).
// Code-point substring with the VM's negative-index and clamp rules. Returns the
// `malloc` call offset for `ExternalRef`.
std::size_t emitStringSubstr(Encoder& e, const Runtime& rt, Encoder::Label label) {
  std::size_t mallocCall = 0;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                     // receiver
  e.movReg(20, 1);                                                     // start
  e.movReg(21, 2);                                                     // hasLength
  e.movReg(22, 3);                                                     // length
  e.ldrUoff(23, 19, 0);                                                // len
  e.addImm(24, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // data
  // count code points
  e.movz(25, 0);
  e.movz(9, 0);
  Encoder::Label w1 = e.newLabel();
  Encoder::Label w1done = e.newLabel();
  e.bind(w1);
  e.cmpReg(9, 23);
  e.bCond(Encoder::Ge, w1done);
  e.addReg(10, 24, 9);
  e.ldrb(11, 10, 0);
  e.movz(12, 0xC0);
  e.andReg(11, 11, 12);
  e.cmpImm(11, 0x80);
  Encoder::Label cont = e.newLabel();
  e.bCond(Encoder::Eq, cont);
  e.addImm(25, 25, 1);
  e.bind(cont);
  e.addImm(9, 9, 1);
  e.b(w1);
  e.bind(w1done);
  // start < 0 -> start += cpCount
  e.movz(9, 0);
  e.cmpReg(20, 9);
  Encoder::Label s1 = e.newLabel();
  e.bCond(Encoder::Ge, s1);
  e.addReg(20, 20, 25);
  e.bind(s1);
  // start < 0 -> 0
  e.movz(9, 0);
  e.cmpReg(20, 9);
  Encoder::Label s2 = e.newLabel();
  e.bCond(Encoder::Ge, s2);
  e.movz(20, 0);
  e.bind(s2);
  // start > cpCount -> cpCount
  e.cmpReg(20, 25);
  Encoder::Label s3 = e.newLabel();
  e.bCond(Encoder::Ls, s3);
  e.movReg(20, 25);
  e.bind(s3);
  // count
  Encoder::Label countReady = e.newLabel();
  Encoder::Label countDefault = e.newLabel();
  e.cbz(21, countDefault);
  e.movReg(26, 22);
  e.movz(9, 0);
  e.cmpReg(26, 9);
  Encoder::Label c1 = e.newLabel();
  e.bCond(Encoder::Ge, c1);
  e.movz(26, 0);
  e.bind(c1);
  e.b(countReady);
  e.bind(countDefault);
  e.subReg(26, 25, 20);
  e.bind(countReady);
  // find beginByte/endByte over code points
  e.movReg(27, 23);
  e.movReg(28, 23);
  e.movz(9, 0);   // cpIndex
  e.movz(10, 0);  // bytePos
  Encoder::Label w2 = e.newLabel();
  Encoder::Label w2done = e.newLabel();
  e.bind(w2);
  e.cmpReg(10, 23);
  e.bCond(Encoder::Ge, w2done);
  e.cmpReg(9, 20);
  Encoder::Label nb = e.newLabel();
  e.bCond(Encoder::Ne, nb);
  e.movReg(27, 10);
  e.bind(nb);
  e.addReg(11, 20, 26);
  e.cmpReg(9, 11);
  Encoder::Label ne = e.newLabel();
  e.bCond(Encoder::Ne, ne);
  e.movReg(28, 10);
  e.b(w2done);
  e.bind(ne);
  e.addReg(12, 24, 10);
  e.ldrb(13, 12, 0);
  Encoder::Label s4 = e.newLabel();
  Encoder::Label s5 = e.newLabel();
  Encoder::Label s6 = e.newLabel();
  Encoder::Label s7 = e.newLabel();
  e.cmpImm(13, 0x80);
  e.bCond(Encoder::Cc, s4);
  e.movz(14, 0xE0);
  e.andReg(15, 13, 14);
  e.cmpImm(15, 0xC0);
  e.bCond(Encoder::Eq, s5);
  e.movz(14, 0xF0);
  e.andReg(15, 13, 14);
  e.cmpImm(15, 0xE0);
  e.bCond(Encoder::Eq, s6);
  e.addImm(10, 10, 4);
  e.b(s7);
  e.bind(s4);
  e.addImm(10, 10, 1);
  e.b(s7);
  e.bind(s5);
  e.addImm(10, 10, 2);
  e.b(s7);
  e.bind(s6);
  e.addImm(10, 10, 3);
  e.bind(s7);
  e.addImm(9, 9, 1);
  e.b(w2);
  e.bind(w2done);
  e.subReg(25, 28, 27);  // byte count (callee-saved across malloc)
  e.addImm(0, 25, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocCall = e.blExternal();
  e.movReg(10, 0);
  e.strUoff(25, 10, 0);
  e.addImm(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(12, 24, 27);
  e.movz(13, 0);
  Encoder::Label cl = e.newLabel();
  Encoder::Label cldone = e.newLabel();
  e.bind(cl);
  e.cmpReg(13, 25);
  e.bCond(Encoder::Ge, cldone);
  e.addReg(14, 12, 13);
  e.ldrb(9, 14, 0);
  e.addReg(14, 11, 13);
  e.strb(9, 14, 0);
  e.addImm(13, 13, 1);
  e.b(cl);
  e.bind(cldone);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 10);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

struct FormatCalls {
  std::size_t snprintfCall = 0;
  std::size_t strtodCall = 0;
  std::size_t strtofCall = 0;
};

// long oskel_format_double(long tag, long payload, char* out)
//
// Writes the shortest round-trip text for a Float/Double and returns its length.
// The significant digits come from libSystem's correctly rounded `%.*g`, tried
// at increasing precision until the text parses back to the same bits (`strtof`
// for a Float, `strtod` for a Double); the fixed and scientific forms are then
// rebuilt here so the presentation follows `std::to_chars` (the shorter of the
// two, fixed on a tie) instead of `%g`'s rule.
FormatCalls emitFormatDouble(Encoder& e, Encoder::Label label, const Message& fmt) {
  FormatCalls calls;
  Encoder::Label special = e.newLabel();
  Encoder::Label finite = e.newLabel();
  Encoder::Label zero = e.newLabel();
  Encoder::Label zeroBody = e.newLabel();
  Encoder::Label infBody = e.newLabel();
  Encoder::Label nanPath = e.newLabel();
  Encoder::Label limitSet = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label parseDouble = e.newLabel();
  Encoder::Label nextP = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label parseLoop = e.newLabel();
  Encoder::Label parseDone = e.newLabel();
  Encoder::Label expStart = e.newLabel();
  Encoder::Label expPlus = e.newLabel();
  Encoder::Label expLoop = e.newLabel();
  Encoder::Label dot = e.newLabel();
  Encoder::Label noFrac = e.newLabel();
  Encoder::Label stripLead = e.newLabel();
  Encoder::Label leadDone = e.newLabel();
  Encoder::Label shiftLoop = e.newLabel();
  Encoder::Label shiftDone = e.newLabel();
  Encoder::Label stripTrail = e.newLabel();
  Encoder::Label trailDone = e.newLabel();
  Encoder::Label fixedKGe = e.newLabel();
  Encoder::Label fixedKPos = e.newLabel();
  Encoder::Label fixedKNeg = e.newLabel();
  Encoder::Label fixDigitsLoop = e.newLabel();
  Encoder::Label fixDigitsDone = e.newLabel();
  Encoder::Label fixZeroLoop = e.newLabel();
  Encoder::Label fixIntLoop = e.newLabel();
  Encoder::Label fixDot = e.newLabel();
  Encoder::Label fixFracLoop = e.newLabel();
  Encoder::Label fixNegZeros = e.newLabel();
  Encoder::Label fixNegDigits = e.newLabel();
  Encoder::Label fixNegLoop = e.newLabel();
  Encoder::Label fixedEnd = e.newLabel();
  Encoder::Label sciEnd = e.newLabel();
  Encoder::Label sciFrac = e.newLabel();
  Encoder::Label sciExp = e.newLabel();
  Encoder::Label sciPos = e.newLabel();
  Encoder::Label sciAbs = e.newLabel();
  Encoder::Label sciWidth = e.newLabel();
  Encoder::Label sciPow = e.newLabel();
  Encoder::Label sciPowDone = e.newLabel();
  Encoder::Label sciEmit = e.newLabel();
  Encoder::Label useSci = e.newLabel();
  Encoder::Label copy = e.newLabel();
  Encoder::Label copyBody = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label finish = e.newLabel();

  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.subImm(31, 31, 928);
  e.movReg(19, 2);  // out
  e.movReg(20, 1);  // bits
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.cset(21, Encoder::Eq);  // isFloat
  e.lsrImm(28, 20, 63);     // sign
  e.addImm(22, 31, 0);      // snprintf buffer (sp)
  e.addImm(23, 31, 64);     // digits
  e.addImm(24, 31, 128);    // fixed text
  e.addImm(25, 31, 528);    // scientific text

  // Exponent and fraction of the binary64 payload.
  e.lsrImm(9, 20, 52);
  e.movz(10, 0x7FF);
  e.andReg(9, 9, 10);
  e.lslImm(10, 20, 12);
  e.lsrImm(10, 10, 12);
  e.cmpImm(9, 0x7FF);
  e.bCond(Encoder::Eq, special);
  e.cbnz(9, finite);
  e.cbnz(10, finite);
  e.b(zero);

  e.bind(finite);
  // The binary32 bits a Float payload widens from, for the strtof round trip.
  e.fmovToFp(0, 20);
  e.fcvtToSingle(0, 0);
  e.fmovFromFp32(27, 0);

  e.movz(26, 1);  // precision
  e.bind(loop);
  e.movReg(0, 22);
  e.movz(1, 64);
  e.adr(2, fmt.label);
  e.movReg(3, 26);
  e.fmovToFp(0, 20);
  calls.snprintfCall = e.blExternal();
  e.movReg(0, 22);
  e.movz(1, 0);
  e.cbz(21, parseDouble);
  calls.strtofCall = e.blExternal();
  e.fmovFromFp32(9, 0);
  e.cmpReg(9, 27);
  e.bCond(Encoder::Eq, found);
  e.b(nextP);
  e.bind(parseDouble);
  calls.strtodCall = e.blExternal();
  e.fmovFromFp(9, 0);
  e.cmpReg(9, 20);
  e.bCond(Encoder::Eq, found);
  e.bind(nextP);
  e.addImm(26, 26, 1);
  e.movz(12, 9);
  e.cbnz(21, limitSet);
  e.movz(12, 17);
  e.bind(limitSet);
  e.cmpReg(26, 12);
  e.bCond(Encoder::Le, loop);
  e.b(found);

  // Parse the `%g` text into raw digits, their count and the decimal exponent
  // k (value = 0.d0d1... * 10^k). The sign is taken from the bits, not the text.
  e.bind(found);
  e.movz(8, 0);   // cursor
  e.movz(10, 0);  // digit count
  e.movz(11, 0);  // fraction digits
  e.movz(12, 0);  // exponent
  e.movz(13, 1);  // exponent sign
  e.movz(14, 0);  // seen dot
  e.addReg(16, 22, 8);
  e.ldrb(9, 16, 0);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, parseLoop);
  e.movz(8, 1);
  e.bind(parseLoop);
  e.addReg(16, 22, 8);
  e.ldrb(9, 16, 0);
  e.cbz(9, parseDone);
  e.cmpImm(9, 'e');
  e.bCond(Encoder::Eq, expStart);
  e.cmpImm(9, 'E');
  e.bCond(Encoder::Eq, expStart);
  e.cmpImm(9, '.');
  e.bCond(Encoder::Eq, dot);
  e.subImm(9, 9, '0');
  e.addReg(16, 23, 10);
  e.strb(9, 16, 0);
  e.addImm(10, 10, 1);
  e.cbz(14, noFrac);
  e.addImm(11, 11, 1);
  e.bind(noFrac);
  e.addImm(8, 8, 1);
  e.b(parseLoop);
  e.bind(dot);
  e.movz(14, 1);
  e.addImm(8, 8, 1);
  e.b(parseLoop);
  e.bind(expStart);
  e.addImm(8, 8, 1);
  e.addReg(16, 22, 8);
  e.ldrb(9, 16, 0);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, expPlus);
  e.movn(13, 0);
  e.addImm(8, 8, 1);
  e.b(expLoop);
  e.bind(expPlus);
  e.cmpImm(9, '+');
  e.bCond(Encoder::Ne, expLoop);
  e.addImm(8, 8, 1);
  e.bind(expLoop);
  e.addReg(16, 22, 8);
  e.ldrb(9, 16, 0);
  e.cbz(9, parseDone);
  e.subImm(9, 9, '0');
  e.movz(16, 10);
  e.mul(12, 12, 16);
  e.addReg(12, 12, 9);
  e.addImm(8, 8, 1);
  e.b(expLoop);

  e.bind(parseDone);
  // Strip leading zeros, then move the significant digits to digits[0..].
  e.movz(8, 0);
  e.bind(stripLead);
  e.subImm(16, 10, 1);
  e.cmpReg(8, 16);
  e.bCond(Encoder::Ge, leadDone);
  e.addReg(16, 23, 8);
  e.ldrb(9, 16, 0);
  e.cbnz(9, leadDone);
  e.addImm(8, 8, 1);
  e.b(stripLead);
  e.bind(leadDone);
  e.movz(16, 0);
  e.bind(shiftLoop);
  e.cmpReg(16, 10);
  e.bCond(Encoder::Ge, shiftDone);
  e.addReg(17, 8, 16);
  e.addReg(17, 23, 17);
  e.ldrb(9, 17, 0);
  e.addReg(17, 23, 16);
  e.strb(9, 17, 0);
  e.addImm(16, 16, 1);
  e.b(shiftLoop);
  e.bind(shiftDone);
  e.subReg(10, 10, 8);
  e.bind(stripTrail);
  e.cmpImm(10, 1);
  e.bCond(Encoder::Le, trailDone);
  e.subImm(16, 10, 1);
  e.addReg(16, 23, 16);
  e.ldrb(9, 16, 0);
  e.cbnz(9, trailDone);
  e.subImm(10, 10, 1);
  e.b(stripTrail);
  e.bind(trailDone);
  e.mul(12, 12, 13);
  e.addReg(9, 10, 12);
  e.subReg(9, 9, 11);  // k

  // Fixed form into text.
  e.movz(12, 0);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ge, fixedKGe);
  e.cmpImm(9, 0);
  e.bCond(Encoder::Le, fixedKNeg);
  e.b(fixedKPos);

  e.bind(fixedKGe);
  e.movz(16, 0);
  e.bind(fixDigitsLoop);
  e.cmpReg(16, 10);
  e.bCond(Encoder::Ge, fixDigitsDone);
  e.addReg(17, 23, 16);
  e.ldrb(13, 17, 0);
  e.addImm(13, 13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.addImm(16, 16, 1);
  e.b(fixDigitsLoop);
  e.bind(fixDigitsDone);
  e.subReg(16, 9, 10);
  e.bind(fixZeroLoop);
  e.cbz(16, fixedEnd);
  e.movz(13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.subImm(16, 16, 1);
  e.b(fixZeroLoop);

  e.bind(fixedKPos);
  e.movz(16, 0);
  e.bind(fixIntLoop);
  e.cmpReg(16, 9);
  e.bCond(Encoder::Ge, fixDot);
  e.addReg(17, 23, 16);
  e.ldrb(13, 17, 0);
  e.addImm(13, 13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.addImm(16, 16, 1);
  e.b(fixIntLoop);
  e.bind(fixDot);
  e.movz(13, '.');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.bind(fixFracLoop);
  e.cmpReg(16, 10);
  e.bCond(Encoder::Ge, fixedEnd);
  e.addReg(17, 23, 16);
  e.ldrb(13, 17, 0);
  e.addImm(13, 13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.addImm(16, 16, 1);
  e.b(fixFracLoop);

  e.bind(fixedKNeg);
  e.movz(13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.movz(13, '.');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.neg(16, 9);
  e.bind(fixNegZeros);
  e.cbz(16, fixNegDigits);
  e.movz(13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.subImm(16, 16, 1);
  e.b(fixNegZeros);
  e.bind(fixNegDigits);
  e.movz(16, 0);
  e.bind(fixNegLoop);
  e.cmpReg(16, 10);
  e.bCond(Encoder::Ge, fixedEnd);
  e.addReg(17, 23, 16);
  e.ldrb(13, 17, 0);
  e.addImm(13, 13, '0');
  e.addReg(17, 24, 12);
  e.strb(13, 17, 0);
  e.addImm(12, 12, 1);
  e.addImm(16, 16, 1);
  e.b(fixNegLoop);

  // Scientific form into text2.
  e.bind(fixedEnd);
  e.movz(13, 0);
  e.ldrb(14, 23, 0);
  e.addImm(14, 14, '0');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.cmpImm(10, 1);
  e.bCond(Encoder::Le, sciExp);
  e.movz(14, '.');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.movz(16, 1);
  e.bind(sciFrac);
  e.cmpReg(16, 10);
  e.bCond(Encoder::Ge, sciExp);
  e.addReg(17, 23, 16);
  e.ldrb(14, 17, 0);
  e.addImm(14, 14, '0');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.addImm(16, 16, 1);
  e.b(sciFrac);
  e.bind(sciExp);
  e.movz(14, 'e');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.subImm(9, 9, 1);
  e.cmpImm(9, 0);
  e.bCond(Encoder::Ge, sciPos);
  e.movz(14, '-');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.neg(9, 9);
  e.b(sciAbs);
  e.bind(sciPos);
  e.movz(14, '+');
  e.addReg(17, 25, 13);
  e.strb(14, 17, 0);
  e.addImm(13, 13, 1);
  e.bind(sciAbs);
  e.movz(15, 2);
  e.cmpImm(9, 100);
  e.bCond(Encoder::Lt, sciWidth);
  e.movz(15, 3);
  e.bind(sciWidth);
  e.movz(16, 1);
  e.movz(17, 10);
  e.subImm(18, 15, 1);
  e.bind(sciPow);
  e.cbz(18, sciPowDone);
  e.mul(16, 16, 17);
  e.subImm(18, 18, 1);
  e.b(sciPow);
  e.bind(sciPowDone);
  e.bind(sciEmit);
  e.cbz(15, sciEnd);
  e.udiv(0, 9, 16);
  e.msub(9, 0, 16, 9);
  e.addImm(0, 0, '0');
  e.addReg(1, 25, 13);
  e.strb(0, 1, 0);
  e.addImm(13, 13, 1);
  e.udiv(16, 16, 17);
  e.subImm(15, 15, 1);
  e.b(sciEmit);

  e.bind(sciEnd);
  e.cmpReg(12, 13);
  e.bCond(Encoder::Gt, useSci);
  e.movReg(1, 24);
  e.movReg(2, 12);
  e.b(copy);
  e.bind(useSci);
  e.movReg(1, 25);
  e.movReg(2, 13);
  e.bind(copy);
  e.movReg(0, 19);
  e.movz(3, 0);
  e.cbz(28, copyBody);
  e.movz(4, '-');
  e.strb(4, 0, 0);
  e.addImm(3, 3, 1);
  e.bind(copyBody);
  e.movz(4, 0);
  e.bind(copyLoop);
  e.cmpReg(4, 2);
  e.bCond(Encoder::Ge, finish);
  e.addReg(5, 1, 4);
  e.ldrb(6, 5, 0);
  e.addReg(5, 0, 3);
  e.strb(6, 5, 0);
  e.addImm(4, 4, 1);
  e.addImm(3, 3, 1);
  e.b(copyLoop);

  e.bind(special);
  e.cbnz(10, nanPath);
  e.movReg(0, 19);
  e.movz(3, 0);
  e.cbz(28, infBody);
  e.movz(4, '-');
  e.strb(4, 0, 0);
  e.addImm(3, 3, 1);
  e.bind(infBody);
  e.addReg(5, 0, 3);
  e.movz(4, 'i');
  e.strb(4, 5, 0);
  e.movz(4, 'n');
  e.strb(4, 5, 1);
  e.movz(4, 'f');
  e.strb(4, 5, 2);
  e.addImm(3, 3, 3);
  e.b(finish);
  e.bind(nanPath);
  e.movReg(0, 19);
  e.movz(3, 0);
  e.addReg(5, 0, 3);
  e.movz(4, 'n');
  e.strb(4, 5, 0);
  e.movz(4, 'a');
  e.strb(4, 5, 1);
  e.movz(4, 'n');
  e.strb(4, 5, 2);
  e.movz(3, 3);
  e.b(finish);

  e.bind(zero);
  e.movReg(0, 19);
  e.movz(3, 0);
  e.cbz(28, zeroBody);
  e.movz(4, '-');
  e.strb(4, 0, 0);
  e.addImm(3, 3, 1);
  e.bind(zeroBody);
  e.movz(4, '0');
  e.addReg(5, 0, 3);
  e.strb(4, 5, 0);
  e.addImm(3, 3, 1);

  e.bind(finish);
  e.movReg(0, 3);
  e.addImm(31, 31, 928);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return calls;
}

// AotValue oskel_pack_rest(AotValue* first, long count): a fixed array whose
// items are the extra arguments, copied out of the caller's window. The arm64
// register file grows up, so the first extra is `first` and item i sits at
// `first + 16*i`.
// Returns the value in x0/x1 (tag, payload).

// AotArray* oskel_array_new(long capacity): one allocation holding the 24-byte
// header followed by max(capacity, 4) 16-byte slots, with a zero length. The
// items pointer is the header plus the header size, so a literal needs no
// separate block and the first append never grows.
std::size_t emitArrayNew(Encoder& e, Encoder::Label label) {
  Encoder::Label hasCapacity = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.cmpImm(19, 4);
  e.bCond(Encoder::Ge, hasCapacity);
  e.movz(19, 4);
  e.bind(hasCapacity);
  e.lslImm(0, 19, 4);
  e.addImm(0, 0, static_cast<std::uint32_t>(kAotArrayHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movz(9, 0);
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.strUoff(19, 0, static_cast<std::uint32_t>(kAotArrayCapacityOffset));
  e.addImm(9, 0, static_cast<std::uint32_t>(kAotArrayHeaderSize));
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// void oskel_array_grow(AotArray* header, long needed): reallocate the items
// block to max(needed, max(4, 2 * capacity)) and copy the live entries. The old
// block is abandoned, as the arena is.
std::size_t emitArrayGrow(Encoder& e, Encoder::Label label) {
  Encoder::Label done = e.newLabel();
  Encoder::Label doubleCap = e.newLabel();
  Encoder::Label haveCap = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotArrayCapacityOffset));
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.lslImm(22, 21, 1);
  e.cmpImm(22, 4);
  e.bCond(Encoder::Ge, doubleCap);
  e.movz(22, 4);
  e.bind(doubleCap);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, haveCap);
  e.movReg(22, 20);
  e.bind(haveCap);
  e.lslImm(0, 22, 4);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(23, 0);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(11, 0);
  e.bind(copyLoop);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Ge, copyDone);
  e.lslImm(12, 11, 4);
  e.addReg(13, 10, 12);
  e.ldrUoff(14, 13, 0);
  e.ldrUoff(15, 13, 8);
  e.addReg(13, 23, 12);
  e.strUoff(14, 13, 0);
  e.strUoff(15, 13, 8);
  e.addImm(11, 11, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.strUoff(22, 19, static_cast<std::uint32_t>(kAotArrayCapacityOffset));
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// void oskel_array_set(AotArray* header, long index, long tag, long payload):
// a negative index counts back, `index == length` appends (growing first when
// full), anything else is a bounds failure.
void emitArraySet(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label nonNegative = e.newLabel();
  Encoder::Label store = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label outOfRange = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.movReg(22, 3);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, nonNegative);
  e.addReg(20, 20, 23);
  e.bind(nonNegative);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 23);
  e.bCond(Encoder::Gt, outOfRange);
  e.bCond(Encoder::Ne, store);
  e.ldrUoff(24, 19, static_cast<std::uint32_t>(kAotArrayCapacityOffset));
  e.cmpReg(23, 24);
  e.bCond(Encoder::Lt, store);
  e.movReg(0, 19);
  e.addImm(1, 23, 1);
  e.bl(rt.arrayGrow);
  e.bind(store);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(10, 20, 4);
  e.addReg(9, 9, 10);
  e.strUoff(21, 9, 0);
  e.strUoff(22, 9, 8);
  e.cmpReg(20, 23);
  e.bCond(Encoder::Ne, done);
  e.addImm(23, 23, 1);
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(outOfRange);
  emitFailCall(e, rt.fail, rt.boundsFail);
}

// (tag, payload) oskel_array_get(AotArray* header, long index): a negative
// index counts back; out of range is a bounds failure.
void emitArrayGet(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label nonNegative = e.newLabel();
  Encoder::Label outOfRange = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, nonNegative);
  e.addReg(20, 20, 9);
  e.bind(nonNegative);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Ge, outOfRange);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(11, 20, 4);
  e.addReg(10, 10, 11);
  e.ldrUoff(0, 10, 0);
  e.ldrUoff(1, 10, 8);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(outOfRange);
  emitFailCall(e, rt.fail, rt.boundsFail);
}

// long oskel_string_equal(AotString* a, AotString* b): 1 when the lengths and
// bytes match, else 0.
void emitStringEqual(Encoder& e, Encoder::Label label) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label equal = e.newLabel();
  Encoder::Label notEqual = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.ldrUoff(10, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  e.movz(11, 0);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Ge, equal);
  e.bind(loop);
  e.addReg(13, 19, 11);
  e.ldrb(12, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(14, 20, 11);
  e.ldrb(15, 14, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpReg(12, 15);
  e.bCond(Encoder::Ne, notEqual);
  e.addImm(11, 11, 1);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Lt, loop);
  e.bind(equal);
  e.movz(0, 1);
  e.b(done);
  e.bind(notEqual);
  e.movz(0, 0);
  e.bind(done);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// AotMap* oskel_map_new(long capacity): one allocation holding the 56-byte
// header followed by max(capacity, 4) 24-byte entries, all counters zero.
std::size_t emitMapNew(Encoder& e, Encoder::Label label) {
  Encoder::Label capOk = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.cmpImm(0, 4);
  e.bCond(Encoder::Ge, capOk);
  e.movz(0, 4);
  e.bind(capOk);
  e.movReg(19, 0);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(0, 19, 9);
  e.addImm(0, 0, static_cast<std::uint32_t>(kAotMapHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(20, 0);
  e.movz(9, 0);
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.strUoff(19, 20, static_cast<std::uint32_t>(kAotMapCapacityOffset));
  e.addImm(10, 20, static_cast<std::uint32_t>(kAotMapHeaderSize));
  e.strUoff(10, 20, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotMapHashCapacityOffset));
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotMapHashTableOffset));
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotMapClassNameOffset));
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotMapMethodsOffset));
  e.movReg(0, 20);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// void oskel_map_grow(AotMap* map, long needed): reallocate the entry block to
// max(needed, max(4, 2 * capacity)) and copy the live entries.
std::size_t emitMapGrow(Encoder& e, Encoder::Label label) {
  Encoder::Label done = e.newLabel();
  Encoder::Label doubleCap = e.newLabel();
  Encoder::Label haveCap = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotMapCapacityOffset));
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.lslImm(22, 21, 1);
  e.cmpImm(22, 4);
  e.bCond(Encoder::Ge, doubleCap);
  e.movz(22, 4);
  e.bind(doubleCap);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, haveCap);
  e.movReg(22, 20);
  e.bind(haveCap);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(0, 22, 9);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(23, 0);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.movz(11, 0);
  e.bind(copyLoop);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Ge, copyDone);
  e.movz(12, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(13, 11, 12);
  e.addReg(14, 10, 13);
  e.addReg(15, 23, 13);
  e.ldrUoff(16, 14, 0);
  e.ldrUoff(17, 14, 8);
  e.strUoff(16, 15, 0);
  e.strUoff(17, 15, 8);
  e.ldrUoff(16, 14, 16);
  e.strUoff(16, 15, 16);
  e.addImm(11, 11, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.strUoff(22, 19, static_cast<std::uint32_t>(kAotMapCapacityOffset));
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// (tag, payload) oskel_map_get(AotMap* map, AotString* key): the value of the
// first entry whose key matches, or nil.
void emitMapGet(Encoder& e, Encoder::Label label, Encoder::Label strEq) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label notFound = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, notFound);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 23, 9);
  e.addReg(10, 22, 10);
  e.ldrUoff(11, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.movReg(0, 11);
  e.movReg(1, 20);
  e.bl(strEq);
  e.cbnz(0, found);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(found);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 23, 9);
  e.addReg(10, 22, 10);
  e.ldrUoff(0, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.ldrUoff(1, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset + 8));
  e.b(done);
  e.bind(notFound);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// void oskel_map_set(AotMap* map, AotString* key, long tag, long payload):
// update the matching entry or append a new one (growing first when full).
void emitMapSet(Encoder& e, Encoder::Label label, Encoder::Label strEq, Encoder::Label mapGrow) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label update = e.newLabel();
  Encoder::Label append = e.newLabel();
  Encoder::Label haveCap = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.movReg(22, 3);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(24, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.movz(25, 0);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, append);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 25, 9);
  e.addReg(10, 24, 10);
  e.ldrUoff(11, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.movReg(0, 11);
  e.movReg(1, 20);
  e.bl(strEq);
  e.cbnz(0, update);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(update);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 25, 9);
  e.addReg(10, 24, 10);
  e.strUoff(21, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.strUoff(22, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset + 8));
  e.b(done);
  e.bind(append);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotMapCapacityOffset));
  e.cmpReg(23, 9);
  e.bCond(Encoder::Lt, haveCap);
  e.movReg(0, 19);
  e.addImm(1, 23, 1);
  e.bl(mapGrow);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(24, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.bind(haveCap);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 23, 9);
  e.addReg(10, 24, 10);
  e.strUoff(20, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.strUoff(21, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.strUoff(22, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset + 8));
  e.addImm(23, 23, 1);
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.bind(done);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// AotString* oskel_concat(AotString* a, AotString* b): a fresh string holding
// `a`'s bytes followed by `b`'s. Both operands are valid UTF-8, so the byte
// concatenation is too.
std::size_t emitConcat(Encoder& e, Encoder::Label label) {
  Encoder::Label loopA = e.newLabel();
  Encoder::Label startB = e.newLabel();
  Encoder::Label loopB = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 1);
  e.movReg(20, 3);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addReg(23, 21, 22);
  e.addImm(0, 23, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(24, 0);
  e.strUoff(23, 24, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(11, 0);
  e.bind(loopA);
  e.cmpReg(11, 21);
  e.bCond(Encoder::Ge, startB);
  e.addReg(12, 19, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(14, 24, 11);
  e.strb(13, 14, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(loopA);
  e.bind(startB);
  e.movz(11, 0);
  e.bind(loopB);
  e.cmpReg(11, 22);
  e.bCond(Encoder::Ge, done);
  e.addReg(12, 20, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(14, 24, 21);
  e.addReg(14, 14, 11);
  e.strb(13, 14, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(loopB);
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 24);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// long oskel_utf8_length(AotString* s): the code-point count (every byte that
// is not a UTF-8 continuation byte starts one).
void emitUtf8Length(Encoder& e, Encoder::Label label) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label skip = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.ldrUoff(9, 0, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(10, 0);
  e.movz(11, 0);
  e.bind(loop);
  e.cmpReg(11, 9);
  e.bCond(Encoder::Ge, done);
  e.addReg(12, 0, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(14, 0xC0);
  e.andReg(15, 13, 14);
  e.cmpImm(15, 0x80);
  e.bCond(Encoder::Eq, skip);
  e.addImm(10, 10, 1);
  e.bind(skip);
  e.addImm(11, 11, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 10);
  e.ret();
}

// AotString* oskel_string_index(AotString* s, long i): the i-th code point as a
// fresh one-code-point string; a negative index counts back. Out of range fails
// with `arm64: a string index is out of range`.
std::size_t emitStringIndex(Encoder& e, Encoder::Label label, const Runtime& rt,
                            Encoder::Label utf8Length) {
  Encoder::Label noNeg = e.newLabel();
  Encoder::Label walkLoop = e.newLabel();
  Encoder::Label foundAt = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label len1 = e.newLabel();
  Encoder::Label len2 = e.newLabel();
  Encoder::Label len3 = e.newLabel();
  Encoder::Label lenDone = e.newLabel();
  Encoder::Label outOfRange = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(0, 19);
  e.bl(utf8Length);
  e.movReg(21, 0);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, noNeg);
  e.addReg(20, 20, 21);
  e.bind(noNeg);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 21);
  e.bCond(Encoder::Ge, outOfRange);
  e.movz(22, 0);
  e.movz(23, 0);
  e.bind(walkLoop);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, foundAt);
  e.addReg(9, 19, 22);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(11, 1);
  e.movz(12, 0x80);
  e.andReg(13, 10, 12);
  e.cbz(13, lenDone);
  e.movz(11, 2);
  e.movz(12, 0xE0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xC0);
  e.bCond(Encoder::Eq, lenDone);
  e.movz(11, 3);
  e.movz(12, 0xF0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xE0);
  e.bCond(Encoder::Eq, lenDone);
  e.movz(11, 4);
  e.bind(lenDone);
  e.addReg(22, 22, 11);
  e.addImm(23, 23, 1);
  e.b(walkLoop);
  e.bind(foundAt);
  e.addReg(9, 19, 22);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(11, 1);
  e.movz(12, 0x80);
  e.andReg(13, 10, 12);
  e.cbz(13, len1);
  e.movz(11, 2);
  e.movz(12, 0xE0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xC0);
  e.bCond(Encoder::Eq, len1);
  e.movz(11, 3);
  e.movz(12, 0xF0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xE0);
  e.bCond(Encoder::Eq, len2);
  e.movz(11, 4);
  e.b(len3);
  e.bind(len1);
  e.bind(len2);
  e.bind(len3);
  e.addImm(0, 11, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(24, 0);
  e.strUoff(11, 24, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(12, 0);
  e.bind(copyLoop);
  e.cmpReg(12, 11);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(13, 19, 22);
  e.addReg(13, 13, 12);
  e.ldrb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(15, 24, 12);
  e.strb(14, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(12, 12, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movReg(0, 24);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(outOfRange);
  emitFailCall(e, rt.fail, rt.strBoundsFail);
  return mallocCall;
}

// (nextAt, AotString*) oskel_string_step(AotString* s, long at): the one-code-
// point string that starts at byte `at`, plus the next byte offset; `-1` means
// the string is exhausted.
std::size_t emitStringStep(Encoder& e, Encoder::Label label) {
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label lenDone = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(20, 21);
  e.bCond(Encoder::Ge, done);
  e.addReg(9, 19, 20);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(11, 1);
  e.movz(12, 0x80);
  e.andReg(13, 10, 12);
  e.cbz(13, lenDone);
  e.movz(11, 2);
  e.movz(12, 0xE0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xC0);
  e.bCond(Encoder::Eq, lenDone);
  e.movz(11, 3);
  e.movz(12, 0xF0);
  e.andReg(13, 10, 12);
  e.cmpImm(13, 0xE0);
  e.bCond(Encoder::Eq, lenDone);
  e.movz(11, 4);
  e.bind(lenDone);
  e.addImm(0, 11, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  e.strUoff(11, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(12, 0);
  e.bind(copyLoop);
  e.cmpReg(12, 11);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(13, 19, 20);
  e.addReg(13, 13, 12);
  e.ldrb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(15, 22, 12);
  e.strb(14, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(12, 12, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.addReg(0, 20, 11);
  e.movReg(1, 22);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(done);
  e.movn(0, 0);
  e.movz(1, 0);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// long oskel_string_compare(AotString* a, AotString* b): -1, 0 or 1, the
// unsigned byte-wise lexicographic order the VM's `std::string::operator<`
// gives.
void emitStringCompare(Encoder& e, Encoder::Label label) {
  Encoder::Label minSet = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label differ = e.newLabel();
  Encoder::Label less = e.newLabel();
  Encoder::Label tail = e.newLabel();
  Encoder::Label greater = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.ldrUoff(9, 0, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.ldrUoff(10, 1, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movReg(11, 9);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Le, minSet);
  e.movReg(11, 10);
  e.bind(minSet);
  e.movz(12, 0);
  e.bind(loop);
  e.cmpReg(12, 11);
  e.bCond(Encoder::Ge, tail);
  e.addReg(13, 0, 12);
  e.ldrb(13, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(14, 1, 12);
  e.ldrb(14, 14, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpReg(13, 14);
  e.bCond(Encoder::Ne, differ);
  e.addImm(12, 12, 1);
  e.b(loop);
  e.bind(differ);
  e.cmpReg(13, 14);
  e.bCond(Encoder::Cc, less);
  e.movz(0, 1);
  e.b(done);
  e.bind(less);
  e.movn(0, 0);
  e.b(done);
  e.bind(tail);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Lt, less);
  e.bCond(Encoder::Gt, greater);
  e.movz(0, 0);
  e.b(done);
  e.bind(greater);
  e.movz(0, 1);
  e.bind(done);
  e.ret();
}
std::size_t emitPackRest(Encoder& e, Encoder::Label label) {
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);  // first extra
  e.movReg(20, 1);  // count
  e.lslImm(0, 20, 4);
  e.addImm(0, 0, static_cast<std::uint32_t>(kAotArrayHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(21, 0);  // header
  e.strUoff(20, 21, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.strUoff(20, 21, static_cast<std::uint32_t>(kAotArrayCapacityOffset));
  e.addImm(9, 21, static_cast<std::uint32_t>(kAotArrayHeaderSize));
  e.strUoff(9, 21, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(22, 0);
  e.bind(copyLoop);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, copyDone);
  e.lslImm(9, 22, 4);
  e.addReg(10, 19, 9);  // src = first + 16*i (the arm64 register file grows up)
  e.addImm(11, 21, static_cast<std::uint32_t>(kAotArrayHeaderSize));
  e.addReg(11, 11, 9);  // dst = items + 16*i
  e.ldrUoff(12, 10, 0);
  e.strUoff(12, 11, 0);
  e.ldrUoff(12, 10, 8);
  e.strUoff(12, 11, 8);
  e.addImm(22, 22, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 21);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

std::size_t emitWrite(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  const std::size_t call = e.blExternal();
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return call;
}

std::size_t emitExit(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  const std::size_t call = e.blExternal();
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return call;
}

void emitFail(Encoder& e, const Runtime& rt) {
  e.bind(rt.fail);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.movReg(2, 1);
  e.movReg(1, 0);
  e.movz(0, 2);  // stderr
  e.bl(rt.write);
  e.movz(0, 70);
  e.bl(rt.exit);
  e.ret();
}

// `void oskel_arity_fail(const char* msg, long len, long argc)`: writes the
// fixed prefix, then `, got ` and the count in decimal, and exits 70 -- the
// wording the x86-64 backend and the VM share.
void emitArityFail(Encoder& e, const Runtime& rt, const Message& got) {
  e.bind(rt.arityFail);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 32);  // the decimal buffer
  e.movReg(19, 0);       // msg
  e.movReg(20, 1);       // len
  e.movReg(21, 2);       // argc
  e.movz(0, 2);
  e.movReg(1, 19);
  e.movReg(2, 20);
  e.bl(rt.write);
  e.movz(0, 2);
  e.adr(1, got.label);
  e.movImm64(2, got.text.size());
  e.bl(rt.write);
  // The count, right to left, into [sp, sp + 16).
  e.addImm(9, 31, 0);
  e.addImm(10, 9, 16);
  e.movReg(11, 10);
  e.movReg(12, 21);
  Encoder::Label digits = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.cbnz(12, digits);
  e.subImm(11, 11, 1);
  e.movz(13, '0');
  e.strb(13, 11, 0);
  e.b(done);
  e.bind(digits);
  e.movz(14, 10);
  e.bind(loop);
  e.udiv(15, 12, 14);
  e.msub(16, 15, 14, 12);
  e.addImm(16, 16, '0');
  e.subImm(11, 11, 1);
  e.strb(16, 11, 0);
  e.movReg(12, 15);
  e.cbnz(12, loop);
  e.bind(done);
  e.subReg(2, 10, 11);
  e.movz(0, 2);
  e.movReg(1, 11);
  e.bl(rt.write);
  e.movz(0, 70);
  e.bl(rt.exit);
  e.ret();
}

void lowerBody(Encoder& e, const Bytecode& proto, const Plan& plan, const Frame& frame) {
  const std::uint32_t frameBytes = frame.frameBytes;
  const bool needsFrame = frameBytes > 0;
  const auto requireRuntime = [&]() -> const Runtime& {
    if (plan.rt == nullptr) {
      throw LoweringError("arm64: this opcode needs the program runtime");
    }
    return *plan.rt;
  };

  e.stpPre(29, 30, 31, -2);  // stp x29, x30, [sp, #-16]!
  e.addImm(29, 31, 0);       // mov x29, sp
  if (needsFrame) {
    e.stpPre(19, 20, 31, -2);           // stp x19, x20, [sp, #-16]!
    adjustStack(e, frameBytes, false);  // sub sp, sp, #frameBytes
    e.addImm(kRegFileBase, 31, 0);      // mov x19, sp
    if (frame.localsBytes > 0) {
      addConstant(e, 20, kRegFileBase, frame.fileBytes);  // x20 = x19 + fileBytes
      for (int i = 0; i < frame.localCount; ++i) {
        e.movImm64(10, kTagUnset);
        e.strUoff(10, 20, static_cast<std::uint32_t>(kSlotSize * i));
        e.movz(10, 0);
        e.strUoff(10, 20, static_cast<std::uint32_t>(kSlotSize * i + kSlotPayload));
      }
    }
    if (!frame.isRoot) {
      // The callee was entered with its `AotClosure*` in x2; `GETUPVAL`,
      // `SETUPVAL` and a nested `CLOSURE` read the captured cells through it.
      e.strUoff(2, kRegFileBase, frame.selfOffset);
    }
  }

  // A function receives its arguments in R0..R(n-1), exactly the layout the
  // compiler's prologue boxes into locals. `args` is in x0 and `argc` in x1;
  // the arity check runs before the copy, and only its failure path clobbers
  // x0, so the success path still holds the argument window.
  if (!frame.isRoot) {
    const Runtime& rt = requireRuntime();
    if (frame.arity == nullptr) {
      throw LoweringError("arm64: a function needs an arity message");
    }
    Encoder::Label arityOk = e.newLabel();
    const int fixedParams = proto.numParams - (proto.variadic ? 1 : 0);
    if (proto.variadic) {
      e.cmpImm(1, static_cast<std::uint32_t>(fixedParams));
      e.bCond(Encoder::Ge, arityOk);
    } else {
      e.cmpImm(1, static_cast<std::uint32_t>(proto.numParams));
      e.bCond(Encoder::Eq, arityOk);
    }
    emitArityFailCall(e, rt.arityFail, *frame.arity);
    e.bind(arityOk);
    for (int i = 0; i < fixedParams; ++i) {
      e.ldrUoff(9, 0, static_cast<std::uint32_t>(kSlotSize * i));
      e.ldrUoff(10, 0, static_cast<std::uint32_t>(kSlotSize * i + kSlotPayload));
      e.strUoff(9, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * i));
      e.strUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * i + kSlotPayload));
    }
    if (proto.variadic) {
      // Pack the extras into a fixed array bound to the last slot; the window
      // grows up, so the first extra sits above the fixed arguments.
      e.addImm(0, 0, static_cast<std::uint32_t>(kSlotSize * fixedParams));
      e.subImm(1, 1, static_cast<std::uint32_t>(fixedParams));
      e.bl(rt.packRest);
      e.strUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * fixedParams));
      e.strUoff(1, kRegFileBase,
                static_cast<std::uint32_t>(kSlotSize * fixedParams + kSlotPayload));
    }
  }

  const auto emitEpilogue = [&]() {
    if (needsFrame) {
      adjustStack(e, frameBytes, true);  // add sp, sp, #frameBytes
      e.ldpPost(19, 20, 31, 2);          // ldp x19, x20, [sp], #16
    }
    e.ldpPost(29, 30, 31, 2);  // ldp x29, x30, [sp], #16
    e.ret();
  };

  std::vector<Encoder::Label> labels(proto.code.size());
  const std::unordered_set<std::size_t> arm64Targets = jumpTargetIndices(proto);
  for (const std::size_t index : arm64Targets) {
    if (index < labels.size()) labels[index] = e.newLabel();
  }
  // A `GETTABLE R[a], R[b], <name>` whose result is consumed by `CALL R[a], n`
  // is a method call. Lowering the pair directly avoids a bound-method closure
  // for the common `s.method(...)` shape; a method read as a value is not
  // fused and keeps the normal member path.
  std::unordered_set<std::size_t> skipGet;
  std::unordered_map<std::size_t, std::pair<int, std::string>> callInfo;
  {
    const std::vector<int> fused = fusedMemberCalls(proto, arm64Targets);
    for (std::size_t i = 0; i < proto.code.size(); ++i) {
      if (fused[i] == 0 || proto.code[i].op != OpCode::GETTABLE) continue;
      const std::string name = proto.constants[static_cast<std::size_t>(-fused[i] - 1)].asStr();
      for (std::size_t j = i + 1; j < proto.code.size() && j <= i + 32; ++j) {
        if (fused[j] == fused[i] && proto.code[j].op == OpCode::CALL) {
          skipGet.insert(i);
          callInfo[j] = {proto.code[i].b, name};
          break;
        }
      }
    }
  }

  const auto targetOf = [&](int index) -> Encoder::Label {
    if (index < 0 || static_cast<std::size_t>(index) >= labels.size() ||
        labels[static_cast<std::size_t>(index)].id < 0) {
      throw LoweringError("arm64: jump target is not a lowered instruction");
    }
    return labels[static_cast<std::size_t>(index)];
  };

  for (std::size_t i = 0; i < proto.code.size(); ++i) {
    if (labels[i].id >= 0) e.bind(labels[i]);
    const Instruction& ins = proto.code[i];
    switch (ins.op) {
      case OpCode::LOADK: {
        const Value& value = proto.constants.at(static_cast<std::size_t>(ins.b));
        if (value.isStr()) {
          if (plan.stringLabels == nullptr || plan.blobs == nullptr) {
            throw LoweringError("arm64: string constants need a data section");
          }
          Encoder::Label& label = (*plan.stringLabels)[static_cast<std::size_t>(ins.b)];
          if (label.id < 0) label = addString(e, *plan.blobs, value.asStr());
          e.adr(0, label);
          e.movz(1, static_cast<std::uint16_t>(kTagStr));
          emitStore(e, ins.a, 1, 0);
          break;
        }
        std::uint64_t payload = 0;
        std::uint64_t tag = kTagNil;
        if (value.isNil()) {
          tag = kTagNil;
        } else if (value.isBool()) {
          tag = kTagBool;
          payload = value.asBool() ? 1 : 0;
        } else if (value.isInt()) {
          tag = kTagInt;
          payload = static_cast<std::uint64_t>(value.asInt());
        } else if (value.isDouble()) {
          tag = kTagDouble;
          const double number = value.asDouble();
          std::memcpy(&payload, &number, sizeof(payload));
        } else if (value.isFloat()) {
          tag = kTagFloat;
          const double number = static_cast<double>(value.asFloat());
          std::memcpy(&payload, &number, sizeof(payload));
        } else {
          throw LoweringError("arm64: LOADK of a non-scalar constant is not supported yet");
        }
        e.movImm64(0, payload);
        e.movz(1, static_cast<std::uint16_t>(tag));
        emitStore(e, ins.a, 1, 0);
        break;
      }
      case OpCode::MOVE:
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
        e.strUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        e.strUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        break;
      case OpCode::ADD:
      case OpCode::SUB:
      case OpCode::MUL:
      case OpCode::DIV:
      case OpCode::MOD:
      case OpCode::EQ:
      case OpCode::NEQ:
      case OpCode::LT:
      case OpCode::LTE:
      case OpCode::GT:
      case OpCode::GTE: {
        const Runtime& rt = requireRuntime();
        if (ins.op == OpCode::ADD) {
          // `a + b` concatenates two strings and adds two numbers; the tag
          // check runs before anything is written, so the numeric helper sees
          // the operands untouched.
          Encoder::Label numeric = e.newLabel();
          Encoder::Label done = e.newLabel();
          e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
          e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, numeric);
          e.cmpImm(2, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, numeric);
          e.bl(rt.concat);
          emitStore(e, ins.a, 0, 1);
          e.b(done);
          e.bind(numeric);
          e.bl(rt.add);
          emitStore(e, ins.a, 0, 1);
          e.bind(done);
          break;
        }
        Encoder::Label helper = rt.add;
        switch (ins.op) {
          case OpCode::ADD:
            helper = rt.add;
            break;
          case OpCode::SUB:
            helper = rt.sub;
            break;
          case OpCode::MUL:
            helper = rt.mul;
            break;
          case OpCode::DIV:
            helper = rt.div;
            break;
          case OpCode::MOD:
            helper = rt.mod;
            break;
          case OpCode::EQ:
            helper = rt.eq;
            break;
          case OpCode::NEQ:
            helper = rt.neq;
            break;
          case OpCode::LT:
            helper = rt.lt;
            break;
          case OpCode::LTE:
            helper = rt.lte;
            break;
          case OpCode::GT:
            helper = rt.gt;
            break;
          default:
            helper = rt.gte;
            break;
        }
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
        e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
        e.bl(helper);
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::UNOP: {
        const Runtime& rt = requireRuntime();
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        switch (static_cast<UnaryOp>(ins.c)) {
          case UnaryOp::Negate:
            e.bl(rt.neg);
            break;
          case UnaryOp::Not:
            e.bl(rt.notOp);
            break;
          case UnaryOp::BitNot:
            e.bl(rt.bnot);
            break;
          default:
            throw LoweringError("arm64: unknown unary operator");
        }
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::JMP:
        e.b(targetOf(ins.jump));
        break;
      case OpCode::JMP_IF_FALSE:
      case OpCode::JMP_IF_TRUE: {
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        Encoder::Label notBool = e.newLabel();
        Encoder::Label after = e.newLabel();
        const Encoder::Label target = targetOf(ins.jump);
        e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
        e.bCond(Encoder::Ne, notBool);
        if (ins.op == OpCode::JMP_IF_FALSE) {
          e.cbz(1, target);
        } else {
          e.cbnz(1, target);
        }
        e.b(after);
        e.bind(notBool);
        e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
        e.bCond(ins.op == OpCode::JMP_IF_FALSE ? Encoder::Eq : Encoder::Ne, target);
        e.bind(after);
        break;
      }
      case OpCode::GETGLOBAL: {
        const Runtime& rt = requireRuntime();
        if (plan.globals == nullptr) {
          throw LoweringError("arm64: GETGLOBAL needs the globals table");
        }
        const std::string& name = nameOf(proto, ins.b);
        const auto it = plan.globals->find(name);
        if (it == plan.globals->end()) {
          throw LoweringError("arm64: undefined variable '" + name + "'");
        }
        const int slot = it->second;
        e.ldrUoff(0, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot));
        Encoder::Label ok = e.newLabel();
        e.cmpImm(0, static_cast<std::uint32_t>(kTagUnset));
        e.bCond(Encoder::Ne, ok);
        emitFailCall(e, rt.fail, rt.undefinedVar);
        e.bind(ok);
        e.ldrUoff(1, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot + kSlotPayload));
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::SETGLOBAL: {
        requireRuntime();
        if (plan.globals == nullptr) {
          throw LoweringError("arm64: SETGLOBAL needs the globals table");
        }
        const std::string& name = nameOf(proto, ins.b);
        const auto it = plan.globals->find(name);
        if (it == plan.globals->end()) {
          throw LoweringError("arm64: undefined variable '" + name + "'");
        }
        const int slot = it->second;
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        e.strUoff(0, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot));
        e.strUoff(1, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot + kSlotPayload));
        break;
      }
      case OpCode::DECLLOCAL:
      case OpCode::SETLOCAL: {
        const bool captured = frame.capturedSlots.count(ins.b) != 0;
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        if (captured) {
          if (ins.op == OpCode::DECLLOCAL) {
            // A captured local lives in a 16-byte cell shared with its
            // closures; the slot holds the cell pointer.
            const Runtime& rt = requireRuntime();
            e.bl(rt.cellNew);
            e.strUoff(0, 20, static_cast<std::uint32_t>(kSlotSize * ins.b));
          } else {
            e.ldrUoff(9, 20, static_cast<std::uint32_t>(kSlotSize * ins.b));
            e.strUoff(0, 9, 0);
            e.strUoff(1, 9, 8);
          }
        } else {
          e.strUoff(0, 20, static_cast<std::uint32_t>(kSlotSize * ins.b));
          e.strUoff(1, 20, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        }
        break;
      }
      case OpCode::GETLOCAL: {
        const bool captured = frame.capturedSlots.count(ins.b) != 0;
        if (captured) {
          e.ldrUoff(9, 20, static_cast<std::uint32_t>(kSlotSize * ins.b));
          e.ldrUoff(0, 9, 0);
          e.ldrUoff(1, 9, 8);
        } else {
          e.ldrUoff(0, 20, static_cast<std::uint32_t>(kSlotSize * ins.b));
          e.ldrUoff(1, 20, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        }
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::CALL: {
        const Runtime& rt = requireRuntime();
        if (callInfo.count(i) != 0) {
          const auto& info = callInfo.at(i);
          const int recvReg = info.first;
          const std::string& name = info.second;
          const auto slot = [](int reg) { return static_cast<std::uint32_t>(kSlotSize * reg); };
          Encoder::Label unsupported = e.newLabel();
          Encoder::Label done = e.newLabel();
          e.ldrUoff(9, kRegFileBase, slot(recvReg));
          e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, unsupported);
          if (name == "contains" || name == "startsWith" || name == "endsWith" ||
              name == "indexOf") {
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagStr));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            emitFailCall(e, rt.fail, rt.methodArgType);
            e.bind(argOk);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            if (name == "contains") {
              e.bl(rt.strContains);
            } else if (name == "startsWith") {
              e.bl(rt.strStartsWith);
            } else if (name == "endsWith") {
              e.bl(rt.strEndsWith);
            } else {
              e.bl(rt.strIndexOf);
            }
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "repeat") {
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            emitFailCall(e, rt.fail, rt.methodArgType);
            e.bind(argOk);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            e.bl(rt.strRepeat);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "reversed") {
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.strReverse);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "trim" || name == "trimStart" || name == "trimEnd") {
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            const std::uint32_t side = name == "trim" ? 0u : (name == "trimStart" ? 1u : 2u);
            e.movz(1, side);
            e.bl(rt.strTrim);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "substr") {
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            emitFailCall(e, rt.fail, rt.methodArgType);
            e.bind(argOk);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            if (ins.b == 2) {
              e.ldrUoff(10, kRegFileBase, slot(ins.a + 2));
              e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
              Encoder::Label arg2Ok = e.newLabel();
              e.bCond(Encoder::Eq, arg2Ok);
              emitFailCall(e, rt.fail, rt.methodArgType);
              e.bind(arg2Ok);
              e.ldrUoff(3, kRegFileBase, slot(ins.a + 2) + kSlotPayload);
              e.movz(2, 1);
            } else {
              e.movz(2, 0);
              e.movz(3, 0);
            }
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.strSubstr);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else {
            e.b(unsupported);
          }
          e.bind(unsupported);
          emitFailCall(e, rt.fail, rt.methodUnsupported);
          e.bind(done);
          break;
        }
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        e.movImm64(2, static_cast<std::uint64_t>(ins.b));
        e.movImm64(3, static_cast<std::uint64_t>(kSlotSize * (ins.a + 1)));
        e.addReg(3, kRegFileBase, 3);
        e.bl(rt.call);
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::ARENA_MARK:
        e.movz(0, 0);
        e.movz(1, static_cast<std::uint16_t>(kTagInt));
        emitStore(e, ins.a, 1, 0);
        break;
      case OpCode::ARENA_RELEASE:
        break;
      case OpCode::CLOSURE: {
        const Runtime& rt = requireRuntime();
        if (frame.childLabels == nullptr || frame.children == nullptr) {
          throw LoweringError("arm64: CLOSURE has no child labels");
        }
        if (ins.b < 0 || static_cast<std::size_t>(ins.b) >= frame.childLabels->size()) {
          throw LoweringError("arm64: CLOSURE child index " + std::to_string(ins.b) +
                              " is out of range");
        }
        if (frame.displayLabels == nullptr) {
          throw LoweringError("arm64: CLOSURE has no display labels");
        }
        const Bytecode& child = *(*frame.children)[static_cast<std::size_t>(ins.b)];
        e.adr(0, (*frame.childLabels)[static_cast<std::size_t>(ins.b)]);
        e.movImm64(1, static_cast<std::uint64_t>(child.numParams));
        e.movImm64(2, static_cast<std::uint64_t>(child.upvalues.size()));
        e.adr(3, (*frame.displayLabels)[static_cast<std::size_t>(ins.b)]);
        e.bl(rt.closure);
        e.movReg(11, 0);  // the closure object; it survives the cell loads
        for (std::size_t u = 0; u < child.upvalues.size(); ++u) {
          const UpvalDesc& up = child.upvalues[u];
          if (up.inParentLocal) {
            e.ldrUoff(9, 20, static_cast<std::uint32_t>(kSlotSize * up.index));
          } else {
            if (frame.isRoot) {
              throw LoweringError("arm64: the root chunk cannot re-export an upvalue");
            }
            e.ldrUoff(9, kRegFileBase, frame.selfOffset);
            e.ldrUoff(9, 9, static_cast<std::uint32_t>(32 + 8 * up.index));
          }
          e.strUoff(9, 11, static_cast<std::uint32_t>(32 + 8 * u));
        }
        e.movz(1, static_cast<std::uint16_t>(kTagFunc));
        e.movReg(0, 11);
        emitStore(e, ins.a, 1, 0);
        break;
      }
      case OpCode::GETUPVAL: {
        if (frame.isRoot) throw LoweringError("arm64: the root chunk has no upvalues");
        e.ldrUoff(9, kRegFileBase, frame.selfOffset);
        e.ldrUoff(9, 9, static_cast<std::uint32_t>(32 + 8 * ins.b));
        e.ldrUoff(0, 9, 0);
        e.ldrUoff(1, 9, 8);
        emitStore(e, ins.a, 0, 1);
        break;
      }
      case OpCode::SETUPVAL: {
        if (frame.isRoot) throw LoweringError("arm64: the root chunk has no upvalues");
        e.ldrUoff(9, kRegFileBase, frame.selfOffset);
        e.ldrUoff(9, 9, static_cast<std::uint32_t>(32 + 8 * ins.b));
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        e.strUoff(0, 9, 0);
        e.strUoff(1, 9, 8);
        break;
      }
      case OpCode::RETURN:
        if (frame.isRoot) {
          e.movz(0, 0);
        } else {
          e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        }
        emitEpilogue();
        // An early `return` ends this path, not the body: the compiler puts the
        // code after it under a jump target (the other arm of an `if`), so the
        // loop keeps lowering. Only the final instruction ends the body.
        if (i + 1 == proto.code.size()) return;
        break;
      case OpCode::HALT:
        e.movz(0, 0);
        if (!frame.isRoot) e.movz(1, 0);
        emitEpilogue();
        if (i + 1 == proto.code.size()) return;
        break;
      case OpCode::NEWTABLE: {
        // R[a] = a fresh empty array (`c == 0`) or map (`c == 1`); `b` is only
        // a capacity hint.
        const Runtime& rt = requireRuntime();
        e.movImm64(0, static_cast<std::uint64_t>(ins.b));
        if (ins.c == 0) {
          e.bl(rt.arrayNew);
          e.movz(9, static_cast<std::uint16_t>(kTagArray));
        } else if (ins.c == 1) {
          e.bl(rt.mapNew);
          e.movz(9, static_cast<std::uint16_t>(kTagMap));
        } else {
          throw LoweringError("arm64: invalid table kind " + std::to_string(ins.c));
        }
        e.strUoff(9, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.strUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        break;
      }
      case OpCode::GETTABLE: {
        if (skipGet.count(i) != 0) break;
        // R[a] = R[b][R[c]] or R[b].<name>. An array takes an int index (a
        // negative one counts back) and `length`; a map takes a string key
        // (dynamic, or the constant member name) and `length`.
        const Runtime& rt = requireRuntime();
        const std::uint32_t dest = static_cast<std::uint32_t>(kSlotSize * ins.a);
        const std::uint32_t recv = static_cast<std::uint32_t>(kSlotSize * ins.b);
        Encoder::Label isArray = e.newLabel();
        Encoder::Label isMap = e.newLabel();
        Encoder::Label isStr = e.newLabel();
        Encoder::Label done = e.newLabel();
        Encoder::Label failIndex = e.newLabel();
        Encoder::Label failArrayType = e.newLabel();
        Encoder::Label failMapType = e.newLabel();
        Encoder::Label failMember = e.newLabel();
        Encoder::Label failStrIndexType = e.newLabel();
        e.ldrUoff(9, kRegFileBase, recv);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
        e.bCond(Encoder::Eq, isArray);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
        e.bCond(Encoder::Eq, isMap);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
        e.bCond(Encoder::Eq, isStr);
        e.b(failIndex);

        e.bind(isArray);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name != "length") {
            e.b(failMember);
          } else {
            e.ldrUoff(13, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotArrayLengthOffset));
            e.movz(16, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(13, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          }
        } else {
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
          e.bCond(Encoder::Ne, failArrayType);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.bl(rt.arrayGet);
          e.strUoff(0, kRegFileBase, dest);
          e.strUoff(1, kRegFileBase, dest + kSlotPayload);
          e.b(done);
        }

        e.bind(isMap);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name == "length") {
            e.ldrUoff(13, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotMapLengthOffset));
            e.movz(16, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(13, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else {
            const Encoder::Label nameLabel = addString(e, *plan.blobs, name);
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adr(1, nameLabel);
            e.bl(rt.mapGet);
            e.strUoff(0, kRegFileBase, dest);
            e.strUoff(1, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          }
        } else {
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.cmpImm(10, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, failMapType);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.bl(rt.mapGet);
          e.strUoff(0, kRegFileBase, dest);
          e.strUoff(1, kRegFileBase, dest + kSlotPayload);
          e.b(done);
        }

        e.bind(isStr);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name == "length") {
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.bl(rt.utf8Length);
            e.movz(9, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(9, kRegFileBase, dest);
            e.strUoff(0, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else if (name == "byteLength") {
            e.ldrUoff(9, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
            e.movz(16, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(9, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else {
            e.b(failMember);
          }
        } else {
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
          e.bCond(Encoder::Ne, failStrIndexType);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.bl(rt.stringIndex);
          e.movz(9, static_cast<std::uint16_t>(kTagStr));
          e.strUoff(9, kRegFileBase, dest);
          e.strUoff(0, kRegFileBase, dest + kSlotPayload);
          e.b(done);
        }

        e.bind(failIndex);
        emitFailCall(e, rt.fail, rt.indexFail);
        e.bind(failArrayType);
        emitFailCall(e, rt.fail, rt.indexTypeFail);
        e.bind(failMapType);
        emitFailCall(e, rt.fail, rt.mapKeyTypeFail);
        e.bind(failMember);
        emitFailCall(e, rt.fail, rt.memberFail);
        e.bind(failStrIndexType);
        emitFailCall(e, rt.fail, rt.strIndexTypeFail);
        e.bind(done);
        break;
      }
      case OpCode::SETTABLE: {
        // R[b][R[c]] = R[a] or R[b].<name> = R[a]: an array takes an int index
        // (a negative one counts back, `index == length` appends); a map takes
        // a string key (dynamic, or the constant member name).
        const Runtime& rt = requireRuntime();
        const std::uint32_t recv = static_cast<std::uint32_t>(kSlotSize * ins.b);
        Encoder::Label isArray = e.newLabel();
        Encoder::Label isMap = e.newLabel();
        Encoder::Label done = e.newLabel();
        Encoder::Label failIndex = e.newLabel();
        Encoder::Label failArrayType = e.newLabel();
        Encoder::Label failMapType = e.newLabel();
        Encoder::Label failMember = e.newLabel();
        e.ldrUoff(9, kRegFileBase, recv);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
        e.bCond(Encoder::Eq, isArray);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
        e.bCond(Encoder::Eq, isMap);
        e.b(failIndex);

        e.bind(isArray);
        if (ins.c < 0) {
          e.b(failMember);
        } else {
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
          e.bCond(Encoder::Ne, failArrayType);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
          e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
          e.bl(rt.arraySet);
          e.b(done);
        }

        e.bind(isMap);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name == "length") {
            e.b(failMember);
          } else {
            const Encoder::Label nameLabel = addString(e, *plan.blobs, name);
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adr(1, nameLabel);
            e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
            e.ldrUoff(3, kRegFileBase,
                      static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
            e.bl(rt.mapSet);
            e.b(done);
          }
        } else {
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.cmpImm(10, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, failMapType);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
          e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
          e.bl(rt.mapSet);
          e.b(done);
        }

        e.bind(failIndex);
        emitFailCall(e, rt.fail, rt.indexFail);
        e.bind(failArrayType);
        emitFailCall(e, rt.fail, rt.indexTypeFail);
        e.bind(failMapType);
        emitFailCall(e, rt.fail, rt.mapKeyTypeFail);
        e.bind(failMember);
        emitFailCall(e, rt.fail, rt.memberFail);
        e.bind(done);
        break;
      }
      case OpCode::ITER: {
        // R[a] = the next item (an array's value, a map's key), R[d] = the
        // paired value (a map's value, nil for an array), R[e] = the done flag,
        // R[c] = the cursor (nil on the first turn, an int afterwards).
        const Runtime& rt = requireRuntime();
        Encoder::Label iterArray = e.newLabel();
        Encoder::Label iterMap = e.newLabel();
        Encoder::Label iterStr = e.newLabel();
        Encoder::Label mapFirst = e.newLabel();
        Encoder::Label arrFirst = e.newLabel();
        Encoder::Label arrHaveCursor = e.newLabel();
        Encoder::Label mapHaveCursor = e.newLabel();
        Encoder::Label mapDone = e.newLabel();
        Encoder::Label strFirst = e.newLabel();
        Encoder::Label strHaveCursor = e.newLabel();
        Encoder::Label strDone = e.newLabel();
        Encoder::Label iterDone = e.newLabel();
        Encoder::Label iterEnd = e.newLabel();
        Encoder::Label failIter = e.newLabel();
        Encoder::Label failCursor = e.newLabel();
        Encoder::Label iterFinal = e.newLabel();
        const std::uint32_t iterable = static_cast<std::uint32_t>(kSlotSize * ins.b);
        const std::uint32_t cursor = static_cast<std::uint32_t>(kSlotSize * ins.c);
        const std::uint32_t item = static_cast<std::uint32_t>(kSlotSize * ins.a);
        const std::uint32_t doneReg = static_cast<std::uint32_t>(kSlotSize * ins.e);
        const std::uint32_t value = static_cast<std::uint32_t>(kSlotSize * ins.d);
        e.ldrUoff(9, kRegFileBase, iterable);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
        e.bCond(Encoder::Eq, iterArray);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
        e.bCond(Encoder::Eq, iterMap);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
        e.bCond(Encoder::Eq, iterStr);
        e.b(failIter);

        e.bind(iterArray);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
        e.ldrUoff(11, kRegFileBase, cursor);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagNil));
        e.bCond(Encoder::Eq, arrFirst);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Ne, failCursor);
        e.ldrUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.b(arrHaveCursor);
        e.bind(arrFirst);
        e.movz(12, 0);
        e.bind(arrHaveCursor);
        e.ldrUoff(13, 10, static_cast<std::uint32_t>(kAotArrayLengthOffset));
        e.cmpReg(12, 13);
        e.bCond(Encoder::Ge, iterDone);
        e.ldrUoff(14, 10, static_cast<std::uint32_t>(kAotArrayItemsOffset));
        e.lslImm(15, 12, 4);
        e.addReg(14, 14, 15);
        e.ldrUoff(16, 14, 0);
        e.ldrUoff(17, 14, 8);
        e.strUoff(16, kRegFileBase, item);
        e.strUoff(17, kRegFileBase, item + kSlotPayload);
        e.addImm(12, 12, 1);
        e.strUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.movz(11, static_cast<std::uint16_t>(kTagInt));
        e.strUoff(11, kRegFileBase, cursor);
        e.movz(16, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(16, kRegFileBase, doneReg);
        e.movz(16, 0);
        e.strUoff(16, kRegFileBase, doneReg + kSlotPayload);
        if (ins.d >= 0) {
          e.movz(16, static_cast<std::uint16_t>(kTagNil));
          e.strUoff(16, kRegFileBase, value);
          e.movz(16, 0);
          e.strUoff(16, kRegFileBase, value + kSlotPayload);
        }
        e.b(iterEnd);

        e.bind(iterMap);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
        e.ldrUoff(11, kRegFileBase, cursor);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagNil));
        e.bCond(Encoder::Eq, mapFirst);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Ne, failCursor);
        e.ldrUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.b(mapHaveCursor);
        e.bind(mapFirst);
        e.movz(12, 0);
        e.bind(mapHaveCursor);
        e.ldrUoff(13, 10, static_cast<std::uint32_t>(kAotMapLengthOffset));
        e.cmpReg(12, 13);
        e.bCond(Encoder::Ge, mapDone);
        e.movz(14, static_cast<std::uint16_t>(kAotMapEntrySize));
        e.mul(15, 12, 14);
        e.ldrUoff(16, 10, static_cast<std::uint32_t>(kAotMapEntriesOffset));
        e.addReg(16, 16, 15);
        e.ldrUoff(17, 16, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
        e.movz(9, static_cast<std::uint16_t>(kTagStr));
        e.strUoff(9, kRegFileBase, item);
        e.strUoff(17, kRegFileBase, item + kSlotPayload);
        if (ins.d >= 0) {
          e.ldrUoff(17, 16, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
          e.strUoff(17, kRegFileBase, value);
          e.ldrUoff(17, 16, static_cast<std::uint32_t>(kAotMapEntryValueOffset + 8));
          e.strUoff(17, kRegFileBase, value + kSlotPayload);
        }
        e.addImm(12, 12, 1);
        e.strUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.movz(9, static_cast<std::uint16_t>(kTagInt));
        e.strUoff(9, kRegFileBase, cursor);
        e.movz(9, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(9, kRegFileBase, doneReg);
        e.movz(9, 0);
        e.strUoff(9, kRegFileBase, doneReg + kSlotPayload);
        e.b(iterEnd);

        e.bind(mapDone);
        e.movz(9, static_cast<std::uint16_t>(kTagNil));
        e.strUoff(9, kRegFileBase, item);
        e.movz(9, 0);
        e.strUoff(9, kRegFileBase, item + kSlotPayload);
        e.movz(9, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(9, kRegFileBase, doneReg);
        e.movz(9, 1);
        e.strUoff(9, kRegFileBase, doneReg + kSlotPayload);
        if (ins.d >= 0) {
          e.movz(9, static_cast<std::uint16_t>(kTagNil));
          e.strUoff(9, kRegFileBase, value);
          e.movz(9, 0);
          e.strUoff(9, kRegFileBase, value + kSlotPayload);
        }
        e.b(iterEnd);

        e.bind(iterStr);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
        e.ldrUoff(11, kRegFileBase, cursor);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagNil));
        e.bCond(Encoder::Eq, strFirst);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Ne, failCursor);
        e.ldrUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.b(strHaveCursor);
        e.bind(strFirst);
        e.movz(12, 0);
        e.bind(strHaveCursor);
        e.movReg(0, 10);
        e.movReg(1, 12);
        e.bl(rt.stringStep);
        e.movn(9, 0);
        e.cmpReg(0, 9);
        e.bCond(Encoder::Eq, strDone);
        e.movz(9, static_cast<std::uint16_t>(kTagStr));
        e.strUoff(9, kRegFileBase, item);
        e.strUoff(1, kRegFileBase, item + kSlotPayload);
        e.strUoff(0, kRegFileBase, cursor + kSlotPayload);
        e.movz(9, static_cast<std::uint16_t>(kTagInt));
        e.strUoff(9, kRegFileBase, cursor);
        e.movz(9, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(9, kRegFileBase, doneReg);
        e.movz(9, 0);
        e.strUoff(9, kRegFileBase, doneReg + kSlotPayload);
        if (ins.d >= 0) {
          e.movz(9, static_cast<std::uint16_t>(kTagNil));
          e.strUoff(9, kRegFileBase, value);
          e.movz(9, 0);
          e.strUoff(9, kRegFileBase, value + kSlotPayload);
        }
        e.b(iterEnd);
        e.bind(strDone);
        e.movz(9, static_cast<std::uint16_t>(kTagNil));
        e.strUoff(9, kRegFileBase, item);
        e.movz(9, 0);
        e.strUoff(9, kRegFileBase, item + kSlotPayload);
        e.movz(9, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(9, kRegFileBase, doneReg);
        e.movz(9, 1);
        e.strUoff(9, kRegFileBase, doneReg + kSlotPayload);
        if (ins.d >= 0) {
          e.movz(9, static_cast<std::uint16_t>(kTagNil));
          e.strUoff(9, kRegFileBase, value);
          e.movz(9, 0);
          e.strUoff(9, kRegFileBase, value + kSlotPayload);
        }
        e.b(iterEnd);

        e.bind(iterDone);
        e.movz(16, static_cast<std::uint16_t>(kTagNil));
        e.strUoff(16, kRegFileBase, item);
        e.movz(16, 0);
        e.strUoff(16, kRegFileBase, item + kSlotPayload);
        e.movz(16, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(16, kRegFileBase, doneReg);
        e.movz(16, 1);
        e.strUoff(16, kRegFileBase, doneReg + kSlotPayload);
        e.b(iterEnd);

        e.bind(iterEnd);
        e.b(iterFinal);
        e.bind(failIter);
        emitFailCall(e, rt.fail, rt.iterFail);
        e.bind(failCursor);
        emitFailCall(e, rt.fail, rt.iterFail);
        e.bind(iterFinal);
        break;
      }
      default:
        throw LoweringError("arm64: opcode " + std::to_string(static_cast<int>(ins.op)) +
                            " is not lowered yet");
    }
  }
  e.movz(0, 0);
  if (!frame.isRoot) e.movz(1, 0);
  emitEpilogue();
}

// `AotClosure* oskel_closure(void* code, long arity, long upvalueCount)`: the
// header and the capture slots live in the host heap (`malloc`), because a
// closure may outlive the frame that built it. `display` stays nil until
// `str`/`repr` of a function lands.
std::size_t emitClosure(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);  // code
  e.movReg(20, 1);  // arity
  e.movReg(21, 2);  // upvalueCount
  e.movReg(23, 3);  // display
  e.lslImm(0, 2, 3);
  e.addImm(0, 0, 32);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  e.strUoff(19, 22, 0);
  e.strUoff(20, 22, 8);
  e.strUoff(21, 22, 16);
  e.strUoff(23, 22, 24);
  e.movz(9, 32);
  e.movz(10, 0);
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(loop);
  e.cmpReg(10, 21);
  e.bCond(Encoder::Ge, done);
  e.addReg(11, 22, 9);
  e.strUoff(31, 11, 0);
  e.addImm(9, 9, 8);
  e.addImm(10, 10, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 22);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// `AotValue* oskel_cell_new(AotValue v)`: a 16-byte heap cell for a captured
// local, shared with every closure that captures it.
std::size_t emitCellNew(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movz(0, 16);
  const std::size_t mallocCall = e.blExternal();
  e.strUoff(19, 0, 0);
  e.strUoff(20, 0, 8);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

void collectGlobalsWalk(const Bytecode& proto, GlobalPlan& plan) {
  const auto slotFor = [&](const std::string& name) {
    const auto it = plan.slot.find(name);
    if (it != plan.slot.end()) return it->second;
    const int slot = plan.count++;
    plan.slot[name] = slot;
    return slot;
  };
  for (const Instruction& ins : proto.code) {
    if (ins.op == OpCode::SETGLOBAL) slotFor(nameOf(proto, ins.b));
  }
  for (const Instruction& ins : proto.code) {
    if (ins.op != OpCode::GETGLOBAL) continue;
    const std::string& name = nameOf(proto, ins.b);
    if (name == "print")
      plan.printSlot = slotFor("print");
    else if (name == "str")
      plan.strSlot = slotFor("str");
    else if (name == "$str")
      plan.dollarStrSlot = slotFor("$str");
    else if (name == "$slice")
      plan.sliceSlot = slotFor("$slice");
  }
  for (const auto& child : proto.children) collectGlobalsWalk(*child, plan);
}

void checkGlobalsWalk(const Bytecode& proto, const GlobalPlan& plan) {
  for (const Instruction& ins : proto.code) {
    if (ins.op != OpCode::GETGLOBAL) continue;
    const std::string& name = nameOf(proto, ins.b);
    if (plan.slot.find(name) == plan.slot.end()) {
      throw LoweringError("arm64: undefined variable '" + name + "'");
    }
  }
  for (const auto& child : proto.children) checkGlobalsWalk(*child, plan);
}

GlobalPlan collectGlobals(const Bytecode& proto) {
  GlobalPlan plan;
  collectGlobalsWalk(proto, plan);
  checkGlobalsWalk(proto, plan);
  if (plan.count > kMaxFileRegisters + 1) {
    throw LoweringError("arm64: too many globals for the table");
  }
  return plan;
}

void emitMain(Encoder& e, const GlobalPlan& globals, Encoder::Label program, const Runtime& rt) {
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  // x22 is callee-saved: a C caller (the libSystem entry point) owns it, so
  // `main` restores it before it returns.
  e.stpPre(22, 23, 31, -2);
  std::uint32_t globalsFrame = 0;
  if (globals.count > 0) {
    const std::uint32_t globalsBytes = static_cast<std::uint32_t>(kSlotSize * globals.count);
    int closures = 0;
    if (globals.printSlot >= 0) ++closures;
    if (globals.strSlot >= 0) ++closures;
    if (globals.dollarStrSlot >= 0) ++closures;
    if (globals.sliceSlot >= 0) ++closures;
    globalsFrame = globalsBytes + 32 * static_cast<std::uint32_t>(closures);
    adjustStack(e, globalsFrame, false);  // the table and the builtin closures
    e.addImm(kGlobalsBase, 31, 0);        // mov x22, sp
    for (int i = 0; i < globals.count; ++i) {
      e.movImm64(10, kTagUnset);
      e.strUoff(10, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * i));
      e.movz(10, 0);
      e.strUoff(10, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * i + kSlotPayload));
    }
    int closureIndex = 0;
    const auto seed = [&](int slot, Encoder::Label body) {
      addConstant(e, 9, kGlobalsBase, globalsBytes + 32 * static_cast<std::uint32_t>(closureIndex));
      e.adr(10, body);
      e.strUoff(10, 9, 0);
      e.movz(10, 0);
      e.strUoff(10, 9, 8);
      e.strUoff(10, 9, 16);
      e.strUoff(10, 9, 24);
      e.movz(10, static_cast<std::uint16_t>(kTagFunc));
      e.strUoff(10, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot));
      e.strUoff(9, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * slot + kSlotPayload));
      ++closureIndex;
    };
    if (globals.printSlot >= 0) seed(globals.printSlot, rt.printBody);
    if (globals.strSlot >= 0) seed(globals.strSlot, rt.toStr);
    if (globals.dollarStrSlot >= 0) seed(globals.dollarStrSlot, rt.toStr);
    if (globals.sliceSlot >= 0) seed(globals.sliceSlot, rt.slice);
  }
  e.bl(program);
  e.movz(0, 0);
  if (globalsFrame != 0) adjustStack(e, globalsFrame, true);
  e.ldpPost(22, 23, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// Lowers a proto and, recursively, every function nested in it. A child's
// label is created before the parent body is lowered so a forward `CLOSURE`
// resolves; the child is emitted after the parent, which keeps the root body
// at the `program` label.
void lowerProto(Encoder& e, const Bytecode& proto, const Plan& plan, bool isRoot,
                const Message* arity) {
  std::vector<Encoder::Label> childLabels(proto.children.size());
  std::vector<const Bytecode*> children;
  children.reserve(proto.children.size());
  for (std::size_t i = 0; i < proto.children.size(); ++i) {
    childLabels[i] = e.newLabel();
    children.push_back(proto.children[i].get());
  }
  std::vector<Encoder::Label> displayLabels(proto.children.size());
  for (std::size_t i = 0; i < proto.children.size(); ++i) {
    displayLabels[i] = addString(e, *plan.blobs, "<fn " + proto.children[i]->name + ">");
  }
  const Frame frame = frameFor(proto, isRoot, &childLabels, &children, &displayLabels, arity);
  std::vector<Encoder::Label> stringLabels(proto.constants.size());
  Plan localPlan = plan;
  localPlan.stringLabels = &stringLabels;
  lowerBody(e, proto, localPlan, frame);
  for (std::size_t i = 0; i < proto.children.size(); ++i) {
    const Bytecode& child = *proto.children[i];
    const int childFixed = child.numParams - (child.variadic ? 1 : 0);
    const std::string expected = std::to_string(childFixed) +
                                 (childFixed == 1 ? " argument" : " arguments") +
                                 (child.variadic ? " or more" : "");
    const Message childArity = addMessage(e, *plan.blobs, child.name + "() expects " + expected);
    e.bind(childLabels[i]);
    lowerProto(e, child, plan, false, &childArity);
  }
}

}  // namespace

std::vector<std::uint8_t> lowerArm64Chunk(const Bytecode& proto) {
  Encoder e;
  std::vector<Blob> blobs;
  std::vector<Encoder::Label> stringLabels(proto.constants.size());
  Plan plan;
  plan.stringLabels = &stringLabels;
  plan.blobs = &blobs;
  const Frame frame = frameFor(proto, true, nullptr, nullptr, nullptr, nullptr);
  lowerBody(e, proto, plan, frame);
  emitBlobs(e, blobs);
  e.finalize();
  return e.code();
}

std::vector<std::uint8_t> lowerEmptyMain() {
  Bytecode proto;
  return lowerArm64Chunk(proto);
}

RuntimePrelude emitRuntimePrelude(const std::string& message) {
  Encoder e;
  const Encoder::Label writeHelper = e.newLabel();
  const Encoder::Label exitHelper = e.newLabel();
  const Encoder::Label messageLabel = e.newLabel();

  // long oskel_write(long fd, const void* ptr, unsigned long len)
  e.bind(writeHelper);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  const std::size_t writeCall = e.blExternal();
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  // void oskel_exit(long code)
  e.bind(exitHelper);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  const std::size_t exitCall = e.blExternal();
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  // int main(void)
  const std::size_t mainOffset = e.offset();
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.movz(0, 1);  // stdout
  e.adr(1, messageLabel);
  e.movImm64(2, message.size());
  e.bl(writeHelper);
  e.movz(0, 0);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(messageLabel);
  e.rawBytes(message);
  e.finalize();

  RuntimePrelude prelude;
  prelude.text = e.code();
  prelude.externals = {
      ExternalRef{writeCall, "write", true, RelocKind::Branch26},
      ExternalRef{exitCall, "exit", true, RelocKind::Branch26},
  };
  prelude.exports = {ExportedSymbol{"main", mainOffset}};
  return prelude;
}

Arm64Image lowerArm64Program(const Bytecode& proto) {
  const GlobalPlan globals = collectGlobals(proto);

  Encoder e;
  Runtime rt;
  rt.write = e.newLabel();
  rt.exit = e.newLabel();
  rt.fail = e.newLabel();
  rt.arityFail = e.newLabel();
  rt.call = e.newLabel();
  rt.closure = e.newLabel();
  rt.cellNew = e.newLabel();
  rt.add = e.newLabel();
  rt.sub = e.newLabel();
  rt.mul = e.newLabel();
  rt.div = e.newLabel();
  rt.mod = e.newLabel();
  rt.eq = e.newLabel();
  rt.neq = e.newLabel();
  rt.lt = e.newLabel();
  rt.lte = e.newLabel();
  rt.gt = e.newLabel();
  rt.gte = e.newLabel();
  rt.neg = e.newLabel();
  rt.notOp = e.newLabel();
  rt.bnot = e.newLabel();
  rt.printBody = e.newLabel();
  rt.toStr = e.newLabel();
  rt.slice = e.newLabel();

  std::vector<Blob> blobs;
  rt.notCallable = addMessage(e, blobs, "arm64: cannot call a value that is not a function");
  rt.badArith = addMessage(e, blobs, "arm64: unsupported operand types");
  rt.divZero = addMessage(e, blobs, "arm64: division by zero");
  rt.undefinedVar = addMessage(e, blobs, "arm64: undefined variable");
  rt.printBad = addMessage(e, blobs, "arm64: print cannot render this value yet");
  rt.toStrBad = addMessage(e, blobs, "arm64: str cannot convert this value yet");
  rt.sliceNotSliceable = addMessage(e, blobs, "arm64: cannot slice this value");
  rt.sliceStartInt = addMessage(e, blobs, "slice start must be an integer");
  rt.sliceEndInt = addMessage(e, blobs, "slice end must be an integer");
  rt.sliceStepInt = addMessage(e, blobs, "slice step must be an integer");
  rt.sliceStepZero = addMessage(e, blobs, "slice step must not be zero");
  rt.sliceArity = addMessage(e, blobs, "slice expects 4 arguments");
  rt.indexFail = addMessage(e, blobs, "arm64: cannot index this value yet");
  rt.memberFail = addMessage(e, blobs, "arm64: this member is not lowered yet");
  rt.boundsFail = addMessage(e, blobs, "arm64: an array index is out of range");
  rt.lenMember = addMessage(e, blobs, "length");
  rt.indexTypeFail = addMessage(e, blobs, "array index must be an integer");
  rt.iterFail = addMessage(e, blobs, "arm64: cannot iterate this value yet");
  rt.mapKeyTypeFail = addMessage(e, blobs, "map keys must be strings");
  rt.strBoundsFail = addMessage(e, blobs, "arm64: a string index is out of range");
  rt.strIndexTypeFail = addMessage(e, blobs, "string index must be an integer");
  rt.formatDouble = e.newLabel();
  rt.packRest = e.newLabel();
  rt.arrayNew = e.newLabel();
  rt.arrayGrow = e.newLabel();
  rt.arraySet = e.newLabel();
  rt.arrayGet = e.newLabel();
  rt.mapNew = e.newLabel();
  rt.mapGrow = e.newLabel();
  rt.mapGet = e.newLabel();
  rt.mapSet = e.newLabel();
  rt.strEq = e.newLabel();
  rt.concat = e.newLabel();
  rt.utf8Length = e.newLabel();
  rt.stringIndex = e.newLabel();
  rt.stringStep = e.newLabel();
  rt.stringCompare = e.newLabel();
  rt.strFind = e.newLabel();
  rt.strContains = e.newLabel();
  rt.strStartsWith = e.newLabel();
  rt.strEndsWith = e.newLabel();
  rt.strIndexOf = e.newLabel();
  rt.strRepeat = e.newLabel();
  rt.strReverse = e.newLabel();
  rt.strTrim = e.newLabel();
  rt.strSubstr = e.newLabel();
  rt.decodeCodePoint = e.newLabel();
  rt.isSpace = e.newLabel();
  const Message space = addMessage(e, blobs, " ");
  const Message newline = addMessage(e, blobs, "\n");
  const Message trueText = addMessage(e, blobs, "true");
  const Message falseText = addMessage(e, blobs, "false");
  const Message nilText = addMessage(e, blobs, "nil");
  const Message fnText = addMessage(e, blobs, "<fn>");

  const std::size_t writeCall = emitWrite(e, rt.write);
  const std::size_t exitCall = emitExit(e, rt.exit);
  emitFail(e, rt);
  const Message got = addMessage(e, blobs, ", got ");
  emitArityFail(e, rt, got);
  emitNumericBinary(e, rt.add, rt, rt.badArith, addOp, [](Encoder& e) { e.fadd(0, 0, 1); });
  emitNumericBinary(e, rt.sub, rt, rt.badArith, subOp, [](Encoder& e) { e.fsub(0, 0, 1); });
  emitNumericBinary(e, rt.mul, rt, rt.badArith, mulOp, [](Encoder& e) { e.fmul(0, 0, 1); });
  emitDiv(e, rt);
  const std::size_t fmodCall = emitMod(e, rt);
  emitEquality(e, rt.eq, rt, Encoder::Eq, 1);
  emitEquality(e, rt.neq, rt, Encoder::Ne, 0);
  emitCompare(e, rt.lt, rt, rt.badArith, Encoder::Lt);
  emitCompare(e, rt.lte, rt, rt.badArith, Encoder::Le);
  emitCompare(e, rt.gt, rt, rt.badArith, Encoder::Gt);
  emitCompare(e, rt.gte, rt, rt.badArith, Encoder::Ge);
  emitNeg(e, rt);
  emitNot(e, rt);
  emitBnot(e, rt);
  emitCall(e, rt);
  const Message fmtDouble = addMessage(e, blobs, std::string("%.*g\0", 5));
  const FormatCalls fmtCalls = emitFormatDouble(e, rt.formatDouble, fmtDouble);
  emitPrint(e, rt, space, newline, trueText, falseText, nilText, fnText);
  const Message strArity = addMessage(e, blobs, "str() expects 1 argument");
  const std::size_t toStrMalloc = emitToStr(e, rt, trueText, falseText, nilText, fnText, strArity);
  const std::vector<std::pair<std::uint32_t, Message>> sliceReceiverFails = {
      {static_cast<std::uint32_t>(kTagNil),
       addMessage(e, blobs, "cannot slice a value of type 'nil'")},
      {static_cast<std::uint32_t>(kTagBool),
       addMessage(e, blobs, "cannot slice a value of type 'bool'")},
      {static_cast<std::uint32_t>(kTagInt),
       addMessage(e, blobs, "cannot slice a value of type 'int'")},
      {static_cast<std::uint32_t>(kTagFloat),
       addMessage(e, blobs, "cannot slice a value of type 'float'")},
      {static_cast<std::uint32_t>(kTagDouble),
       addMessage(e, blobs, "cannot slice a value of type 'double'")},
      {static_cast<std::uint32_t>(kTagFunc),
       addMessage(e, blobs, "cannot slice a value of type 'function'")},
      {static_cast<std::uint32_t>(kTagMap),
       addMessage(e, blobs, "cannot slice a value of type 'map'")},
      {static_cast<std::uint32_t>(kTagRange),
       addMessage(e, blobs, "cannot slice a value of type 'range'")},
      {static_cast<std::uint32_t>(kTagError),
       addMessage(e, blobs, "cannot slice a value of type 'error'")},
      {static_cast<std::uint32_t>(kTagPtr),
       addMessage(e, blobs, "cannot slice a value of type 'ptr'")},
  };
  const std::size_t sliceMalloc =
      emitSlice(e, rt, rt.sliceNotSliceable, sliceReceiverFails, rt.sliceStartInt, rt.sliceEndInt,
                rt.sliceStepInt, rt.sliceStepZero, rt.sliceArity);
  const std::size_t closureMalloc = emitClosure(e, rt.closure);
  const std::size_t cellMalloc = emitCellNew(e, rt.cellNew);
  const std::size_t packMalloc = emitPackRest(e, rt.packRest);
  const std::size_t arrayNewMalloc = emitArrayNew(e, rt.arrayNew);
  const std::size_t arrayGrowMalloc = emitArrayGrow(e, rt.arrayGrow);
  emitArraySet(e, rt.arraySet, rt);
  emitArrayGet(e, rt.arrayGet, rt);
  emitStringEqual(e, rt.strEq);
  const std::size_t mapNewMalloc = emitMapNew(e, rt.mapNew);
  const std::size_t mapGrowMalloc = emitMapGrow(e, rt.mapGrow);
  emitMapGet(e, rt.mapGet, rt.strEq);
  emitMapSet(e, rt.mapSet, rt.strEq, rt.mapGrow);
  const std::size_t concatMalloc = emitConcat(e, rt.concat);
  emitUtf8Length(e, rt.utf8Length);
  const std::size_t stringIndexMalloc = emitStringIndex(e, rt.stringIndex, rt, rt.utf8Length);
  const std::size_t stringStepMalloc = emitStringStep(e, rt.stringStep);
  emitStringCompare(e, rt.stringCompare);
  rt.methodUnsupported = addMessage(e, blobs, "arm64: this method is not lowered yet");
  rt.methodArgType = addMessage(e, blobs, "string method argument must be a string");
  rt.repeatNegative = addMessage(e, blobs, "repeat count cannot be negative");
  rt.repeatLarge = addMessage(e, blobs, "repeat result is too large");
  emitStrFind(e, rt.strFind);
  emitStringContains(e, rt, rt.strContains);
  emitStringAffix(e, rt.strStartsWith, false);
  emitStringAffix(e, rt.strEndsWith, true);
  emitStringIndexOf(e, rt, rt.strIndexOf);
  const auto repeatMallocs = emitStringRepeat(e, rt, rt.strRepeat);
  const std::size_t reverseMalloc = emitStringReverse(e, rt.strReverse);
  emitDecodeCodePoint(e, rt.decodeCodePoint);
  emitIsSpace(e, rt.isSpace);
  const std::size_t trimMalloc = emitStringTrim(e, rt, rt.strTrim);
  const std::size_t substrMalloc = emitStringSubstr(e, rt, rt.strSubstr);

  const Encoder::Label program = e.newLabel();
  e.bind(program);
  Plan plan;
  plan.rt = &rt;
  plan.globals = &globals.slot;
  plan.blobs = &blobs;
  lowerProto(e, proto, plan, true, nullptr);

  const std::size_t mainOffset = e.offset();
  emitMain(e, globals, program, rt);

  emitBlobs(e, blobs);
  e.finalize();

  Arm64Image image;
  image.text = e.code();
  image.mainOffset = mainOffset;
  image.exports = {ExportedSymbol{"main", mainOffset}};
  image.externals = {
      ExternalRef{writeCall, "write", true, RelocKind::Branch26},
      ExternalRef{exitCall, "exit", true, RelocKind::Branch26},
      ExternalRef{closureMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{cellMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{fmodCall, "fmod", true, RelocKind::Branch26},
      ExternalRef{fmtCalls.snprintfCall, "snprintf", true, RelocKind::Branch26},
      ExternalRef{fmtCalls.strtodCall, "strtod", true, RelocKind::Branch26},
      ExternalRef{fmtCalls.strtofCall, "strtof", true, RelocKind::Branch26},
      ExternalRef{packMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{arrayNewMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{arrayGrowMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{mapNewMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{mapGrowMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{concatMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{stringIndexMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{stringStepMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{toStrMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{sliceMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{repeatMallocs.first, "malloc", true, RelocKind::Branch26},
      ExternalRef{repeatMallocs.second, "malloc", true, RelocKind::Branch26},
      ExternalRef{reverseMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{trimMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{substrMalloc, "malloc", true, RelocKind::Branch26},
  };
  return image;
}

}  // namespace arm64
