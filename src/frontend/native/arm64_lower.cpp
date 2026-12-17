#include "native/arm64_lower.h"

#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "native/arm64.h"
#include "native/lower.h"
#include "native/messages.h"
#include "native/value.h"
#include "unicode_case.h"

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

// One `extern "C"` parameter classified for AAPCS64. The integer and pointer
// parameters take x0..x7 in declaration order, the floating ones v0..v7, and
// whatever does not fit travels on the stack in the same order, at the bottom
// of the thunk's frame where the callee reads it.
struct ExternParam {
  std::string type;
  ffi::ParamClass cls = ffi::ParamClass::Int;
  int gpr = -1;
  int sse = -1;
  std::int64_t stackOffset = -1;
};

// One `extern "C"` declaration the program can marshal, with the global slot
// its name was assigned and the message its arity guard raises.
struct ExternThunk {
  std::string symbol;
  std::vector<ExternParam> params;
  ffi::ReturnClass returns = ffi::ReturnClass::Int;
  std::string returnType;
  Encoder::Label body;
  Message arity;
  int globalSlot = -1;
};

constexpr std::uint32_t kExternGprCount = 8;
constexpr std::uint32_t kExternSseCount = 8;
// The staging area an extern thunk fills before it loads the ABI registers: one
// 8-byte slot per integer register and one per SIMD register. Staging keeps a
// later argument's `malloc`/copy from clobbering a register already loaded.
constexpr std::uint32_t kExternStageBytes = 8 * (kExternGprCount + kExternSseCount);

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
  Encoder::Label lenBody;
  Encoder::Label typeBody;
  Encoder::Label ordBody;
  Encoder::Label chrBody;
  Encoder::Label typeNameOf;  // (tag, payload) -> AotString*
  Encoder::Label cstringBox;  // AotValue oskel_cstring_box(const char* text)
  Encoder::Label voidPtrBox;  // AotValue oskel_void_ptr_box(void* address)
  Encoder::Label repr;        // AotString* oskel_repr(long tag, long payload, long depth)
  Encoder::Label intStr;      // AotString* oskel_int_str(long value)
  Encoder::Label quoteStr;    // AotString* oskel_quote(AotString* text)
  Encoder::Label strFromBuf;  // AotString* oskel_str_from_buf(const char* bytes, long n)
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
  Encoder::Label strFindFrom;    // (hay, needle, start) -> x0 offset|-1
  Encoder::Label strSliceCopy;   // (text, start, end) -> AotString*
  Encoder::Label encodeCodePoint;  // (dest, code point) -> bytes written
  Encoder::Label strContains;    // (hay, needle) -> x0 tag, x1 bool
  Encoder::Label strStartsWith;
  Encoder::Label strEndsWith;
  Encoder::Label strIndexOf;
  Encoder::Label strRepeat;
  Encoder::Label strReverse;
  Encoder::Label strTrim;
  Encoder::Label strSubstr;
  Encoder::Label strChars;
  Encoder::Label strUpper;
  Encoder::Label strLower;
  Encoder::Label strReplace;
  Encoder::Label strReplaceFirst;
  Encoder::Label strPadStart;
  Encoder::Label strPadEnd;
  Encoder::Label strLines;
  Encoder::Label strSplit;
  Encoder::Label spaceString;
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
  Message repeatNegative;
  Message repeatLarge;
  Message strIndexTypeFail;
  Message upperArity;
  Message lowerArity;
  Message linesArity;
  Message splitArity;
  Message replaceArity;
  Message replaceFirstArity;
  Message padStartArity;
  Message padEndArity;
  Message replaceEmpty;
  Message replaceFirstEmpty;
  Message padStartFill;
  Message padEndFill;
  Message padStartLarge;
  Message padEndLarge;
  Message lenArity;
  Message typeArity;
  Message ordArity;
  Message chrArity;
  Message lenBadTypePrefix;
  Message ordTypePrefix;
  Message chrTypePrefix;
  Message typeTail;
  Message ordSingleChar;
  Message chrOutOfRange;
  Message chrSurrogate;
  Message msgExternType;
  Message msgOom;
};

struct Plan {
  const Runtime* rt = nullptr;
  const std::unordered_map<std::string, int>* globals = nullptr;
  std::vector<Encoder::Label>* stringLabels = nullptr;
  std::vector<Blob>* blobs = nullptr;
  std::vector<Arm64Function>* functions = nullptr;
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
  std::vector<ExternThunk> externs;
  int count = 0;
  int printSlot = -1;
  int strSlot = -1;
  int dollarStrSlot = -1;
  int sliceSlot = -1;
  int lenSlot = -1;
  int typeSlot = -1;
  int ordSlot = -1;
  int chrSlot = -1;
  std::map<std::string, int> mathSlots;
};

const std::string& nameOf(const Bytecode& proto, int index) {
  const Value& name = proto.constants.at(static_cast<std::size_t>(index));
  if (!name.isStr()) {
    throw LoweringError("arm64: global name is not a string constant");
  }
  return name.asStr();
}

// True when the chunk (or a child) mentions `text` as a string constant. The
// arm64 runtime uses it to emit a Unicode case table only for a program that
// can call `upper`/`lower`; a literal with the same text over-includes, which
// only costs bytes.
bool chunkMentions(const Bytecode& proto, const std::string& text) {
  for (const Value& constant : proto.constants) {
    if (constant.isStr() && constant.asStr() == text) return true;
  }
  for (const auto& child : proto.children) {
    if (chunkMentions(*child, text)) return true;
  }
  return false;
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

// A message whose label names an `AotString` blob: `emitTypeFail` concatenates
// the prefix as a value, so a raw `addMessage` blob would be read as a header.
Message addStringMessage(Encoder& e, std::vector<Blob>& blobs, std::string text) {
  Message message;
  message.text = std::move(text);
  message.label = addString(e, blobs, message.text);
  return message;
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
  e.movReg(2, 1);  // x2 = x1: the count the caller actually passed
  e.adr(0, message.label);
  e.movImm64(1, message.text.size());
  e.b(arityFail);
}

// A method's own arity failure: the prefix names the method and the expected
// count, and the shared body appends `, got N`.
void emitMethodArityFail(Encoder& e, const Runtime& rt, int argc, const Message& message) {
  e.movImm64(2, static_cast<std::uint64_t>(argc));
  e.adr(0, message.label);
  e.movImm64(1, message.text.size());
  e.b(rt.arityFail);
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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagPtr));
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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagPtr));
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
  e.cmpImm(2, static_cast<std::uint32_t>(kTagPtr));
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
               const Message& fnText, const Message& ptrText) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label noSpace = e.newLabel();
  Encoder::Label printStr = e.newLabel();
  Encoder::Label printInt = e.newLabel();
  Encoder::Label printBool = e.newLabel();
  Encoder::Label printNil = e.newLabel();
  Encoder::Label printFunc = e.newLabel();
  Encoder::Label printFuncPlain = e.newLabel();
  Encoder::Label printPtr = e.newLabel();
  Encoder::Label printPlainPtr = e.newLabel();
  Encoder::Label printContainer = e.newLabel();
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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Eq, printPtr);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, printContainer);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, printContainer);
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

  // A `cstring` handle renders its text; any other handle is the opaque `<ptr>`
  // literal, exactly as the hosted engine prints one.
  e.bind(printPtr);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, printPlainPtr);
  e.ldrUoff(2, 1, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.subImm(2, 2, 1);  // the terminator is not part of the text
  e.ldrUoff(1, 1, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);
  e.bind(printPlainPtr);
  e.movz(0, 1);
  e.adr(1, ptrText.label);
  e.movImm64(2, ptrText.text.size());
  e.bl(rt.write);
  e.b(next);

  // An array or a map renders through `oskel_repr`, which answers the whole
  // text as one `AotString`.
  e.bind(printContainer);
  e.movz(2, 0);
  e.bl(rt.repr);
  e.movReg(9, 0);
  e.ldrUoff(2, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(1, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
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
                      const Message& ptrText, const Message& arity) {
  Encoder::Label isStr = e.newLabel();
  Encoder::Label isInt = e.newLabel();
  Encoder::Label isFloat = e.newLabel();
  Encoder::Label isBool = e.newLabel();
  Encoder::Label boolFalse = e.newLabel();
  Encoder::Label isNil = e.newLabel();
  Encoder::Label isFunc = e.newLabel();
  Encoder::Label funcPlain = e.newLabel();
  Encoder::Label isPtr = e.newLabel();
  Encoder::Label plainPtr = e.newLabel();
  Encoder::Label isContainer = e.newLabel();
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
  e.cmpImm(20, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Eq, isPtr);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, isContainer);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, isContainer);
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

  // A `cstring` handle answers its text; every other handle is `<ptr>`.
  e.bind(isPtr);
  e.ldrUoff(9, 21, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, plainPtr);
  e.ldrUoff(1, 21, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.ldrUoff(2, 21, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.subImm(2, 2, 1);  // the terminator is not part of the text
  e.b(build);
  e.bind(plainPtr);
  e.adr(1, ptrText.label);
  e.movImm64(2, ptrText.text.size());
  e.b(build);

  // A container is already rendered as one `AotString`, so it is shared.
  e.bind(isContainer);
  e.movReg(0, 20);
  e.movReg(1, 21);
  e.movz(2, 0);
  e.bl(rt.repr);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);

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
// The type-name table `type()` answers and the `len()` failure quotes: one
// interned string per tag, plus the map branch that reports a class name.
struct TypeNames {
  std::vector<std::pair<std::uint64_t, Encoder::Label>> table;  // tag -> AotString*
  Encoder::Label mapName;
  Encoder::Label unknownName;
  // A pointer handle reports `cstring` when it owns text and `ptr` otherwise,
  // exactly like the hosted engine.
  Encoder::Label cstringName;
  Encoder::Label ptrName;
};

// `AotString* oskel_type_name(long tag, long payload)`. The payload is needed
// only for a map, whose class identity is the name a class instance reports.
void emitTypeNameOf(Encoder& e, Encoder::Label label, const TypeNames& names) {
  e.bind(label);
  Encoder::Label mapPath = e.newLabel();
  Encoder::Label ptrPath = e.newLabel();
  e.cmpImm(0, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, mapPath);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Eq, ptrPath);
  for (const auto& entry : names.table) {
    Encoder::Label next = e.newLabel();
    e.cmpImm(0, static_cast<std::uint32_t>(entry.first));
    e.bCond(Encoder::Ne, next);
    e.adr(0, entry.second);
    e.ret();
    e.bind(next);
  }
  e.adr(0, names.unknownName);
  e.ret();
  e.bind(mapPath);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(offsetof(AotMap, className)));
  Encoder::Label plain = e.newLabel();
  e.cbz(9, plain);
  e.movReg(0, 9);
  e.ret();
  e.bind(plain);
  e.adr(0, names.mapName);
  e.ret();
  e.bind(ptrPath);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotPtrKindOffset));
  Encoder::Label plainPtr = e.newLabel();
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, plainPtr);
  e.adr(0, names.cstringName);
  e.ret();
  e.bind(plainPtr);
  e.adr(0, names.ptrName);
  e.ret();
}

// The prologue every builtin body shares: x19..x28 and the frame are the
// caller's, so a body that calls a helper must save them.
void emitBuiltinPrologue(Encoder& e) {
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.subImm(31, 31, 32);
}

void emitBuiltinEpilogue(Encoder& e) {
  e.addImm(31, 31, 32);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// `"<prefix>" + type name + "'"`: the tail every argument failure carries, so
// the image words it the way the VM's `wantString`/`wantInt` do. The prefix and
// `rt.typeTail` must name `AotString` blobs (`addStringMessage`), because both
// travel through `concat` as values.
void emitTypeFail(Encoder& e, const Runtime& rt, int tagReg, int payloadReg,
                  const Message& prefix) {
  e.movReg(0, tagReg);
  e.movReg(1, payloadReg);
  e.bl(rt.typeNameOf);
  e.movReg(23, 0);
  e.adr(1, prefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 23);
  e.bl(rt.concat);
  // Append the closing quote to the concatenation already in x0/x1: the tail is
  // the second operand, not the first.
  e.adr(3, rt.typeTail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.b(rt.fail);
}

// `type(value)`: the type-name table above, with the map branch for a class.
void emitTypeBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(0, 19, 0);
  e.ldrUoff(1, 19, 8);
  e.bl(rt.typeNameOf);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `len(value)`: code points for a string, the item count for an array, the
// field count for a map. A range is not counted yet; any other receiver fails
// with the VM's sentence, assembled from the type-name table.
void emitLenBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label strPath = e.newLabel();
  Encoder::Label arrayPath = e.newLabel();
  Encoder::Label mapPath = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);  // tag
  e.ldrUoff(21, 19, 8);  // payload
  e.cmpImm(20, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strPath);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, arrayPath);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, mapPath);
  e.b(failType);

  e.bind(strPath);
  e.movReg(0, 21);
  e.bl(rt.utf8Length);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);

  e.bind(arrayPath);
  e.ldrUoff(1, 21, static_cast<std::uint32_t>(offsetof(AotArray, length)));
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);

  e.bind(mapPath);
  e.ldrUoff(1, 21, static_cast<std::uint32_t>(offsetof(AotMap, length)));
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);

  e.bind(finish);
  emitBuiltinEpilogue(e);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);

  e.bind(failType);
  emitTypeFail(e, rt, 20, 21, rt.lenBadTypePrefix);
}

// `ord(s)`: the code point of a one-character string.
void emitOrdBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                    const Message& single) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failSingle = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, failType);
  e.movReg(0, 20);
  e.bl(rt.utf8Length);
  e.cmpImm(0, 1);
  e.bCond(Encoder::Ne, failSingle);
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.bl(rt.decodeCodePoint);  // x0 = code point, x1 = bytes
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, rt.ordTypePrefix);
  e.bind(failSingle);
  emitFailCall(e, rt.fail, single);
}

// `chr(n)`: a one-character string for a Unicode scalar value. The surrogate
// range is rejected so `chr` and a `\uXXXX` escape agree on validity.
std::size_t emitChrBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                           const Message& arity, const Message& outOfRange,
                           const Message& surrogate) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label failSurrogate = e.newLabel();
  Encoder::Label notSurrogate = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.movz(9, 0);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, failRange);
  e.movImm64(9, 0x10FFFF);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Gt, failRange);
  e.movImm64(9, 0xD800);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, notSurrogate);
  e.movImm64(9, 0xDFFF);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Le, failSurrogate);
  e.bind(notSurrogate);
  e.movImm64(0, static_cast<std::uint64_t>(kAotStringHeaderSize) + 4);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(21, 0);
  e.addImm(0, 21, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movReg(1, 20);
  e.bl(rt.encodeCodePoint);
  e.strUoff(0, 21, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 21);
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, rt.chrTypePrefix);
  e.bind(failRange);
  emitFailCall(e, rt.fail, outOfRange);
  e.bind(failSurrogate);
  emitFailCall(e, rt.fail, surrogate);
  return mallocCall;
}

std::size_t emitStringSubstr(Encoder& e, Encoder::Label label) {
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

// x0 = receiver -> (x0 tag, x1 payload = AotArray*). One string per code point.
std::size_t emitStringChars(Encoder& e, const Runtime& rt, Encoder::Label label) {
  std::size_t mallocCall = 0;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, 0);  // len
  e.addImm(21, 19, static_cast<std::uint32_t>(kAotStringDataOffset));
  // count code points
  e.movz(22, 0);
  e.movz(9, 0);
  Encoder::Label w1 = e.newLabel();
  Encoder::Label w1d = e.newLabel();
  e.bind(w1);
  e.cmpReg(9, 20);
  e.bCond(Encoder::Ge, w1d);
  e.addReg(10, 21, 9);
  e.ldrb(11, 10, 0);
  e.movz(12, 0xC0);
  e.andReg(11, 11, 12);
  e.cmpImm(11, 0x80);
  Encoder::Label cont = e.newLabel();
  e.bCond(Encoder::Eq, cont);
  e.addImm(22, 22, 1);
  e.bind(cont);
  e.addImm(9, 9, 1);
  e.b(w1);
  e.bind(w1d);
  e.movReg(0, 22);
  e.bl(rt.arrayNew);
  e.movReg(23, 0);  // array
  e.movz(24, 0);    // i
  e.movz(25, 0);    // k
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(loop);
  e.cmpReg(24, 20);
  e.bCond(Encoder::Ge, done);
  e.addReg(10, 21, 24);
  e.ldrb(11, 10, 0);
  Encoder::Label s1 = e.newLabel();
  Encoder::Label s2 = e.newLabel();
  Encoder::Label s3 = e.newLabel();
  Encoder::Label s4 = e.newLabel();
  e.cmpImm(11, 0x80);
  e.bCond(Encoder::Cc, s1);
  e.movz(12, 0xE0);
  e.andReg(13, 11, 12);
  e.cmpImm(13, 0xC0);
  e.bCond(Encoder::Eq, s2);
  e.movz(12, 0xF0);
  e.andReg(13, 11, 12);
  e.cmpImm(13, 0xE0);
  e.bCond(Encoder::Eq, s3);
  e.movz(26, 4);
  e.b(s4);
  e.bind(s1);
  e.movz(26, 1);
  e.b(s4);
  e.bind(s2);
  e.movz(26, 2);
  e.b(s4);
  e.bind(s3);
  e.movz(26, 3);
  e.bind(s4);
  e.addImm(0, 26, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocCall = e.blExternal();
  e.movReg(27, 0);  // str
  e.strUoff(26, 27, 0);
  e.addImm(28, 27, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(10, 21, 24);
  e.movz(9, 0);
  Encoder::Label cl = e.newLabel();
  Encoder::Label cld = e.newLabel();
  e.bind(cl);
  e.cmpReg(9, 26);
  e.bCond(Encoder::Ge, cld);
  e.addReg(11, 10, 9);
  e.ldrb(12, 11, 0);
  e.addReg(11, 28, 9);
  e.strb(12, 11, 0);
  e.addImm(9, 9, 1);
  e.b(cl);
  e.bind(cld);
  e.movReg(0, 23);
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 27);
  e.bl(rt.arraySet);
  e.addImm(25, 25, 1);
  e.addReg(24, 24, 26);
  e.b(loop);
  e.bind(done);
  e.strUoff(25, 23, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 23);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = dest, x1 = code point -> x0 = bytes written (1..4).
void emitEncodeCodePoint(Encoder& e, Encoder::Label label) {
  Encoder::Label two = e.newLabel();
  Encoder::Label three = e.newLabel();
  Encoder::Label four = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.cmpImm(1, 0x80);
  e.bCond(Encoder::Cs, two);
  e.strb(1, 0, 0);
  e.movz(0, 1);
  e.b(done);
  e.bind(two);
  e.cmpImm(1, 0x800);
  e.bCond(Encoder::Cs, three);
  e.lsrImm(9, 1, 6);
  e.movz(10, 0xC0);
  e.orrReg(9, 9, 10);
  e.strb(9, 0, 0);
  e.movz(10, 0x3F);
  e.andReg(10, 1, 10);
  e.movz(11, 0x80);
  e.orrReg(10, 10, 11);
  e.strb(10, 0, 1);
  e.movz(0, 2);
  e.b(done);
  e.bind(three);
  e.movImm64(9, 0x10000);
  e.cmpReg(1, 9);
  e.bCond(Encoder::Cs, four);
  e.lsrImm(9, 1, 12);
  e.movz(10, 0xE0);
  e.orrReg(9, 9, 10);
  e.strb(9, 0, 0);
  e.lsrImm(9, 1, 6);
  e.movz(10, 0x3F);
  e.andReg(9, 9, 10);
  e.movz(11, 0x80);
  e.orrReg(9, 9, 11);
  e.strb(9, 0, 1);
  e.andReg(10, 1, 10);
  e.orrReg(10, 10, 11);
  e.strb(10, 0, 2);
  e.movz(0, 3);
  e.b(done);
  e.bind(four);
  e.lsrImm(9, 1, 18);
  e.movz(10, 0xF0);
  e.orrReg(9, 9, 10);
  e.strb(9, 0, 0);
  e.lsrImm(9, 1, 12);
  e.movz(10, 0x3F);
  e.andReg(9, 9, 10);
  e.movz(11, 0x80);
  e.orrReg(9, 9, 11);
  e.strb(9, 0, 1);
  e.lsrImm(9, 1, 6);
  e.andReg(9, 9, 10);
  e.orrReg(9, 9, 11);
  e.strb(9, 0, 2);
  e.andReg(10, 1, 10);
  e.orrReg(10, 10, 11);
  e.strb(10, 0, 3);
  e.movz(0, 4);
  e.bind(done);
  e.ret();
}

// x0 = hay, x1 = needle, x2 = start -> x0 = byte offset of the first match at
// or after `start`, or -1. Byte-wise, like the VM's `std::string::find`.
void emitStrFindFrom(Encoder& e, Encoder::Label label) {
  Encoder::Label notFound = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label cmpLoop = e.newLabel();
  Encoder::Label mismatch = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);       // start
  e.ldrUoff(22, 19, 0);  // hayLen
  e.ldrUoff(23, 20, 0);  // needleLen
  e.cmpReg(23, 22);
  e.bCond(Encoder::Gt, notFound);
  e.subReg(24, 22, 23);  // limit
  e.movReg(9, 21);       // i
  e.bind(loop);
  e.cmpReg(9, 24);
  e.bCond(Encoder::Gt, notFound);
  e.movz(10, 0);  // j
  e.bind(cmpLoop);
  e.cmpReg(10, 23);
  e.bCond(Encoder::Ge, found);
  e.addReg(11, 19, 9);
  e.addReg(11, 11, 10);
  e.ldrb(12, 11, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(13, 20, 10);
  e.ldrb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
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
}

// x0 = hay, x1 = needle -> x0 = first match offset, or -1.
void emitStrFind(Encoder& e, Encoder::Label label, Encoder::Label findFrom) {
  e.bind(label);
  e.movz(2, 0);
  e.b(findFrom);
}

// x0 = text, x1 = start, x2 = end -> x0 = a fresh AotString* holding
// `[start, end)` of `text`. Byte copy; the caller guarantees the bounds.
std::size_t emitStringSliceCopy(Encoder& e, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);  // text
  e.movReg(20, 1);  // start
  e.movReg(21, 2);  // end
  e.subReg(22, 21, 20);
  e.addImm(0, 22, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(23, 0);
  e.strUoff(22, 23, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(24, 0);
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(loop);
  e.cmpReg(24, 22);
  e.bCond(Encoder::Ge, done);
  e.addReg(9, 19, 20);
  e.addReg(9, 9, 24);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(9, 23, 24);
  e.strb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(24, 24, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 23);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// A 24-byte `{first, last, delta}` table for `emitStringCase`, little-endian and
// sorted by `first` like `kUnicodeUpperRuns`.
Encoder::Label addCaseTable(Encoder& e, std::vector<Blob>& blobs, const UnicodeCaseRun* runs,
                            std::size_t count) {
  Blob blob;
  blob.label = e.newLabel();
  blob.bytes.reserve(count * 24);
  for (std::size_t i = 0; i < count; ++i) {
    const auto append = [&blob](std::uint64_t value) {
      for (int b = 0; b < 8; ++b) {
        blob.bytes.push_back(static_cast<char>((value >> (8 * b)) & 0xFFu));
      }
    };
    append(runs[i].first);
    append(runs[i].last);
    append(static_cast<std::uint64_t>(static_cast<std::int64_t>(runs[i].delta)));
  }
  const Encoder::Label label = blob.label;
  blobs.push_back(std::move(blob));
  return label;
}

// x0 = receiver -> (x0 tag, x1 payload). Simple Unicode case mapping over code
// points, through the run table at `runs` (the same data the VM uses).
std::size_t emitStringCase(Encoder& e, const Runtime& rt, Encoder::Label label, Encoder::Label runs,
                           std::size_t runCount) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                        // receiver
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // len
  e.addImm(21, 19, static_cast<std::uint32_t>(kAotStringDataOffset));     // data
  e.adr(24, runs);
  e.movImm64(25, runCount);
  // `cp` (x27) through the run table, in place. Uses 9..15 as scratch.
  const auto mapCodePoint = [&]() {
    Encoder::Label loop = e.newLabel();
    Encoder::Label left = e.newLabel();
    Encoder::Label found = e.newLabel();
    Encoder::Label done = e.newLabel();
    e.movz(9, 0);         // low
    e.subImm(10, 25, 1);  // high
    e.bind(loop);
    e.cmpReg(9, 10);
    e.bCond(Encoder::Gt, done);
    e.addReg(11, 9, 10);
    e.lsrImm(11, 11, 1);  // mid
    e.lslImm(12, 11, 1);
    e.addReg(12, 12, 11);
    e.lslImm(12, 12, 3);   // mid * 24
    e.addReg(12, 24, 12);  // entry
    e.ldrUoff(13, 12, 0);
    e.cmpReg(27, 13);
    e.bCond(Encoder::Lt, left);
    e.ldrUoff(14, 12, 8);
    e.cmpReg(27, 14);
    e.bCond(Encoder::Le, found);
    e.addImm(9, 11, 1);
    e.b(loop);
    e.bind(left);
    e.subImm(10, 11, 1);
    e.b(loop);
    e.bind(found);
    e.ldrUoff(15, 12, 16);
    e.addReg(27, 27, 15);
    e.bind(done);
  };
  const auto encodedLength = [&](int resultReg) {
    Encoder::Label two = e.newLabel();
    Encoder::Label three = e.newLabel();
    Encoder::Label four = e.newLabel();
    Encoder::Label done = e.newLabel();
    e.cmpImm(27, 0x80);
    e.bCond(Encoder::Cs, two);
    e.movz(resultReg, 1);
    e.b(done);
    e.bind(two);
    e.cmpImm(27, 0x800);
    e.bCond(Encoder::Cs, three);
    e.movz(resultReg, 2);
    e.b(done);
    e.bind(three);
    e.movImm64(9, 0x10000);
    e.cmpReg(27, 9);
    e.bCond(Encoder::Cs, four);
    e.movz(resultReg, 3);
    e.b(done);
    e.bind(four);
    e.movz(resultReg, 4);
    e.bind(done);
  };
  // Pass 1: the output byte length.
  e.movz(22, 0);  // total
  e.movz(23, 0);  // pos
  Encoder::Label measure = e.newLabel();
  Encoder::Label allocate = e.newLabel();
  e.bind(measure);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, allocate);
  e.addReg(0, 21, 23);
  e.bl(rt.decodeCodePoint);
  e.movReg(27, 0);
  e.movReg(28, 1);
  mapCodePoint();
  encodedLength(9);
  e.addReg(22, 22, 9);
  e.addReg(23, 23, 28);
  e.b(measure);
  e.bind(allocate);
  e.addImm(0, 22, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(26, 0);
  e.strUoff(22, 26, static_cast<std::uint32_t>(kAotStringLengthOffset));
  // Pass 2: write the mapped code points.
  e.movz(23, 0);  // pos
  e.movz(22, 0);  // dst
  Encoder::Label write = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(write);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, done);
  e.addReg(0, 21, 23);
  e.bl(rt.decodeCodePoint);
  e.movReg(27, 0);
  e.movReg(28, 1);
  mapCodePoint();
  e.addReg(9, 26, 22);
  e.addImm(9, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movReg(0, 9);
  e.movReg(1, 27);
  e.bl(rt.encodeCodePoint);
  e.addReg(22, 22, 0);
  e.addReg(23, 23, 28);
  e.b(write);
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 26);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = text, x1 = from, x2 = to -> (x0 tag, x1 payload). `first` selects
// `replaceFirst`; an empty search text fails with `empty`.
std::size_t emitStringReplace(Encoder& e, const Runtime& rt, Encoder::Label label,
                              const Message& empty, bool first) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                        // text
  e.movReg(20, 1);                                                        // from
  e.movReg(21, 2);                                                        // to
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // textLen
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));  // fromLen
  e.ldrUoff(24, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));  // toLen
  Encoder::Label notEmpty = e.newLabel();
  e.cbnz(23, notEmpty);
  emitFailCall(e, rt.fail, empty);
  e.bind(notEmpty);
  // Count the matches; `replace` advances past each replacement, which is the
  // VM's own scan.
  e.movz(25, 0);  // count
  e.movz(26, 0);  // search position
  Encoder::Label count = e.newLabel();
  Encoder::Label countDone = e.newLabel();
  e.bind(count);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.movReg(2, 26);
  e.bl(rt.strFindFrom);
  e.movImm64(9, static_cast<std::uint64_t>(-1));
  e.cmpReg(0, 9);
  e.bCond(Encoder::Eq, countDone);
  e.addImm(25, 25, 1);
  if (first) e.b(countDone);
  e.addReg(26, 0, 23);
  e.b(count);
  e.bind(countDone);
  Encoder::Label changed = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.cbnz(25, changed);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 19);
  e.b(done);
  e.bind(changed);
  // result length = textLen + count * (toLen - fromLen)
  e.subReg(9, 24, 23);
  e.mul(9, 9, 25);
  e.addReg(9, 22, 9);
  e.movReg(28, 9);
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(26, 0);  // result
  e.strUoff(28, 26, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(27, 0);  // dst
  e.movz(28, 0);  // src
  Encoder::Label copy = e.newLabel();
  Encoder::Label tail = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label loopDone = e.newLabel();
  e.bind(copy);
  e.cbz(25, tail);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.movReg(2, 28);
  e.bl(rt.strFindFrom);
  e.movReg(9, 0);       // match offset
  e.subReg(10, 9, 28);  // bytes before the match
  e.movz(11, 0);
  e.bind(loop);
  e.cmpReg(11, 10);
  e.bCond(Encoder::Ge, loopDone);
  e.addReg(12, 19, 28);
  e.addReg(12, 12, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(12, 26, 27);
  e.addReg(12, 12, 11);
  e.strb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(loop);
  e.bind(loopDone);
  e.addReg(27, 27, 10);
  e.addReg(28, 28, 10);
  // the replacement text
  e.movz(11, 0);
  Encoder::Label toLoop = e.newLabel();
  Encoder::Label toDone = e.newLabel();
  e.bind(toLoop);
  e.cmpReg(11, 24);
  e.bCond(Encoder::Ge, toDone);
  e.addReg(12, 21, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(12, 26, 27);
  e.addReg(12, 12, 11);
  e.strb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(toLoop);
  e.bind(toDone);
  e.addReg(27, 27, 24);
  e.addReg(28, 28, 23);
  e.subImm(25, 25, 1);
  e.b(copy);
  e.bind(tail);
  e.subReg(10, 22, 28);  // remaining text
  e.movz(11, 0);
  Encoder::Label tailLoop = e.newLabel();
  Encoder::Label tailDone = e.newLabel();
  e.bind(tailLoop);
  e.cmpReg(11, 10);
  e.bCond(Encoder::Ge, tailDone);
  e.addReg(12, 19, 28);
  e.addReg(12, 12, 11);
  e.ldrb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(12, 26, 27);
  e.addReg(12, 12, 11);
  e.strb(13, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(11, 11, 1);
  e.b(tailLoop);
  e.bind(tailDone);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 26);
  e.bind(done);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = text, x1 = width, x2 = fill -> (x0 tag, x1 payload). Pads to `width`
// code points, cycling the fill's code points; `atStart` selects `padStart`.
std::size_t emitStringPad(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& empty,
                          const Message& large, bool atStart) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                        // text
  e.movReg(20, 1);                                                        // width
  e.movReg(21, 2);                                                        // fill
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // textLen
  e.movReg(0, 19);
  e.bl(rt.utf8Length);
  e.movReg(24, 0);  // current code points
  Encoder::Label unchanged = e.newLabel();
  Encoder::Label sized = e.newLabel();
  Encoder::Label sizedOk = e.newLabel();
  e.cmpReg(24, 20);
  e.bCond(Encoder::Ge, unchanged);
  e.subReg(25, 20, 24);  // keep
  e.movImm64(9, 64ull * 1024ull * 1024ull);
  e.cmpReg(25, 9);
  e.bCond(Encoder::Ls, sized);
  emitFailCall(e, rt.fail, large);
  e.bind(sized);
  e.ldrUoff(26, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));  // fillLen
  e.cbnz(26, sizedOk);
  emitFailCall(e, rt.fail, empty);
  e.bind(sizedOk);
  // Pass 1: the padding byte length, cycling the fill's code points.
  e.movReg(27, 25);  // remaining
  e.movz(28, 0);     // fill position
  e.movz(23, 0);     // padding length
  Encoder::Label measure = e.newLabel();
  Encoder::Label measured = e.newLabel();
  Encoder::Label noReset = e.newLabel();
  Encoder::Label lenDone = e.newLabel();
  Encoder::Label one = e.newLabel();
  Encoder::Label two = e.newLabel();
  Encoder::Label three = e.newLabel();
  e.bind(measure);
  e.cbz(27, measured);
  e.cmpReg(28, 26);
  e.bCond(Encoder::Lt, noReset);
  e.movz(28, 0);
  e.bind(noReset);
  e.addReg(10, 21, 28);
  e.ldrb(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpImm(11, 0x80);
  e.bCond(Encoder::Cc, one);
  e.cmpImm(11, 0xE0);
  e.bCond(Encoder::Cc, two);
  e.cmpImm(11, 0xF0);
  e.bCond(Encoder::Cc, three);
  e.movz(12, 4);
  e.b(lenDone);
  e.bind(one);
  e.movz(12, 1);
  e.b(lenDone);
  e.bind(two);
  e.movz(12, 2);
  e.b(lenDone);
  e.bind(three);
  e.movz(12, 3);
  e.bind(lenDone);
  e.addReg(23, 23, 12);
  e.addReg(28, 28, 12);
  e.subImm(27, 27, 1);
  e.b(measure);
  e.bind(measured);
  e.addReg(9, 22, 23);  // total
  e.movReg(20, 9);
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(27, 0);  // result
  e.strUoff(20, 27, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(28, 0);  // dst
  // Copies `remaining` code points of the fill at `dst`, cycling.
  const auto copyPadding = [&]() {
    Encoder::Label loop = e.newLabel();
    Encoder::Label done = e.newLabel();
    Encoder::Label noWrap = e.newLabel();
    Encoder::Label lenDone = e.newLabel();
    Encoder::Label one = e.newLabel();
    Encoder::Label two = e.newLabel();
    Encoder::Label three = e.newLabel();
    Encoder::Label bytes = e.newLabel();
    Encoder::Label bytesDone = e.newLabel();
    e.movReg(24, 25);  // remaining
    e.movz(23, 0);     // fill position
    e.bind(loop);
    e.cbz(24, done);
    e.cmpReg(23, 26);
    e.bCond(Encoder::Lt, noWrap);
    e.movz(23, 0);
    e.bind(noWrap);
    e.addReg(10, 21, 23);
    e.ldrb(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
    e.cmpImm(11, 0x80);
    e.bCond(Encoder::Cc, one);
    e.cmpImm(11, 0xE0);
    e.bCond(Encoder::Cc, two);
    e.cmpImm(11, 0xF0);
    e.bCond(Encoder::Cc, three);
    e.movz(12, 4);
    e.b(lenDone);
    e.bind(one);
    e.movz(12, 1);
    e.b(lenDone);
    e.bind(two);
    e.movz(12, 2);
    e.b(lenDone);
    e.bind(three);
    e.movz(12, 3);
    e.bind(lenDone);
    e.movz(9, 0);  // byte within the code point
    e.bind(bytes);
    e.cmpReg(9, 12);
    e.bCond(Encoder::Ge, bytesDone);
    e.addReg(13, 21, 23);
    e.addReg(13, 13, 9);
    e.ldrb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
    e.addReg(13, 27, 28);
    e.addReg(13, 13, 9);
    e.strb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
    e.addImm(9, 9, 1);
    e.b(bytes);
    e.bind(bytesDone);
    e.addReg(23, 23, 12);
    e.addReg(28, 28, 12);
    e.subImm(24, 24, 1);
    e.b(loop);
    e.bind(done);
  };
  const auto copyText = [&]() {
    e.movz(9, 0);
    Encoder::Label loop = e.newLabel();
    Encoder::Label done = e.newLabel();
    e.bind(loop);
    e.cmpReg(9, 22);
    e.bCond(Encoder::Ge, done);
    e.addReg(10, 19, 9);
    e.ldrb(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
    e.addReg(10, 27, 28);
    e.addReg(10, 10, 9);
    e.strb(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
    e.addImm(9, 9, 1);
    e.b(loop);
    e.bind(done);
    e.addReg(28, 28, 22);
  };
  if (atStart) {
    copyPadding();
    copyText();
  } else {
    copyText();
    copyPadding();
  }
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 27);
  Encoder::Label finish = e.newLabel();
  e.b(finish);
  e.bind(unchanged);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 19);
  e.bind(finish);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// x0 = text -> (x0 tag, x1 payload) of the lines array. `\n` splits, one
// trailing `\r` per line is dropped and a trailing empty line is not emitted,
// exactly like the VM.
std::size_t emitStringLines(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // len
  e.addImm(21, 19, static_cast<std::uint32_t>(kAotStringDataOffset));     // data
  e.movz(22, 0);                                                          // count
  e.movz(23, 0);                                                          // i
  Encoder::Label count = e.newLabel();
  Encoder::Label counted = e.newLabel();
  Encoder::Label noTail = e.newLabel();
  e.bind(count);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, counted);
  e.addReg(9, 21, 23);
  e.ldrb(10, 9, 0);
  Encoder::Label next = e.newLabel();
  e.cmpImm(10, '\n');
  e.bCond(Encoder::Ne, next);
  e.addImm(22, 22, 1);
  e.bind(next);
  e.addImm(23, 23, 1);
  e.b(count);
  e.bind(counted);
  e.cbz(20, noTail);
  e.subImm(9, 20, 1);
  e.addReg(10, 21, 9);
  e.ldrb(11, 10, 0);
  e.cmpImm(11, '\n');
  e.bCond(Encoder::Eq, noTail);
  e.addImm(22, 22, 1);
  e.bind(noTail);
  e.movReg(0, 22);
  e.bl(rt.arrayNew);
  e.movReg(24, 0);  // array
  e.movz(25, 0);    // index
  e.movz(26, 0);    // line start
  e.movz(23, 0);    // i
  Encoder::Label scan = e.newLabel();
  Encoder::Label tail = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(scan);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, tail);
  e.addReg(9, 21, 23);
  e.ldrb(10, 9, 0);
  Encoder::Label advance = e.newLabel();
  e.cmpImm(10, '\n');
  e.bCond(Encoder::Ne, advance);
  e.movReg(27, 23);  // end
  e.cmpReg(27, 26);
  Encoder::Label noCr = e.newLabel();
  e.bCond(Encoder::Le, noCr);
  e.subImm(9, 27, 1);
  e.addReg(10, 21, 9);
  e.ldrb(11, 10, 0);
  e.cmpImm(11, '\r');
  Encoder::Label crDone = e.newLabel();
  e.bCond(Encoder::Ne, crDone);
  e.subImm(27, 27, 1);
  e.bind(crDone);
  e.bind(noCr);
  e.movReg(0, 19);
  e.movReg(1, 26);
  e.movReg(2, 27);
  e.bl(rt.strSliceCopy);
  e.movReg(3, 0);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(25, 25, 1);
  e.addImm(23, 23, 1);
  e.movReg(26, 23);
  e.b(scan);
  e.bind(advance);
  e.addImm(23, 23, 1);
  e.b(scan);
  e.bind(tail);
  e.cmpReg(26, 20);
  e.bCond(Encoder::Ge, done);
  e.movReg(27, 20);
  e.subImm(9, 27, 1);
  e.addReg(10, 21, 9);
  e.ldrb(11, 10, 0);
  e.cmpImm(11, '\r');
  Encoder::Label tailCr = e.newLabel();
  e.bCond(Encoder::Ne, tailCr);
  e.subImm(27, 27, 1);
  e.bind(tailCr);
  e.movReg(0, 19);
  e.movReg(1, 26);
  e.movReg(2, 27);
  e.bl(rt.strSliceCopy);
  e.movReg(3, 0);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(25, 25, 1);
  e.bind(done);
  e.strUoff(25, 24, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 24);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// x0 = text, x1 = hasSeparator, x2 = separator -> (x0 tag, x1 payload). Without
// a separator, splits on runs of Unicode whitespace; with one, on the exact
// byte sequence (the empty separator is lowered as `chars()` by the caller).
std::size_t emitStringSplit(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                        // text
  e.movReg(20, 1);                                                        // hasSeparator
  e.movReg(21, 2);                                                        // separator
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // len
  e.addImm(23, 19, static_cast<std::uint32_t>(kAotStringDataOffset));     // data
  Encoder::Label separatorMode = e.newLabel();
  e.cbnz(20, separatorMode);
  // No separator: split on runs of Unicode whitespace.
  e.movz(24, 0);  // count
  e.movz(25, 0);  // i
  Encoder::Label wl = e.newLabel();
  Encoder::Label wlDone = e.newLabel();
  Encoder::Label skipSpaces = e.newLabel();
  Encoder::Label afterSpaces = e.newLabel();
  Encoder::Label skipWord = e.newLabel();
  e.bind(wl);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wlDone);
  e.bind(skipSpaces);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wlDone);
  e.addReg(0, 23, 25);
  e.bl(rt.decodeCodePoint);
  e.movReg(26, 1);
  e.bl(rt.isSpace);
  e.cbz(0, afterSpaces);
  e.addReg(25, 25, 26);
  e.b(skipSpaces);
  e.bind(afterSpaces);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wlDone);
  e.addImm(24, 24, 1);
  e.bind(skipWord);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wl);
  e.addReg(0, 23, 25);
  e.bl(rt.decodeCodePoint);
  e.movReg(26, 1);
  e.bl(rt.isSpace);
  e.cbnz(0, wl);
  e.addReg(25, 25, 26);
  e.b(skipWord);
  e.bind(wlDone);
  e.movReg(0, 24);
  e.bl(rt.arrayNew);
  e.movReg(27, 0);  // array
  e.movz(28, 0);    // index
  e.movz(25, 0);    // i
  Encoder::Label wf = e.newLabel();
  Encoder::Label wfDone = e.newLabel();
  Encoder::Label fSkipSpaces = e.newLabel();
  Encoder::Label fAfterSpaces = e.newLabel();
  Encoder::Label fWord = e.newLabel();
  Encoder::Label fWordDone = e.newLabel();
  e.bind(wf);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wfDone);
  e.bind(fSkipSpaces);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wfDone);
  e.addReg(0, 23, 25);
  e.bl(rt.decodeCodePoint);
  e.movReg(26, 1);
  e.bl(rt.isSpace);
  e.cbz(0, fAfterSpaces);
  e.addReg(25, 25, 26);
  e.b(fSkipSpaces);
  e.bind(fAfterSpaces);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, wfDone);
  e.movReg(20, 25);  // start
  e.bind(fWord);
  e.cmpReg(25, 22);
  e.bCond(Encoder::Ge, fWordDone);
  e.addReg(0, 23, 25);
  e.bl(rt.decodeCodePoint);
  e.movReg(26, 1);
  e.bl(rt.isSpace);
  e.cbnz(0, fWordDone);
  e.addReg(25, 25, 26);
  e.b(fWord);
  e.bind(fWordDone);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.movReg(2, 25);
  e.bl(rt.strSliceCopy);
  e.movReg(3, 0);
  e.movReg(0, 27);
  e.movReg(1, 28);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(28, 28, 1);
  e.b(wf);
  e.bind(wfDone);
  e.strUoff(28, 27, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 27);
  Encoder::Label done = e.newLabel();
  e.b(done);
  // Separator mode: one item per exact occurrence, plus the tail.
  e.bind(separatorMode);
  e.ldrUoff(24, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));  // sepLen
  e.movz(25, 1);                                                          // count
  e.movz(26, 0);                                                          // position
  Encoder::Label sc = e.newLabel();
  Encoder::Label scDone = e.newLabel();
  e.bind(sc);
  e.movReg(0, 19);
  e.movReg(1, 21);
  e.movReg(2, 26);
  e.bl(rt.strFindFrom);
  e.movImm64(9, static_cast<std::uint64_t>(-1));
  e.cmpReg(0, 9);
  e.bCond(Encoder::Eq, scDone);
  e.addImm(25, 25, 1);
  e.addReg(26, 0, 24);
  e.b(sc);
  e.bind(scDone);
  e.movReg(0, 25);
  e.bl(rt.arrayNew);
  e.movReg(27, 0);  // array
  e.movz(28, 0);    // index
  e.movz(25, 0);    // start
  e.movz(26, 0);    // search
  Encoder::Label sf = e.newLabel();
  Encoder::Label sfTail = e.newLabel();
  e.bind(sf);
  e.movReg(0, 19);
  e.movReg(1, 21);
  e.movReg(2, 26);
  e.bl(rt.strFindFrom);
  e.movImm64(9, static_cast<std::uint64_t>(-1));
  e.cmpReg(0, 9);
  e.bCond(Encoder::Eq, sfTail);
  e.movReg(20, 0);  // match offset
  e.movReg(0, 19);
  e.movReg(1, 25);
  e.movReg(2, 20);
  e.bl(rt.strSliceCopy);
  e.movReg(3, 0);
  e.movReg(0, 27);
  e.movReg(1, 28);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(28, 28, 1);
  e.addReg(25, 20, 24);
  e.movReg(26, 25);
  e.b(sf);
  e.bind(sfTail);
  e.movReg(0, 19);
  e.movReg(1, 25);
  e.movReg(2, 22);
  e.bl(rt.strSliceCopy);
  e.movReg(3, 0);
  e.movReg(0, 27);
  e.movReg(1, 28);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(28, 28, 1);
  e.strUoff(28, 27, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 27);
  e.bind(done);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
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
          // A method's argument errors quote the VM's wording: the arity
          // prefix names the count and the shared body appends `, got N`; the
          // type tail appends `, got '<type>'`.
          const auto failArity = [&](const char* method, const char* expected, int argc) {
            emitMethodArityFail(
                e, rt, argc,
                addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected));
          };
          const auto failType = [&](const char* method, const char* expected, int tagReg,
                                    int payloadReg) {
            const Message prefix = addStringMessage(
                e, *plan.blobs, std::string(method) + "() expects " + expected + ", got '");
            emitTypeFail(e, rt, tagReg, payloadReg, prefix);
          };
          Encoder::Label unsupported = e.newLabel();
          Encoder::Label done = e.newLabel();
          e.ldrUoff(9, kRegFileBase, slot(recvReg));
          e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, unsupported);
          if (name == "contains" || name == "startsWith" || name == "endsWith" ||
              name == "indexOf") {
            if (ins.b != 1) failArity(name.c_str(), "1 argument", ins.b);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagStr));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            e.ldrUoff(11, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            failType(name.c_str(),
                     name == "startsWith"
                         ? "a string prefix"
                         : (name == "endsWith" ? "a string suffix" : "a string text"),
                     10, 11);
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
            if (ins.b != 1) failArity("repeat", "1 argument", ins.b);
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            e.ldrUoff(11, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            failType("repeat", "an integer count", 10, 11);
            e.bind(argOk);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            e.bl(rt.strRepeat);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "reversed") {
            if (ins.b != 0) failArity("reversed", "0 arguments", ins.b);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.strReverse);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "trim" || name == "trimStart" || name == "trimEnd") {
            if (ins.b != 0) failArity(name.c_str(), "0 arguments", ins.b);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            const std::uint32_t side = name == "trim" ? 0u : (name == "trimStart" ? 1u : 2u);
            e.movz(1, static_cast<std::uint16_t>(side));
            e.bl(rt.strTrim);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "substr") {
            if (ins.b < 1 || ins.b > 2) failArity("substr", "between 1 and 2 arguments", ins.b);
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
            Encoder::Label argOk = e.newLabel();
            e.bCond(Encoder::Eq, argOk);
            e.ldrUoff(11, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            failType("substr", "an integer start", 10, 11);
            e.bind(argOk);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            if (ins.b == 2) {
              e.ldrUoff(10, kRegFileBase, slot(ins.a + 2));
              e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
              Encoder::Label arg2Ok = e.newLabel();
              e.bCond(Encoder::Eq, arg2Ok);
              e.ldrUoff(11, kRegFileBase, slot(ins.a + 2) + kSlotPayload);
              failType("substr", "an integer length", 10, 11);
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
          } else if (name == "chars") {
            if (ins.b != 0) failArity("chars", "0 arguments", ins.b);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.strChars);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "upper" || name == "lower") {
            if (ins.b != 0) {
              emitMethodArityFail(e, rt, ins.b, name == "upper" ? rt.upperArity : rt.lowerArity);
            }
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(name == "upper" ? rt.strUpper : rt.strLower);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "lines") {
            if (ins.b != 0) emitMethodArityFail(e, rt, ins.b, rt.linesArity);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.strLines);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "replace" || name == "replaceFirst") {
            if (ins.b != 2) {
              emitMethodArityFail(e, rt, ins.b,
                                  name == "replace" ? rt.replaceArity : rt.replaceFirstArity);
            }
            for (int arg = 1; arg <= 2; ++arg) {
              e.ldrUoff(9, kRegFileBase, slot(ins.a + arg));
              e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
              Encoder::Label ok = e.newLabel();
              e.bCond(Encoder::Eq, ok);
              e.ldrUoff(10, kRegFileBase, slot(ins.a + arg) + kSlotPayload);
              failType(name.c_str(),
                       arg == 1 ? "a string search text" : "a string replacement text", 9, 10);
              e.bind(ok);
            }
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            e.ldrUoff(2, kRegFileBase, slot(ins.a + 2) + kSlotPayload);
            e.bl(name == "replace" ? rt.strReplace : rt.strReplaceFirst);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "padStart" || name == "padEnd") {
            if (ins.b < 1 || ins.b > 2) {
              emitMethodArityFail(e, rt, ins.b,
                                  name == "padStart" ? rt.padStartArity : rt.padEndArity);
            }
            e.ldrUoff(9, kRegFileBase, slot(ins.a + 1));
            e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
            Encoder::Label widthOk = e.newLabel();
            e.bCond(Encoder::Eq, widthOk);
            e.ldrUoff(10, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            failType(name.c_str(), "an integer width", 9, 10);
            e.bind(widthOk);
            if (ins.b == 2) {
              e.ldrUoff(9, kRegFileBase, slot(ins.a + 2));
              e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
              Encoder::Label fillOk = e.newLabel();
              e.bCond(Encoder::Eq, fillOk);
              e.ldrUoff(10, kRegFileBase, slot(ins.a + 2) + kSlotPayload);
              failType(name.c_str(), "a string fill", 9, 10);
              e.bind(fillOk);
            }
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
            if (ins.b == 2) {
              e.ldrUoff(2, kRegFileBase, slot(ins.a + 2) + kSlotPayload);
            } else {
              e.adr(2, rt.spaceString);
            }
            e.bl(name == "padStart" ? rt.strPadStart : rt.strPadEnd);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
          } else if (name == "split") {
            if (ins.b > 1) emitMethodArityFail(e, rt, ins.b, rt.splitArity);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            if (ins.b == 1) {
              e.ldrUoff(9, kRegFileBase, slot(ins.a + 1));
              e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
              Encoder::Label sepOk = e.newLabel();
              e.bCond(Encoder::Eq, sepOk);
              e.ldrUoff(10, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
              failType("split", "a string separator", 9, 10);
              e.bind(sepOk);
              e.ldrUoff(1, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
              e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotStringLengthOffset));
              Encoder::Label withSeparator = e.newLabel();
              Encoder::Label splitDone = e.newLabel();
              e.cbnz(9, withSeparator);
              e.bl(rt.strChars);
              e.b(splitDone);
              e.bind(withSeparator);
              e.movz(1, 1);
              e.ldrUoff(2, kRegFileBase, slot(ins.a + 1) + kSlotPayload);
              e.bl(rt.strSplit);
              e.bind(splitDone);
            } else {
              e.movz(1, 0);
              e.movz(2, 0);
              e.bl(rt.strSplit);
            }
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

// ---------------------------------------------------------------------------
// `extern "C"` thunks (AAPCS64)
// ---------------------------------------------------------------------------

// Counts the reads of every global name, so a declaration the program never
// uses stays harmless: an `extern "C"` block compiles to one read (its own
// `GETGLOBAL`) and a call or a first-class use adds another.
void countGlobalReads(const Bytecode& proto, std::unordered_map<std::string, int>& counts) {
  for (const Instruction& ins : proto.code) {
    if (ins.op == OpCode::GETGLOBAL) ++counts[nameOf(proto, ins.b)];
  }
  for (const auto& child : proto.children) countGlobalReads(*child, counts);
}

// Classifies one declaration. A shape AAPCS64 needs more than this thunk to
// marshal -- a struct by value, a callback, a C variadic -- is answered with the
// reason instead of being emitted with the wrong registers.
std::optional<ExternThunk> buildExternThunk(Encoder& e, std::vector<Blob>& blobs,
                                            const ExternSymbol& symbol, std::string& refusal) {
  if (symbol.variadic) {
    refusal = "takes a C variadic, which the arm64 thunk does not marshal yet";
    return std::nullopt;
  }
  ExternThunk thunk;
  thunk.symbol = symbol.name;
  int gpr = 0;
  int sse = 0;
  std::int64_t stack = 0;
  for (const ffi::TypeSpec& spec : symbol.paramTypes) {
    if (spec.isStruct) {
      refusal = "takes a struct by value, which the arm64 thunk does not marshal yet";
      return std::nullopt;
    }
    if (spec.isCallback) {
      refusal = "takes a callback, which the arm64 thunk does not marshal yet";
      return std::nullopt;
    }
    ExternParam param;
    param.type = spec.scalarType.empty() ? "int32" : spec.scalarType;
    if (!ffi::classifyParam(param.type, param.cls)) {
      refusal = "declares parameter type '" + param.type + "', which cannot cross the C boundary";
      return std::nullopt;
    }
    const bool floating =
        param.cls == ffi::ParamClass::Float || param.cls == ffi::ParamClass::Double;
    if (floating && sse < static_cast<int>(kExternSseCount)) {
      param.sse = sse++;
    } else if (!floating && gpr < static_cast<int>(kExternGprCount)) {
      param.gpr = gpr++;
    } else {
      param.stackOffset = stack;
      stack += 8;
    }
    thunk.params.push_back(std::move(param));
  }
  if (symbol.returnType.isStruct) {
    refusal = "returns a struct by value, which the arm64 thunk does not marshal yet";
    return std::nullopt;
  }
  thunk.returnType = symbol.returnType.scalarType;
  if (!ffi::classifyReturn(thunk.returnType, thunk.returns) ||
      thunk.returns == ffi::ReturnClass::Struct) {
    refusal = "returns type '" + thunk.returnType + "', which cannot cross the C boundary";
    return std::nullopt;
  }
  thunk.body = e.newLabel();
  const std::string count = std::to_string(thunk.params.size());
  thunk.arity = addMessage(e, blobs,
                           symbol.name + "() expects " + count +
                               (thunk.params.size() == 1 ? " argument" : " arguments"));
  return thunk;
}

// Builds one thunk per declaration the program can marshal and records its
// global slot. A declaration the program never reads is skipped when it cannot
// be marshalled -- an unused binding must stay harmless -- and one it does read
// is refused by name rather than called with the wrong registers.
void collectExternThunks(Encoder& e, std::vector<Blob>& blobs, const Bytecode& proto,
                         GlobalPlan& globals) {
  std::unordered_map<std::string, int> reads;
  countGlobalReads(proto, reads);
  std::vector<const Bytecode*> protos = {&proto};
  for (std::size_t i = 0; i < protos.size(); ++i) {
    for (const auto& child : protos[i]->children) protos.push_back(child.get());
  }
  std::unordered_set<std::string> seen;
  for (const Bytecode* chunk : protos) {
    for (const ExternSymbol& symbol : chunk->externs) {
      if (!seen.insert(symbol.name).second) continue;
      std::string refusal;
      std::optional<ExternThunk> thunk = buildExternThunk(e, blobs, symbol, refusal);
      if (!thunk) {
        if (reads[symbol.name] > 1) {
          throw LoweringError("arm64: extern \"C\" function '" + symbol.name + "' " + refusal);
        }
        continue;
      }
      const auto slot = globals.slot.find(symbol.name);
      if (slot == globals.slot.end()) continue;
      thunk->globalSlot = slot->second;
      globals.externs.push_back(std::move(*thunk));
    }
  }
}

// A C return narrower than 64 bits leaves the upper half of x0 unspecified, so
// the boxed integer is normalized to its declared width, exactly like the x86-64
// thunk's `normalizeIntegerReturn`.
void normalizeExternIntReturn(Encoder& e, const std::string& type) {
  if (type == "int8") {
    e.lslImm(0, 0, 56);
    e.asrImm(0, 0, 56);
  } else if (type == "int16") {
    e.lslImm(0, 0, 48);
    e.asrImm(0, 0, 48);
  } else if (type == "uint8") {
    e.lslImm(0, 0, 56);
    e.lsrImm(0, 0, 56);
  } else if (type == "uint16") {
    e.lslImm(0, 0, 48);
    e.lsrImm(0, 0, 48);
  } else if (type == "uint" || type == "uint32") {
    e.lslImm(0, 0, 32);
    e.lsrImm(0, 0, 32);
  } else if (type == "int64" || type == "uint64" || type == "size_t") {
    // Full width: x0 already holds the whole value.
  } else {
    e.lslImm(0, 0, 32);
    e.asrImm(0, 0, 32);
  }
}

// `AotValue oskel_cstring_box(const char* text)`: a `const char *` returned by C
// becomes a `cstring` handle -- an `AotPtr` of kind `CString` whose data owns
// the bytes and their terminator, with `length` counting both, exactly the
// shape `cstring(text)` builds in the hosted engine. A NULL is `nil`.
std::size_t emitCStringBox(Encoder& e, Encoder::Label label) {
  Encoder::Label nonNull = e.newLabel();
  Encoder::Label measure = e.newLabel();
  Encoder::Label measured = e.newLabel();
  Encoder::Label copy = e.newLabel();
  Encoder::Label copied = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.cbnz(0, nonNull);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.b(done);
  e.bind(nonNull);
  e.movReg(19, 0);  // the C text
  e.movz(20, 0);    // its length
  e.bind(measure);
  e.addReg(9, 19, 20);
  e.ldrb(10, 9, 0);
  e.cbz(10, measured);
  e.addImm(20, 20, 1);
  e.b(measure);
  e.bind(measured);
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotPtrHeaderSize) + 1);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(21, 0);  // the handle
  e.movz(9, static_cast<std::uint16_t>(AotPtrKind::CString));
  e.strUoff(9, 21, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.addImm(9, 21, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  e.strUoff(9, 21, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.addImm(9, 20, 1);  // the bytes plus the terminator
  e.strUoff(9, 21, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.movz(9, 0);
  e.strUoff(9, 21, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.movz(10, 0);
  e.bind(copy);
  e.cmpReg(10, 20);
  e.bCond(Encoder::Ge, copied);
  e.addReg(11, 19, 10);
  e.ldrb(12, 11, 0);
  e.addReg(13, 21, 10);
  e.strb(12, 13, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  e.addImm(10, 10, 1);
  e.b(copy);
  e.bind(copied);
  e.addReg(13, 21, 20);
  e.strb(31, 13, static_cast<std::uint32_t>(kAotPtrHeaderSize));  // the NUL
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.movReg(1, 21);
  e.bind(done);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// `AotValue oskel_void_ptr_box(void* address)`: NULL is `nil` and every other
// address is an opaque `Void` handle -- the shape `intToPtr` builds, so a
// `ptrToInt` reads the address back. A non-NULL handle is never mistaken for a
// `cstring`, which is what `type()` reports for one.
std::size_t emitVoidPtrBox(Encoder& e, Encoder::Label label) {
  Encoder::Label box = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.cbnz(0, box);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.b(done);
  e.bind(box);
  e.movReg(19, 0);
  e.movImm64(0, kAotPtrHeaderSize);
  const std::size_t mallocCall = e.blExternal();
  e.movz(9, 0);
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.strUoff(19, 0, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.bind(done);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

struct ExternEmit {
  std::size_t callPatch = 0;
  std::vector<std::size_t> mallocCalls;
};

// One `extern "C"` thunk: the arity guard, one marshal per argument into its
// AAPCS64 register (or the outgoing stack area), the call, and the boxed result.
// Every argument is staged first and the ABI registers are loaded last, because
// marshalling a string argument calls `malloc` and a copy that would clobber
// them.
ExternEmit emitExternThunk(Encoder& e, const ExternThunk& thunk, const Runtime& rt) {
  ExternEmit out;
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  std::uint32_t stackCount = 0;
  for (const ExternParam& param : thunk.params) {
    if (param.stackOffset >= 0) ++stackCount;
  }
  const std::uint32_t stackArea = (8u * stackCount + 15u) / 16u * 16u;
  const std::uint32_t stage = stackArea;
  const std::uint32_t frame = stackArea + kExternStageBytes;

  e.bind(thunk.body);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: the argument window, x20: its count
  e.stpPre(21, 22, 31, -2);  // scratch across a `malloc` and its copy
  adjustStack(e, frame, false);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.cmpImm(1, static_cast<std::uint32_t>(thunk.params.size()));
  e.bCond(Encoder::Ne, failArity);

  const auto storeGpr = [&](const ExternParam& param, int reg) {
    if (param.stackOffset >= 0) {
      e.strUoff(reg, 31, static_cast<std::uint32_t>(param.stackOffset));
    } else {
      e.strUoff(reg, 31, stage + 8u * static_cast<std::uint32_t>(param.gpr));
    }
  };
  const auto storeSse = [&](const ExternParam& param, int reg) {
    if (param.stackOffset >= 0) {
      e.strUoff(reg, 31, static_cast<std::uint32_t>(param.stackOffset));
    } else {
      e.strUoff(reg, 31, stage + 8u * kExternGprCount + 8u * static_cast<std::uint32_t>(param.sse));
    }
  };

  for (std::size_t i = 0; i < thunk.params.size(); ++i) {
    const ExternParam& param = thunk.params[i];
    const std::uint32_t base = static_cast<std::uint32_t>(16 * i);
    Encoder::Label asIs = e.newLabel();
    Encoder::Label asNumber = e.newLabel();
    Encoder::Label done = e.newLabel();
    switch (param.cls) {
      case ffi::ParamClass::Int: {
        // A bool or an int as it stands; a float/double truncated toward zero.
        e.ldrUoff(9, 19, base);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagBool));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagFloat));
        e.bCond(Encoder::Eq, asNumber);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagDouble));
        e.bCond(Encoder::Eq, asNumber);
        e.b(failType);
        e.bind(asNumber);
        e.ldrUoff(10, 19, base + 8);
        e.fmovToFp(9, 10);
        e.fcvtzs(9, 9);
        e.b(done);
        e.bind(asIs);
        e.ldrUoff(9, 19, base + 8);
        e.bind(done);
        storeGpr(param, 9);
        break;
      }
      case ffi::ParamClass::Double: {
        // A number as its binary64 bits; an int widened to binary64.
        e.ldrUoff(9, 19, base);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagFloat));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagDouble));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Eq, asNumber);
        e.b(failType);
        e.bind(asNumber);
        e.ldrUoff(10, 19, base + 8);
        e.scvtf(9, 10);
        e.fmovFromFp(9, 9);
        e.b(done);
        e.bind(asIs);
        e.ldrUoff(9, 19, base + 8);
        e.bind(done);
        storeSse(param, 9);
        break;
      }
      case ffi::ParamClass::Float: {
        // A number narrowed to binary32; the slot keeps the four-byte pattern.
        e.ldrUoff(9, 19, base);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagFloat));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagDouble));
        e.bCond(Encoder::Eq, asIs);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Eq, asNumber);
        e.b(failType);
        e.bind(asNumber);
        e.ldrUoff(10, 19, base + 8);
        e.scvtf(9, 10);
        e.fcvtToSingle(9, 9);
        e.fmovFromFp32(9, 9);
        e.b(done);
        e.bind(asIs);
        e.ldrUoff(9, 19, base + 8);
        e.fmovToFp(9, 9);
        e.fcvtToSingle(9, 9);
        e.fmovFromFp32(9, 9);
        e.bind(done);
        storeSse(param, 9);
        break;
      }
      case ffi::ParamClass::Pointer: {
        // A machine address: `nil` is C's NULL, a pointer handle is its bytes,
        // and a Oskel string is an `AotString` (a length, then the bytes, no
        // NUL), so it is copied into a NUL-terminated block for the call.
        Encoder::Label isNil = e.newLabel();
        Encoder::Label isStr = e.newLabel();
        Encoder::Label isPtr = e.newLabel();
        Encoder::Label copyLoop = e.newLabel();
        Encoder::Label copied = e.newLabel();
        Encoder::Label staged = e.newLabel();
        e.ldrUoff(9, 19, base);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagNil));
        e.bCond(Encoder::Eq, isNil);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
        e.bCond(Encoder::Eq, isStr);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagPtr));
        e.bCond(Encoder::Eq, isPtr);
        e.b(failType);
        e.bind(isNil);
        e.movz(9, 0);
        e.b(staged);
        e.bind(isPtr);
        e.ldrUoff(9, 19, base + 8);  // the AotPtr*
        e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotPtrDataOffset));
        e.b(staged);
        e.bind(isStr);
        e.ldrUoff(21, 19, base + 8);  // the AotString*
        e.ldrUoff(22, 21, 0);         // its byte length
        e.addImm(0, 22, 1);           // the bytes plus the NUL
        out.mallocCalls.push_back(e.blExternal());
        e.movReg(9, 0);
        e.movz(10, 0);
        e.bind(copyLoop);
        e.cmpReg(10, 22);
        e.bCond(Encoder::Ge, copied);
        e.addReg(11, 21, 10);
        e.ldrb(12, 11, static_cast<std::uint32_t>(kAotStringDataOffset));
        e.addReg(13, 9, 10);
        e.strb(12, 13, 0);
        e.addImm(10, 10, 1);
        e.b(copyLoop);
        e.bind(copied);
        e.addReg(13, 9, 22);
        e.strb(31, 13, 0);
        e.bind(staged);
        storeGpr(param, 9);
        break;
      }
      default:
        throw LoweringError("arm64: extern \"C\" parameter class is not marshalled");
    }
  }

  // The staged arguments reach their ABI registers only now, once every
  // `malloc` and copy has run.
  for (std::uint32_t g = 0; g < kExternGprCount; ++g) {
    bool used = false;
    for (const ExternParam& param : thunk.params) {
      if (param.gpr == static_cast<int>(g)) used = true;
    }
    if (used) e.ldrUoff(static_cast<int>(g), 31, stage + 8u * g);
  }
  for (std::uint32_t s = 0; s < kExternSseCount; ++s) {
    bool used = false;
    for (const ExternParam& param : thunk.params) {
      if (param.sse == static_cast<int>(s)) used = true;
    }
    if (!used) continue;
    e.ldrUoff(9, 31, stage + 8u * kExternGprCount + 8u * s);
    e.fmovToFp(static_cast<int>(s), 9);
  }

  out.callPatch = e.blExternal();

  switch (thunk.returns) {
    case ffi::ReturnClass::Void:
      e.movz(0, static_cast<std::uint16_t>(kTagNil));
      e.movz(1, 0);
      break;
    case ffi::ReturnClass::Float:
      e.fcvtToDouble(0, 0);  // a `float` return is binary32; box it as binary64
      e.fmovFromFp(1, 0);
      e.movz(0, static_cast<std::uint16_t>(kTagFloat));
      break;
    case ffi::ReturnClass::Double:
      e.fmovFromFp(1, 0);
      e.movz(0, static_cast<std::uint16_t>(kTagDouble));
      break;
    case ffi::ReturnClass::Bool:
      e.movz(9, 1);
      e.andReg(1, 0, 9);
      e.movz(0, static_cast<std::uint16_t>(kTagBool));
      break;
    case ffi::ReturnClass::CString:
      e.bl(rt.cstringBox);
      break;
    case ffi::ReturnClass::Ptr:
      e.bl(rt.voidPtrBox);
      break;
    default:  // Int
      normalizeExternIntReturn(e, thunk.returnType);
      e.movReg(1, 0);
      e.movz(0, static_cast<std::uint16_t>(kTagInt));
      break;
  }

  adjustStack(e, frame, true);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, thunk.arity);
  e.bind(failType);
  emitFailCall(e, rt.fail, rt.msgExternType);
  return out;
}

// ---------------------------------------------------------------------------
// Container rendering (`print`/`str` of an array or a map)
// ---------------------------------------------------------------------------

// The static text the renderer brackets a value with. Every one of these is an
// `AotString` blob, because `oskel_repr` answers a string rather than a
// `(pointer, length)` pair.
struct ReprTexts {
  Encoder::Label open;       // "["
  Encoder::Label close;      // "]"
  Encoder::Label mapOpen;    // "{"
  Encoder::Label mapClose;   // "}"
  Encoder::Label separator;  // ", "
  Encoder::Label colon;      // ": "
  Encoder::Label ellipsis;   // "..."
  Encoder::Label ptr;        // "<ptr>"
  Encoder::Label trueText;   // "true"
  Encoder::Label falseText;  // "false"
  Encoder::Label nilText;    // "nil"
  Encoder::Label fnText;     // "<fn>"
};

// `AotString* oskel_str_from_buf(const char* bytes, long length)`: the copy
// every renderer path ends in.
std::size_t emitStrFromBuf(Encoder& e, Encoder::Label label) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);  // the bytes
  e.movReg(20, 1);  // their length
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(21, 0);
  e.strUoff(20, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(22, 0);
  e.bind(loop);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, done);
  e.addReg(9, 19, 22);
  e.ldrb(10, 9, 0);
  e.addReg(11, 21, 22);
  e.strb(10, 11, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(22, 22, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 21);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// `AotString* oskel_int_str(long value)`: the decimal text of an int, the same
// digits `print` writes. The digits are built backwards in a frame buffer and
// copied once, so a negative value costs no special case beyond the sign.
std::size_t emitIntStr(Encoder& e, Encoder::Label label, Encoder::Label strFromBuf) {
  Encoder::Label positive = e.newLabel();
  Encoder::Label digits = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label noSign = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.subImm(31, 31, 64);  // the digit buffer
  e.addImm(10, 31, 64);  // its end
  e.movReg(11, 10);      // the cursor
  e.movReg(12, 0);       // the value
  e.cmpImm(12, 0);
  e.bCond(Encoder::Ge, positive);
  e.movz(13, 1);
  e.neg(12, 12);
  e.b(digits);
  e.bind(positive);
  e.movz(13, 0);
  e.bind(digits);
  e.movz(14, 10);
  e.bind(loop);
  e.udiv(15, 12, 14);
  e.msub(16, 15, 14, 12);
  e.addImm(16, 16, 48);
  e.subImm(11, 11, 1);
  e.strb(16, 11, 0);
  e.movReg(12, 15);
  e.cbnz(12, loop);
  e.cbz(13, noSign);
  e.subImm(11, 11, 1);
  e.movz(16, 45);  // '-'
  e.strb(16, 11, 0);
  e.bind(noSign);
  e.movReg(0, 11);
  e.subReg(1, 10, 11);
  e.bl(strFromBuf);
  e.addImm(31, 31, 64);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return 0;
}

// `AotString* oskel_quote(AotString* text)`: the `repr` form of a string, with
// the escapes the VM's `quoteString` writes (`"`, `\`, the three whitespace
// controls, and `\xNN` below 0x20). The allocation is the worst case -- four
// bytes per input byte plus the two quotes -- and the length is stored once the
// real text is known.
std::size_t emitQuoteStr(Encoder& e, Encoder::Label label, Encoder::Label hexDigits) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label next = e.newLabel();
  Encoder::Label quoteCase = e.newLabel();
  Encoder::Label backslashCase = e.newLabel();
  Encoder::Label newlineCase = e.newLabel();
  Encoder::Label tabCase = e.newLabel();
  Encoder::Label returnCase = e.newLabel();
  Encoder::Label hexCase = e.newLabel();
  Encoder::Label plain = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: the text, x20: its length
  e.stpPre(21, 22, 31, -2);  // x21: the index, x22: the result
  e.stpPre(23, 24, 31, -2);  // x23: the cursor, x24: the hex digits
  e.stpPre(25, 26, 31, -2);  // x25: the result length, x26: the 15 mask
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.lslImm(9, 20, 2);
  e.addImm(9, 9, 2);
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  e.addImm(23, 22, static_cast<std::uint32_t>(kAotStringHeaderSize));
  e.adr(24, hexDigits);
  e.movz(26, 15);
  e.movz(25, 0);
  e.movz(9, 34);  // the opening quote
  e.strb(9, 23, 0);
  e.addImm(23, 23, 1);
  e.addImm(25, 25, 1);
  e.movz(21, 0);
  e.bind(loop);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.addReg(9, 19, 21);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpImm(10, 34);
  e.bCond(Encoder::Eq, quoteCase);
  e.cmpImm(10, 92);
  e.bCond(Encoder::Eq, backslashCase);
  e.cmpImm(10, 10);
  e.bCond(Encoder::Eq, newlineCase);
  e.cmpImm(10, 9);
  e.bCond(Encoder::Eq, tabCase);
  e.cmpImm(10, 13);
  e.bCond(Encoder::Eq, returnCase);
  e.cmpImm(10, 32);
  e.bCond(Encoder::Lt, hexCase);
  e.bind(plain);
  e.strb(10, 23, 0);
  e.addImm(23, 23, 1);
  e.addImm(25, 25, 1);
  e.b(next);

  const auto escaped = [&](std::uint16_t letter) {
    e.movz(11, 92);  // '\'
    e.strb(11, 23, 0);
    e.movz(11, letter);
    e.strb(11, 23, 1);
    e.addImm(23, 23, 2);
    e.addImm(25, 25, 2);
    e.b(next);
  };
  e.bind(quoteCase);
  escaped(34);
  e.bind(backslashCase);
  escaped(92);
  e.bind(newlineCase);
  escaped(110);  // 'n'
  e.bind(tabCase);
  escaped(116);  // 't'
  e.bind(returnCase);
  escaped(114);  // 'r'

  // `\xNN`: the two nibbles index the table, which is lowercase hex.
  e.bind(hexCase);
  e.movz(11, 92);
  e.strb(11, 23, 0);
  e.movz(11, 120);  // 'x'
  e.strb(11, 23, 1);
  e.lsrImm(12, 10, 4);
  e.andReg(12, 12, 26);
  e.addReg(13, 24, 12);
  e.ldrb(14, 13, 0);
  e.strb(14, 23, 2);
  e.lslImm(15, 10, 60);
  e.lsrImm(15, 15, 60);
  e.addReg(13, 24, 15);
  e.ldrb(14, 13, 0);
  e.strb(14, 23, 3);
  e.addImm(23, 23, 4);
  e.addImm(25, 25, 4);
  e.b(next);

  e.bind(next);
  e.addImm(21, 21, 1);
  e.b(loop);
  e.bind(done);
  e.movz(9, 34);  // the closing quote
  e.strb(9, 23, 0);
  e.addImm(25, 25, 1);
  e.strUoff(25, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movReg(0, 22);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return mallocCall;
}

// `AotString* oskel_repr(long tag, long payload, long depth)`: the text `print`
// and `str` show for a value, with the VM's rules -- a string is quoted, a
// container recurses at `depth + 1`, and past depth 8 every value renders
// `...`, which is what keeps a cycle finite.
std::size_t emitRepr(Encoder& e, const Runtime& rt, const ReprTexts& texts) {
  Encoder::Label depthLimit = e.newLabel();
  Encoder::Label isStr = e.newLabel();
  Encoder::Label isInt = e.newLabel();
  Encoder::Label isBool = e.newLabel();
  Encoder::Label boolFalse = e.newLabel();
  Encoder::Label isNil = e.newLabel();
  Encoder::Label isNumber = e.newLabel();
  Encoder::Label isFunc = e.newLabel();
  Encoder::Label funcPlain = e.newLabel();
  Encoder::Label isPtr = e.newLabel();
  Encoder::Label plainPtr = e.newLabel();
  Encoder::Label isArray = e.newLabel();
  Encoder::Label isMap = e.newLabel();
  Encoder::Label arrayLoop = e.newLabel();
  Encoder::Label arrayFirst = e.newLabel();
  Encoder::Label arrayJoin = e.newLabel();
  Encoder::Label mapLoop = e.newLabel();
  Encoder::Label mapFirst = e.newLabel();
  Encoder::Label mapJoin = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label bad = e.newLabel();

  e.bind(rt.repr);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: the tag, x20: the payload
  e.stpPre(21, 22, 31, -2);  // x21: the depth, x22: the accumulator
  e.stpPre(23, 24, 31, -2);  // x23: the items/entries, x24: the length
  e.stpPre(25, 26, 31, -2);  // x25: the index, x26: the entry stride
  e.subImm(31, 31, 64);      // the number buffer
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.cmpImm(21, 8);
  e.bCond(Encoder::Gt, depthLimit);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, isStr);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, isInt);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, isBool);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, isNil);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, isNumber);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, isNumber);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Eq, isFunc);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Eq, isPtr);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, isArray);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, isMap);
  e.b(bad);

  e.bind(depthLimit);
  e.adr(0, texts.ellipsis);
  e.b(done);

  e.bind(isStr);
  e.movReg(0, 20);
  e.bl(rt.quoteStr);
  e.b(done);

  e.bind(isInt);
  e.movReg(0, 20);
  e.bl(rt.intStr);
  e.b(done);

  e.bind(isBool);
  e.cbz(20, boolFalse);
  e.adr(0, texts.trueText);
  e.b(done);
  e.bind(boolFalse);
  e.adr(0, texts.falseText);
  e.b(done);

  e.bind(isNil);
  e.adr(0, texts.nilText);
  e.b(done);

  e.bind(isNumber);
  e.addImm(2, 31, 0);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.formatDouble);
  e.movReg(1, 0);
  e.addImm(0, 31, 0);
  e.bl(rt.strFromBuf);
  e.b(done);

  // A closure carries its display text at `+24`; one built without it is `<fn>`.
  e.bind(isFunc);
  e.ldrUoff(9, 20, 24);
  e.cbz(9, funcPlain);
  e.movReg(0, 9);
  e.b(done);
  e.bind(funcPlain);
  e.adr(0, texts.fnText);
  e.b(done);

  // A `cstring` is quoted like a string; any other handle is the `<ptr>`
  // literal, exactly as `print` writes one.
  e.bind(isPtr);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, plainPtr);
  e.ldrUoff(1, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.subImm(1, 1, 1);  // the terminator is not part of the text
  e.ldrUoff(0, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.bl(rt.strFromBuf);
  e.bl(rt.quoteStr);
  e.b(done);
  e.bind(plainPtr);
  e.adr(0, texts.ptr);
  e.b(done);

  // An array renders `[a, b]`: each item recurses one level deeper and the
  // pieces are joined with `concat`, the string helper the runtime already has.
  e.bind(isArray);
  e.adr(22, texts.open);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldrUoff(24, 20, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(25, 0);
  e.bind(arrayLoop);
  e.cmpReg(25, 24);
  e.bCond(Encoder::Ge, arrayJoin);
  e.cbz(25, arrayFirst);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adr(3, texts.separator);
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.bind(arrayFirst);
  e.lslImm(9, 25, 4);
  e.addReg(9, 23, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.addImm(2, 21, 1);
  e.bl(rt.repr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.addImm(25, 25, 1);
  e.b(arrayLoop);
  e.bind(arrayJoin);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adr(3, texts.close);
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  // A map renders `{k: v}` over the entries in insertion order, with the key the
  // program wrote rather than the canonical form a lookup uses.
  e.bind(isMap);
  e.adr(22, texts.mapOpen);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.ldrUoff(24, 20, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.movImm64(26, kAotMapEntrySize);
  e.movz(25, 0);
  e.bind(mapLoop);
  e.cmpReg(25, 24);
  e.bCond(Encoder::Ge, mapJoin);
  e.cbz(25, mapFirst);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adr(3, texts.separator);
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.bind(mapFirst);
  e.mul(9, 25, 26);
  e.addReg(9, 23, 9);
  e.movReg(27, 9);  // the entry, kept across the two renders
  // The arm64 map stores the canonical key only, and a string key's canonical
  // form is the text itself, so the entry's key *is* the string to quote.
  e.ldrUoff(0, 27, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.bl(rt.quoteStr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adr(3, texts.colon);
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.ldrUoff(0, 27, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.ldrUoff(1, 27, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
  e.addImm(2, 21, 1);
  e.bl(rt.repr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.addImm(25, 25, 1);
  e.b(mapLoop);
  e.bind(mapJoin);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adr(3, texts.mapClose);
  e.bl(rt.concat);
  e.movReg(0, 1);

  e.bind(done);
  e.addImm(31, 31, 64);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(bad);
  emitFailCall(e, rt.fail, rt.printBad);
  return 0;
}

// The libm-backed builtins: `floor`, `ceil`, `round`, `sqrt`, `pow`, `sin`,
// `cos`, `tan`, `log` and `exp`. The VM answers a Double for every one of them
// except the three that hand an int back unchanged, and refuses a negative
// argument to `sqrt` by name.
struct MathSpec {
  const char* name;
  const char* symbol;
  int arity;
  bool intPassthrough;
  bool rejectsNegative;
  Encoder::Label body;
  int slot = -1;
};

// `AotValue oskel_math(AotValue* args, long argc, AotValue self)`: the shared
// body. Every argument is a number -- an int is converted with `scvtf`, and a
// Float already holds a binary64 payload -- and the result is a fresh Double,
// except for the `intPassthrough` three, where an int argument is the answer.
std::size_t emitMathBuiltin(Encoder& e, const Runtime& rt, const MathSpec& spec,
                            const Message& typePrefix, const Message& arity,
                            const Message& negative) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label firstIsInt = e.newLabel();
  Encoder::Label firstFloat = e.newLabel();
  Encoder::Label firstDone = e.newLabel();
  Encoder::Label finish = e.newLabel();
  // Created only for the shapes that bind them: an unused label left unbound is
  // what `finalize` refuses.
  Encoder::Label failNegative{};
  if (spec.rejectsNegative) failNegative = e.newLabel();
  Encoder::Label secondIsInt{};
  Encoder::Label secondFloat{};
  Encoder::Label secondDone{};
  if (spec.arity == 2) {
    secondIsInt = e.newLabel();
    secondFloat = e.newLabel();
    secondDone = e.newLabel();
  }
  e.bind(spec.body);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, static_cast<std::uint32_t>(spec.arity));
  e.bCond(Encoder::Ne, failArity);

  // Argument 0 -> d0.
  e.ldrUoff(20, 19, 0);
  e.ldrUoff(21, 19, 8);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, firstIsInt);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, firstFloat);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Ne, failType);
  e.bind(firstFloat);
  e.fmovToFp(0, 21);
  e.b(firstDone);
  e.bind(firstIsInt);
  if (spec.intPassthrough) {
    e.movz(0, static_cast<std::uint16_t>(kTagInt));
    e.movReg(1, 21);
    e.b(finish);
  }
  e.scvtf(0, 21);
  e.bind(firstDone);

  // Argument 1 -> d1.
  if (spec.arity == 2) {
    e.ldrUoff(20, 19, 16);
    e.ldrUoff(21, 19, 24);
    e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
    e.bCond(Encoder::Eq, secondIsInt);
    e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
    e.bCond(Encoder::Eq, secondFloat);
    e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
    e.bCond(Encoder::Ne, failType);
    e.bind(secondFloat);
    e.fmovToFp(1, 21);
    e.b(secondDone);
    e.bind(secondIsInt);
    e.scvtf(1, 21);
    e.bind(secondDone);
  }

  if (spec.rejectsNegative) {
    e.fcmpZero(0);
    e.bCond(Encoder::Mi, failNegative);
  }
  const std::size_t call = e.blExternal();
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.b(finish);

  e.bind(finish);
  emitBuiltinEpilogue(e);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);

  e.bind(failType);
  emitTypeFail(e, rt, 20, 21, typePrefix);

  if (spec.rejectsNegative) {
    e.bind(failNegative);
    emitFailCall(e, rt.fail, negative);
  }
  return call;
}

// The libm-backed builtins the lowering knows by name. `collectGlobals` gives a
// slot to each one the program reads, and `lowerArm64Program` emits its body
// only for those, so an image without a math call keeps its bytes.
bool isMathBuiltinName(const std::string& name) {
  for (const char* known : {"floor", "ceil", "round", "sqrt", "pow", "sin", "cos", "tan", "log",
                            "exp"}) {
    if (name == known) return true;
  }
  return false;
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
    else if (name == "len")
      plan.lenSlot = slotFor("len");
    else if (name == "type")
      plan.typeSlot = slotFor("type");
    else if (name == "ord")
      plan.ordSlot = slotFor("ord");
    else if (name == "chr")
      plan.chrSlot = slotFor("chr");
    else if (isMathBuiltinName(name))
      plan.mathSlots[name] = slotFor(name);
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

void emitMain(Encoder& e, const GlobalPlan& globals, Encoder::Label program, const Runtime& rt,
              const std::vector<MathSpec>& mathSpecs) {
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
    if (globals.lenSlot >= 0) ++closures;
    if (globals.typeSlot >= 0) ++closures;
    if (globals.ordSlot >= 0) ++closures;
    if (globals.chrSlot >= 0) ++closures;
    closures += static_cast<int>(globals.mathSlots.size());
    closures += static_cast<int>(globals.externs.size());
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
    if (globals.lenSlot >= 0) seed(globals.lenSlot, rt.lenBody);
    if (globals.typeSlot >= 0) seed(globals.typeSlot, rt.typeBody);
    if (globals.ordSlot >= 0) seed(globals.ordSlot, rt.ordBody);
    if (globals.chrSlot >= 0) seed(globals.chrSlot, rt.chrBody);
    for (const MathSpec& spec : mathSpecs) seed(spec.slot, spec.body);
    for (const ExternThunk& thunk : globals.externs) seed(thunk.globalSlot, thunk.body);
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
  const std::size_t bodyStart = e.offset();
  lowerBody(e, proto, localPlan, frame);
  if (!isRoot && plan.functions != nullptr) {
    plan.functions->push_back(Arm64Function{bodyStart, e.offset(), frame.frameBytes > 0});
  }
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
  // A library build wraps each `export fn` in a C entry point, which the arm64
  // emitter does not write yet. Rejecting it here is what keeps `--emit-object`
  // from handing C an object whose only entry point is `main`.
  if (!proto.exportedFns.empty()) {
    throw LoweringError("arm64: export fn '" + proto.exportedFns.front().name +
                        "' has no C entry point yet");
  }
  GlobalPlan globals = collectGlobals(proto);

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
  rt.lenBody = e.newLabel();
  rt.typeBody = e.newLabel();
  rt.ordBody = e.newLabel();
  rt.chrBody = e.newLabel();
  rt.typeNameOf = e.newLabel();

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
  rt.upperArity = addMessage(e, blobs, "upper() expects 0 arguments");
  rt.lowerArity = addMessage(e, blobs, "lower() expects 0 arguments");
  rt.linesArity = addMessage(e, blobs, "lines() expects 0 arguments");
  rt.splitArity = addMessage(e, blobs, "split() expects between 0 and 1 arguments");
  rt.replaceArity = addMessage(e, blobs, "replace() expects 2 arguments");
  rt.replaceFirstArity = addMessage(e, blobs, "replaceFirst() expects 2 arguments");
  rt.padStartArity = addMessage(e, blobs, "padStart() expects between 1 and 2 arguments");
  rt.padEndArity = addMessage(e, blobs, "padEnd() expects between 1 and 2 arguments");
  rt.replaceEmpty = addMessage(e, blobs, "replace() search text cannot be empty");
  rt.replaceFirstEmpty = addMessage(e, blobs, "replaceFirst() search text cannot be empty");
  rt.padStartFill = addMessage(e, blobs, "padStart() fill cannot be empty");
  rt.padEndFill = addMessage(e, blobs, "padEnd() fill cannot be empty");
  rt.padStartLarge = addMessage(e, blobs, "padStart() result is too large");
  rt.lenArity = addMessage(e, blobs, "len() expects 1 argument");
  rt.typeArity = addMessage(e, blobs, "type() expects 1 argument");
  rt.ordArity = addMessage(e, blobs, "ord() expects 1 argument");
  rt.chrArity = addMessage(e, blobs, "chr() expects 1 argument");
  rt.lenBadTypePrefix = addStringMessage(e, blobs, "len() is not defined for values of type '");
  rt.ordTypePrefix = addStringMessage(e, blobs, "ord() expects a string argument, got '");
  rt.chrTypePrefix = addStringMessage(e, blobs, "chr() expects an integer argument, got '");
  rt.typeTail = addStringMessage(e, blobs, "'");
  rt.ordSingleChar = addMessage(e, blobs, native::messages::kOrdExpectsASingleCharacter);
  rt.chrOutOfRange = addMessage(e, blobs, native::messages::kChrCodePointOutOfRange);
  rt.chrSurrogate = addMessage(e, blobs, native::messages::kChrCodePointIsASurrogate);
  rt.padEndLarge = addMessage(e, blobs, "padEnd() result is too large");
  const bool usesUpper = chunkMentions(proto, "upper");
  const bool usesLower = chunkMentions(proto, "lower");
  Encoder::Label upperRuns;
  Encoder::Label lowerRuns;
  if (usesUpper) upperRuns = addCaseTable(e, blobs, kUnicodeUpperRuns, kUnicodeUpperRunCount);
  if (usesLower) lowerRuns = addCaseTable(e, blobs, kUnicodeLowerRuns, kUnicodeLowerRunCount);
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
  rt.repr = e.newLabel();
  rt.intStr = e.newLabel();
  rt.quoteStr = e.newLabel();
  rt.strFromBuf = e.newLabel();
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
  rt.strChars = e.newLabel();
  rt.strUpper = e.newLabel();
  rt.strLower = e.newLabel();
  rt.strReplace = e.newLabel();
  rt.strReplaceFirst = e.newLabel();
  rt.strPadStart = e.newLabel();
  rt.strPadEnd = e.newLabel();
  rt.strLines = e.newLabel();
  rt.strSplit = e.newLabel();
  rt.strFindFrom = e.newLabel();
  rt.strSliceCopy = e.newLabel();
  rt.encodeCodePoint = e.newLabel();
  rt.decodeCodePoint = e.newLabel();
  rt.isSpace = e.newLabel();
  rt.spaceString = addString(e, blobs, " ");
  const Message space = addMessage(e, blobs, " ");
  const Message newline = addMessage(e, blobs, "\n");
  const Message trueText = addMessage(e, blobs, "true");
  const Message falseText = addMessage(e, blobs, "false");
  const Message nilText = addMessage(e, blobs, "nil");
  const Message fnText = addMessage(e, blobs, "<fn>");
  const Message ptrText = addMessage(e, blobs, "<ptr>");

  // `extern "C"` bindings (AAPCS64): one thunk per declaration the program can
  // marshal, seeded into the name's global slot exactly like a builtin. The two
  // result boxes and the two messages exist only when a thunk does, so a program
  // with no binding keeps its image.
  std::vector<ExternalRef> externThunkRefs;
  collectExternThunks(e, blobs, proto, globals);
  if (!globals.externs.empty()) {
    rt.cstringBox = e.newLabel();
    rt.voidPtrBox = e.newLabel();
    rt.msgExternType =
        addMessage(e, blobs, "argument type does not match the extern \"C\" declaration");
    rt.msgOom = addMessage(e, blobs, "out of memory");
    externThunkRefs.push_back(
        ExternalRef{emitCStringBox(e, rt.cstringBox), "malloc", true, RelocKind::Branch26});
    externThunkRefs.push_back(
        ExternalRef{emitVoidPtrBox(e, rt.voidPtrBox), "malloc", true, RelocKind::Branch26});
    for (const ExternThunk& thunk : globals.externs) {
      const ExternEmit emit = emitExternThunk(e, thunk, rt);
      externThunkRefs.push_back(
          ExternalRef{emit.callPatch, thunk.symbol, true, RelocKind::Branch26});
      for (std::size_t patch : emit.mallocCalls) {
        externThunkRefs.push_back(ExternalRef{patch, "malloc", true, RelocKind::Branch26});
      }
    }
  }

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
  emitPrint(e, rt, space, newline, trueText, falseText, nilText, fnText, ptrText);
  const Message strArity = addMessage(e, blobs, "str() expects 1 argument");
  const std::size_t toStrMalloc =
      emitToStr(e, rt, trueText, falseText, nilText, fnText, ptrText, strArity);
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
  rt.repeatNegative = addMessage(e, blobs, "repeat count cannot be negative");
  rt.repeatLarge = addMessage(e, blobs, "repeat result is too large");
  emitStrFindFrom(e, rt.strFindFrom);
  emitStrFind(e, rt.strFind, rt.strFindFrom);
  emitStringContains(e, rt, rt.strContains);
  emitStringAffix(e, rt.strStartsWith, false);
  emitStringAffix(e, rt.strEndsWith, true);
  emitStringIndexOf(e, rt, rt.strIndexOf);
  const auto repeatMallocs = emitStringRepeat(e, rt, rt.strRepeat);
  const std::size_t reverseMalloc = emitStringReverse(e, rt.strReverse);
  emitDecodeCodePoint(e, rt.decodeCodePoint);
  emitIsSpace(e, rt.isSpace);
  const std::size_t trimMalloc = emitStringTrim(e, rt, rt.strTrim);
  const std::size_t substrMalloc = emitStringSubstr(e, rt.strSubstr);
  const std::size_t charsMalloc = emitStringChars(e, rt, rt.strChars);
  const std::size_t sliceCopyMalloc = emitStringSliceCopy(e, rt.strSliceCopy);
  emitEncodeCodePoint(e, rt.encodeCodePoint);
  std::size_t upperMalloc = 0;
  std::size_t lowerMalloc = 0;
  if (usesUpper) upperMalloc = emitStringCase(e, rt, rt.strUpper, upperRuns, kUnicodeUpperRunCount);
  if (usesLower) lowerMalloc = emitStringCase(e, rt, rt.strLower, lowerRuns, kUnicodeLowerRunCount);
  const std::size_t replaceMalloc = emitStringReplace(e, rt, rt.strReplace, rt.replaceEmpty, false);
  const std::size_t replaceFirstMalloc =
      emitStringReplace(e, rt, rt.strReplaceFirst, rt.replaceFirstEmpty, true);
  const std::size_t padStartMalloc =
      emitStringPad(e, rt, rt.strPadStart, rt.padStartFill, rt.padStartLarge, true);
  const std::size_t padEndMalloc =
      emitStringPad(e, rt, rt.strPadEnd, rt.padEndFill, rt.padEndLarge, false);
  emitStringLines(e, rt, rt.strLines);
  emitStringSplit(e, rt, rt.strSplit);

  // Container rendering: `print` and `str` of an array or a map answer the
  // whole text as one `AotString`, so both share `oskel_repr`. A string inside
  // a container is quoted, which is what separates the display form `print`
  // writes for a bare string from the `repr` form a container shows.
  ReprTexts reprTexts;
  reprTexts.open = addString(e, blobs, "[");
  reprTexts.close = addString(e, blobs, "]");
  reprTexts.mapOpen = addString(e, blobs, "{");
  reprTexts.mapClose = addString(e, blobs, "}");
  reprTexts.separator = addString(e, blobs, ", ");
  reprTexts.colon = addString(e, blobs, ": ");
  reprTexts.ellipsis = addString(e, blobs, "...");
  reprTexts.ptr = addString(e, blobs, "<ptr>");
  reprTexts.trueText = addString(e, blobs, "true");
  reprTexts.falseText = addString(e, blobs, "false");
  reprTexts.nilText = addString(e, blobs, "nil");
  reprTexts.fnText = addString(e, blobs, "<fn>");
  const Encoder::Label hexDigits = addString(e, blobs, "0123456789abcdef");
  const std::size_t strFromBufMalloc = emitStrFromBuf(e, rt.strFromBuf);
  emitIntStr(e, rt.intStr, rt.strFromBuf);
  const std::size_t quoteMalloc = emitQuoteStr(e, rt.quoteStr, hexDigits);
  emitRepr(e, rt, reprTexts);

  // `type()`, `len()`, `ord()` and `chr()`: the `Core` builtins a standard
  // module needs before anything else. The type-name table is interned here
  // because `type()` answers the same strings the VM's `typeName()` does. A
  // program that reads none of them emits none of this, so an image without
  // them keeps its imports (and its bytes) as before.
  std::size_t chrMalloc = 0;
  const bool usesCoreBuiltins =
      globals.lenSlot >= 0 || globals.typeSlot >= 0 || globals.ordSlot >= 0 || globals.chrSlot >= 0;
  // The type-name table also backs every string method's argument tail, so a
  // program that calls one of them emits it even without `type()`.
  const bool usesTypeTail =
      usesCoreBuiltins || !globals.mathSlots.empty() || chunkMentions(proto, "contains") ||
      chunkMentions(proto, "startsWith") ||
      chunkMentions(proto, "endsWith") || chunkMentions(proto, "indexOf") ||
      chunkMentions(proto, "repeat") || chunkMentions(proto, "substr") ||
      chunkMentions(proto, "replace") || chunkMentions(proto, "replaceFirst") ||
      chunkMentions(proto, "padStart") || chunkMentions(proto, "padEnd") ||
      chunkMentions(proto, "split");
  if (usesTypeTail) {
    TypeNames typeNames;
    typeNames.table = {
        {kTagNil, addString(e, blobs, "nil")},       {kTagBool, addString(e, blobs, "bool")},
        {kTagInt, addString(e, blobs, "int")},       {kTagFloat, addString(e, blobs, "float")},
        {kTagDouble, addString(e, blobs, "double")}, {kTagStr, addString(e, blobs, "string")},
        {kTagArray, addString(e, blobs, "array")},   {kTagMap, addString(e, blobs, "map")},
        {kTagRange, addString(e, blobs, "range")},   {kTagError, addString(e, blobs, "error")},
        {kTagFunc, addString(e, blobs, "function")},
    };
    typeNames.mapName = typeNames.table[7].second;
    typeNames.unknownName = addString(e, blobs, "unknown");
    typeNames.cstringName = addString(e, blobs, "cstring");
    typeNames.ptrName = addString(e, blobs, "ptr");
    emitTypeNameOf(e, rt.typeNameOf, typeNames);
  }
  if (usesCoreBuiltins) {
    emitTypeBuiltin(e, rt, rt.typeBody, rt.typeArity);
    emitLenBuiltin(e, rt, rt.lenBody, rt.lenArity);
    emitOrdBuiltin(e, rt, rt.ordBody, rt.ordArity, rt.ordSingleChar);
    chrMalloc = emitChrBuiltin(e, rt, rt.chrBody, rt.chrArity, rt.chrOutOfRange, rt.chrSurrogate);
  }

  // The libm-backed builtins, one body per name the program reads.
  std::vector<MathSpec> mathSpecs;
  std::vector<ExternalRef> mathRefs;
  for (const MathSpec& spec : std::initializer_list<MathSpec>{
           {"floor", "floor", 1, true, false, 0},
           {"ceil", "ceil", 1, true, false, 0},
           {"round", "round", 1, true, false, 0},
           {"sqrt", "sqrt", 1, false, true, 0},
           {"pow", "pow", 2, false, false, 0},
           {"sin", "sin", 1, false, false, 0},
           {"cos", "cos", 1, false, false, 0},
           {"tan", "tan", 1, false, false, 0},
           {"log", "log", 1, false, false, 0},
           {"exp", "exp", 1, false, false, 0},
       }) {
    const auto slot = globals.mathSlots.find(spec.name);
    if (slot == globals.mathSlots.end()) continue;
    MathSpec used = spec;
    used.body = e.newLabel();
    used.slot = slot->second;
    const Message arity = addMessage(e, blobs, std::string(spec.name) + "() expects " +
                                                      std::to_string(spec.arity) +
                                                      (spec.arity == 1 ? " argument" : " arguments"));
    // The type tail is concatenated, so it has to be a length-prefixed
    // `AotString`: `emitTypeFail` reads the length out of the first operand.
    const Message typePrefix =
        addStringMessage(e, blobs, std::string(spec.name) + "() expects a number argument, got '");
    const Message negative = addMessage(e, blobs, "sqrt() of a negative number");
    mathRefs.push_back(ExternalRef{emitMathBuiltin(e, rt, used, typePrefix, arity, negative),
                                   spec.symbol, true, RelocKind::Branch26});
    mathSpecs.push_back(used);
  }

  const Encoder::Label program = e.newLabel();
  e.bind(program);
  Plan plan;
  plan.rt = &rt;
  plan.globals = &globals.slot;
  plan.blobs = &blobs;
  std::vector<Arm64Function> functions;
  plan.functions = &functions;
  lowerProto(e, proto, plan, true, nullptr);

  const std::size_t mainOffset = e.offset();
  emitMain(e, globals, program, rt, mathSpecs);

  emitBlobs(e, blobs);
  e.finalize();

  Arm64Image image;
  image.text = e.code();
  image.mainOffset = mainOffset;
  image.exports = {ExportedSymbol{"main", mainOffset}};
  image.functions = std::move(functions);
  std::vector<ExternalRef> externals = {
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
      ExternalRef{charsMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{sliceCopyMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{replaceMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{replaceFirstMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{padStartMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{padEndMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{strFromBufMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{quoteMalloc, "malloc", true, RelocKind::Branch26},
  };
  if (usesUpper) externals.push_back(ExternalRef{upperMalloc, "malloc", true, RelocKind::Branch26});
  if (usesLower) externals.push_back(ExternalRef{lowerMalloc, "malloc", true, RelocKind::Branch26});
  if (usesCoreBuiltins)
    externals.push_back(ExternalRef{chrMalloc, "malloc", true, RelocKind::Branch26});
  externals.insert(externals.end(), mathRefs.begin(), mathRefs.end());
  externals.insert(externals.end(), externThunkRefs.begin(), externThunkRefs.end());
  image.externals = std::move(externals);
  return image;
}

}  // namespace arm64
