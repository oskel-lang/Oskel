#include "native/arm64_lower.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <array>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "native/arm64.h"
#include "native/builtin_catalogue.h"
#include "native/lower.h"
#include "native/messages.h"
#include "native/methods.h"
#include "native/random_bytes.h"
#include "native/value.h"
#include "platform.h"
#include "unicode_case.h"

namespace arm64 {
namespace {

constexpr int kRegFileBase = 19;         // x19 holds the register-file base
constexpr int kGlobalsBase = 22;         // x22 holds the globals-table base
constexpr int kMaxFileRegisters = 2047;  // kSlotSize * (n - 1) + kSlotPayload fits a scaled uoff

// x18 is never a scratch register: Darwin reserves it as the platform register,
// where libSystem keeps the thread pointer. An image that writes it runs
// correctly on Linux -- which leaves x18 free -- and corrupts every later libc
// call that needs TLS on macOS, which is how `emitFormatDouble`'s exponent loop
// shipped garbage doubles and a `malloc` crash on Apple Silicon only. The
// scratch registers are x9-x15 (caller-saved), x16/x17 (IP0/IP1) and, inside a
// helper that saved it, one of the callee-saved x19-x28 that is dead there.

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

// The `std.math` numeric builtins (PHASE 10.3f.4). `std/math.oskl` is plain
// Oskel over ten `native fn`s -- nine unary and `pow` -- plus the `double` and
// `panic` builtins, so seeding them is what makes the module build for this
// target; `abs`, `min`, `max` and `clamp` are ordinary functions there and
// follow for free.
//
// The unary nine differ only in the instruction or the libSystem symbol that
// computes them, so one emitter builds all of them from a descriptor. Four are
// exact ISA instructions (`fsqrt`, `frintm`, `frintp`, `frinta`); the other
// five are one host call, because WASM's host and the x86-64 image take the
// same values from libm and a hand-rolled series would diverge in the last bit.
enum class MathShape { Sqrt, Floor, Ceil, Round, Log, Exp, Sin, Cos, Tan };

struct MathBuiltin {
  const char* name;
  MathShape shape;
  const char* host;  // libSystem symbol, or null when the shape is an instruction
  Encoder::Label body;
  Message arity;         // "<name>() expects 1 argument"
  Message typePrefix;    // "<name>() expects a number argument, got '"
  std::size_t call = 0;  // the `bl` offset of `host`, for the ExternalRef
};

// The unary names, in the order `std/math.oskl` declares them.
constexpr const char* kMathNames[] = {"sqrt", "floor", "ceil", "round", "log",
                                      "exp",  "sin",   "cos",  "tan"};
constexpr std::size_t kMathNameCount = sizeof(kMathNames) / sizeof(kMathNames[0]);

MathShape mathShapeOf(const std::string& name) {
  if (name == "sqrt") return MathShape::Sqrt;
  if (name == "floor") return MathShape::Floor;
  if (name == "ceil") return MathShape::Ceil;
  if (name == "round") return MathShape::Round;
  if (name == "log") return MathShape::Log;
  if (name == "exp") return MathShape::Exp;
  if (name == "sin") return MathShape::Sin;
  if (name == "cos") return MathShape::Cos;
  return MathShape::Tan;
}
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
  Encoder::Label pcallBody;
  Encoder::Label call;
  Encoder::Label closure;  // AotClosure* oskel_closure(void* code, long arity, long upvalueCount)
  Encoder::Label cellNew;  // AotValue* oskel_cell_new(AotValue v)
  // The bound-method bodies a program that reads a method as a value needs,
  // keyed by `<family>.<name>`: created at the read site and emitted after the
  // protos, so a program that reads none keeps every byte.
  mutable std::map<std::string, Encoder::Label> methodValueBodies;
  Encoder::Label add;
  Encoder::Label sub;
  Encoder::Label mul;
  Encoder::Label div;
  Encoder::Label mod;
  Encoder::Label powOp;       // `**`
  Encoder::Label band;        // `&`
  Encoder::Label bor;         // `|`
  Encoder::Label bxor;        // `^`
  Encoder::Label shl;         // `<<`
  Encoder::Label shr;         // `>>`
  std::size_t powOpCall = 0;  // the `bl` offset of `pow`, for the ExternalRef
  Message shiftRange;         // "shift count must be between 0 and 63"
  // The operator-failure sentences, assembled at run time so a caught error
  // carries the VM's exact wording and the real type names.
  Message opFailPrefix;   // "unsupported operand types for '"
  Message opFailMid;      // "': '"
  Message opFailAnd;      // "' and '"
  Message opFailQuote;    // "'"
  Message cmpFailPrefix;  // "cannot compare '"
  Message cmpFailMid;     // "' with '"

  // The operator symbols the failure sentences quote.
  Message symPlus;
  Message symMinus;
  Message symStar;
  Message symSlash;
  Message symPercent;
  Message symStarStar;
  Message symAmp;
  Message symPipe;
  Message symCaret;
  Message symShl;
  Message symShr;
  Message symLt;
  Message symLte;
  Message symGt;
  Message symGte;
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
  Encoder::Label rangeBody;       // $range() builtin body
  Encoder::Label rangeFnBody;     // range() builtin body
  Encoder::Label rangeStr;        // AotString* oskel_range_str(AotRange*)
  Encoder::Label errorBody;       // error() builtin body
  Encoder::Label setClassBody;    // $setClass() builtin body
  Encoder::Label bindMethod;      // oskel_bind_method: a class method bound to its receiver
  Encoder::Label isErrorBody;     // isError()/$isError() builtin body
  Encoder::Label nonNullBody;     // $nonNull() builtin body
  Encoder::Label assertBody;      // assert() builtin body
  Encoder::Label assertEqBody;    // assertEq() builtin body
  Message assertEqArity;
  Encoder::Label assertEqExpected;  // ": expected "
  Encoder::Label assertEqGot;       // ", got "
  Encoder::Label assertionFailed;   // "assertion failed"
  Encoder::Label panicBody;       // panic() builtin body
  Encoder::Label reprBody;        // repr() builtin body
  Encoder::Label argsBody;        // args() builtin body
  Encoder::Label argsFrom;        // AotArray* oskel_args_from(long argc, char** argv)
  Message argsArity;              // "args() expects 0 arguments"
  Encoder::Label timeBody;        // time() builtin body
  Message timeArity;              // "time() expects 0 arguments"
  Encoder::Label platformBody;    // platform() builtin body
  Encoder::Label platformText;    // the target's OS name
  Message platformArity;          // "platform() expects 0 arguments"
  Encoder::Label archBody;        // arch() builtin body
  Encoder::Label archText;        // the target's architecture name
  Message archArity;              // "arch() expects 0 arguments"
  Encoder::Label memSizeBody;     // memSize() builtin body
  Message memSizeName;            // "hw.memsize" for macOS's sysctlbyname
  Message memSizeArity;           // "memSize() expects 0 arguments"
  Encoder::Label clockBody;       // clock() builtin body
  Encoder::Label monotonic;       // double oskel_monotonic(void)
  int clockId = 1;                // CLOCK_MONOTONIC: 1 on Linux, 6 on macOS
  Message clockArity;             // "clock() expects 0 arguments"
  Encoder::Label inputBody;       // input() builtin body
  Encoder::Label readLine;        // long oskel_read_line(char* buf, long cap)
  Message inputArity;             // "input() expects between 0 and 1 arguments"
  Encoder::Label exitBody;        // exit([code]) builtin body
  Message exitArity;              // "exit() expects between 0 and 1 arguments"
  Message exitType;               // "exit() expects an integer argument, got '"
  Encoder::Label writeBody;       // write(...) builtin body
  Encoder::Label eprintBody;      // eprint(...) builtin body
  // `random()`/`seed()`: the mt19937_64 generator, split into the four helpers a
  // draw needs, plus the two builtin bodies. The state is a C-heap block whose
  // pointer is cached in the hidden `randomStateSlot` global.
  Encoder::Label randomState;     // void* oskel_random_state(void)
  Encoder::Label randomNext;      // uint64_t oskel_random_next(void* state)
  Encoder::Label randomTwist;     // void oskel_random_twist(void* state)
  Encoder::Label randomSeedFn;    // void oskel_random_seed(void* state, uint64_t seed)
  Encoder::Label randomBody;      // random(...) builtin body
  Encoder::Label seedBody;        // seed(...) builtin body
  int randomStateSlot = -1;       // the hidden $randomState global, -1 when unused
  Message randomArity;            // random() expects between 0 and 2 arguments
  Message randomType;             // random() expects an integer argument, got '
  Message randomHigh;             // random() bound must be positive
  Message randomBounds;           // random() needs an upper bound greater than the lower bound
  Message randomOom;              // out of memory
  Message seedArity;              // seed() expects 1 argument
  Message seedType;               // seed() expects an integer argument, got '
  // `randomBytes(n)` (`std.crypto`): `n` bytes from the platform CSPRNG as a
  // fresh array of integers in `0..255`. It shares nothing with `random()`,
  // whose mt19937_64 stream is reproducible by contract.
  Encoder::Label randomBytesBody;  // randomBytes(n) builtin body
  Message randomBytesArity;        // "randomBytes() expects 1 argument"
  Message randomBytesType;         // "randomBytes() expects an integer count, got '"
  Message randomBytesNegative;     // "randomBytes() needs a non-negative count"
  Message randomBytesCap;          // "randomBytes() cannot return more than N bytes"
  Message randomBytesEntropy;      // "randomBytes() needs an entropy source, ..."
  Encoder::Label cErrnoBody;      // cErrno() builtin body
  Message cErrnoArity;
  Encoder::Label cSetErrnoBody;  // cSetErrno(code) builtin body
  Message cSetErrnoArity;
  Message cSetErrnoType;
  std::string errnoAccessor = "__errno_location";  // the target C library's accessor
  Encoder::Label doubleBitsBody;  // doubleBits() builtin body
  Encoder::Label bitsDoubleBody;  // bitsDouble() builtin body
  Encoder::Label floatBitsBody;   // floatBits() builtin body
  Encoder::Label bitsFloatBody;   // bitsFloat() builtin body
  Message doubleBitsArity;
  Message doubleBitsTypePrefix;
  Message bitsDoubleArity;
  Message bitsDoubleTypePrefix;
  Message floatBitsArity;
  Message floatBitsTypePrefix;
  Message bitsFloatArity;
  Message bitsFloatTypePrefix;

  // The pointer builtins: one body each, plus the sentences they share.
  Encoder::Label cstringBody;
  Encoder::Label bufferBody;
  Encoder::Label bufferPtrAtBody;
  Encoder::Label cstrBody;
  Encoder::Label cstrSourceBody;
  Encoder::Label byteLenBody;
  Encoder::Label loadByteBody;
  Encoder::Label storeByteBody;
  Encoder::Label intToPtrBody;
  Encoder::Label ptrToIntBody;
  Encoder::Label freeBody;
  Message cstringArity;
  Message cstringTypePrefix;
  Message bufferArity;
  Message bufferSizePrefix;
  Message bufferNegative;
  Message bufferPtrAtArity;
  Message bufferPtrAtValuePrefix;
  Message bufferPtrAtOffsetPrefix;
  Message bufferPtrAtNeedsBuffer;
  Message bufferPtrAtRange;
  Message bufferPtrAtFreed;
  Message cstrArity;
  Message cstrTypePrefix;
  Message cstrFreed;
  Message cstrSourceArity;
  Message cstrSourceTypePrefix;
  Message cstrSourceFreed;
  Message byteLenArity;
  Message byteLenTypePrefix;
  Message byteLenFreed;
  Message loadByteArity;
  Message loadByteValuePrefix;
  Message loadByteIndexPrefix;
  Message loadByteNeedsBuffer;
  Message loadByteIndexFragment;
  Message loadByteRangeSuffix;
  Message loadByteFreed;
  Message storeByteArity;
  Message storeByteValuePrefix;
  Message storeByteIndexPrefix;
  Message storeByteBytePrefix;
  Message storeByteNeedsBuffer;
  Message storeByteIndexFragment;
  Message storeByteRangeSuffix;
  Message storeByteByteRange;
  Message storeByteFreed;
  Message intToPtrArity;
  Message intToPtrPrefix;
  Message ptrToIntArity;
  Message ptrToIntPrefix;
  Message ptrToIntFreed;
  Message freeArity;
  Message freeTypePrefix;
  Message freeFreed;

  // The arena pair. An image has no bump arena to rewind -- it mallocs -- so
  // `arenaMark()` answers 0 and `arenaRelease` is a no-op, exactly the VM's.
  Encoder::Label arenaMarkBody;
  Encoder::Label arenaReleaseBody;
  Message arenaMarkArity;
  Message arenaReleaseArity;
  Message arenaReleaseType;
  // `$setClass` and the class-field sentence it makes possible.
  Message setClassArity;
  Message setClassMapPrefix;
  Message setClassNamePrefix;
  Message setClassMethodsPrefix;
  Message classFieldOpen;
  Message hasNoField;

  // `std.math`: one body per unary name the program reads, plus `pow` and the
  // `double()` conversion.
  std::vector<MathBuiltin> math;
  Encoder::Label powBody;
  Encoder::Label doubleBody;
  Message powArity;
  Message powTypePrefix;
  Message doubleArity;
  Message doubleTypePrefix;     // "cannot convert '"
  Message doubleTail;           // "' to double"
  Message doubleNonFiniteTail;  // "' to double (use inf, -inf or nan)"
  Message doubleEmpty;
  Message sqrtNegative;
  Message logNonPositive;
  Encoder::Label infText;       // "inf", for the accepted non-finite spellings
  Encoder::Label infinityText;  // "infinity"
  Encoder::Label nanText;       // "nan"
  Message badInPrefix;          // operator 'in' is not supported for '
  Message badInMid;             // ' and '
  Message badInTail;            // '
  Message strMembershipOperand;
  Message rangeIntType;
  Message unaryTypePrefix;      // unsupported unary operator for type
  Message insertRangePrefix;    // insert() index out of range (length
  Message removeAtRangePrefix;  // removeAt() index out of range (length
  Message closeParen;           // )
  Message rangeTooLarge;        // range is too large to convert to an array
  Message concatExpectsArray;   // concat() expects an array
  Message mergeExpectsMap;      // merge() expects a map
  Message reduceEmpty;          // reduce() of an empty array needs an initial value
  Message sumExpectsNumbers;     // sum() expects an array of numbers
  Message sortComparatorBool;    // sort comparator must return a bool
  Message panicArity;
  Message panicWord;
  std::size_t powCall = 0;
  std::size_t parseCall = 0;  // `strtod` for `double(string)`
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
  Encoder::Label mapHas;      // (AotMap*, AotString* key) -> x0 1/0: key present
  Encoder::Label mapClone;    // (AotMap*) -> x0 a plain copy of the entries
  Encoder::Label mapSet;      // void oskel_map_set(AotMap*, AotString*, long tag, long payload)
  Encoder::Label mapKey;      // (tag, payload) -> x0 AotString* literal/index key
  Encoder::Label mapKeyTyped;  // the same, type-tagged for a map method's key
  // "\x01" plus a type letter: the VM's canonicalMapKeyTyped prefixes.
  Message keyTypedNil;
  Message keyTypedFalse;
  Message keyTypedTrue;
  Message keyTypedInt;
  Message keyTypedFloat;
  Message keyTypedDouble;
  Message keyTypedOther;
  Message keyTypedColon;
  Encoder::Label contains;    // (needleTag, needlePay, hayTag, hayPay) -> x0 tag, x1 bool
  Encoder::Label arrayPush;   // (array, argc, window) -> x0 the array
  Encoder::Label arrayPop;    // (array) -> x0 tag, x1 payload
  Encoder::Label arrayShift;  // (array) -> x0 tag, x1 payload
  Encoder::Label arrayUnshift;   // (array, count, window) -> x0 the array
  Encoder::Label arrayInsert;    // (array, index, tag, payload) -> x0 the array
  Encoder::Label arrayRemoveAt;  // (array, index) -> x0 tag, x1 payload
  Encoder::Label arrayClear;     // (array) -> x0 the array
  Encoder::Label arrayIndexOf;   // (array, tag, payload) -> x0 the index, -1 absent
  Encoder::Label arrayJoin;      // (array, separator or 0) -> x0 AotString*
  Encoder::Label arraySlice;     // (array, hasStart, start, hasEnd, end) -> AotArray*
  Encoder::Label arrayClone;     // (array) -> a fresh array of the same items
  Encoder::Label arrayReversed;  // (array) -> a fresh array, opposite order
  Encoder::Label arrayReverse;   // (array) -> the same array, reversed in place
  Encoder::Label arrayConcat;    // (array, other) -> a fresh joined array
  Encoder::Label deepEqual;      // (aTag, aPay, bTag, bPay, depth) -> x0 1/0
  Encoder::Label arrayEqual;     // (array, array, depth) -> x0 1/0
  Encoder::Label mapEqual;       // (map, map, depth) -> x0 1/0
  Encoder::Label arrayMap;       // (array, fnTag, fnPayload) -> a fresh array
  Encoder::Label arrayFilter;    // (array, fnTag, fnPayload) -> the kept items
  Encoder::Label arrayEach;      // (array, fnTag, fnPayload) -> the receiver
  Encoder::Label arrayFind;      // (array, fnTag, fnPayload) -> the item or nil
  Encoder::Label arrayAnyAll;    // (array, fnTag, fnPayload, mode) -> 0/1
  Encoder::Label arrayReduce;
  Encoder::Label arraySum;
  Encoder::Label arraySort;
  Encoder::Label arraySorted;    // (array, fn, hasInit, initTag, initPay) -> value
  Encoder::Label mapDelete;      // (map, key) -> 1/0: the key was there
  Encoder::Label mapKeys;        // (map) -> an array of the keys
  Encoder::Label mapValues;      // (map) -> an array of the values
  Encoder::Label mapEntries;     // (map) -> an array of [key, value] pairs
  Encoder::Label mapClear;       // (map) -> the map
  Encoder::Label mapMerge;       // (map, other) -> the map
  Encoder::Label rangeToArray;   // (range) -> an array of the integers
  Encoder::Label strEq;       // long oskel_string_equal(AotString* a, AotString* b)
  Encoder::Label concat;      // (aTag, aStr, bTag, bStr) -> x0 tag, x1 AotString*
  // The growable string builder `join` and the container renderer append into,
  // so a large join or `str`/`repr` of a container is linear rather than
  // quadratic (the x86-64 `sbNew`/`sbAppend` pair, on the host heap).
  Encoder::Label sbNew;       // AotStringBuilder* oskel_sb_new(void)
  Encoder::Label sbAppend;    // void oskel_sb_append(AotStringBuilder* sb, AotString* s)
  Encoder::Label sbFinish;    // AotString* oskel_sb_finish(AotStringBuilder* sb)
  Encoder::Label utf8Length;  // long oskel_utf8_length(AotString* s)
  Encoder::Label stringIndex;      // (AotString* s, long i) -> x0 AotString*
  Encoder::Label stringStep;       // (AotString* s, long at) -> x0 nextAt| -1, x1 AotString*
  Encoder::Label stringCompare;    // (AotString* a, AotString* b) -> x0 -1/0/1
  Encoder::Label strFind;          // (AotString* hay, AotString* needle) -> x0 offset|-1
  Encoder::Label strFindFrom;      // (hay, needle, start) -> x0 offset|-1
  Encoder::Label strSliceCopy;     // (text, start, end) -> AotString*
  Encoder::Label encodeCodePoint;  // (dest, code point) -> bytes written
  Encoder::Label strContains;      // (hay, needle) -> x0 tag, x1 bool
  Encoder::Label strStartsWith;
  Encoder::Label strEndsWith;
  Encoder::Label strIndexOf;
  Encoder::Label strByteAt;       // (s, index) -> (tag Int, byte)
  Encoder::Label strByteIndexOf;  // (s, byte, start) -> (tag Int, offset|-1)
  Encoder::Label strByteSlice;    // (s, start, end) -> (tag Str, AotString*)
  Encoder::Label strParseIntAt;   // (text, offset) -> x0 tag, x1 payload
  Encoder::Label strParseDoubleAt;  // (text, offset) -> x0 tag, x1 payload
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
  Message assignIndexFail;
  Message setFieldFail;
  Message iterateFail;
  Message typeOpen;
  Message hasNoMember;
  Message quoteClose;
  Message arrayIndexOpen;
  Message stringIndexOpen;
  Message outOfRangeMid;
  // The `stack trace:` block, interned only when the image carries a path.
  Message traceHeader;
  Message traceAt;
  Message traceOpen;
  Message traceClose;
  Message traceMoreOpen;
  Message traceMoreClose;
  int traceTopSlot = -1;
  int traceRingSlot = -1;
  int traceFramesSlot = -1;
  Message lenMember;
  Message indexTypeFail;
  Message keyValuePrefix;
  Message strBoundsFail;
  Message methodUnsupported;
  Message repeatNegative;
  Message byteAtIndexOutOfRange;
  Message byteIndexOfByteInRange;
  Message repeatLarge;
  Message parseIntAtOutOfRange;
  Message parseIntAtNoDigits;
  Message parseIntAtCannotConvert;
  Message parseDoubleAtOutOfRange;
  Message parseDoubleAtNoNumber;
  Message parseDoubleAtCannotConvert;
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
  Message rangeArity;
  Message rangeBounds;
  Message rangeFnArity;
  Message rangeFnStart;
  Message rangeFnEnd;
  Message oomText;
  Message errorArity;
  Message errorCodeType;
  Message isErrorArity;
  Message nonNullArity;
  Message nonNullFailed;
  Message assertArity;
  Message assertFailed;
  Message reprArity;

  Encoder::Label intBody;
  Encoder::Label floatBody;
  Encoder::Label boolBody;
  Message intArity;
  Message floatArity;
  Message boolArity;
  Message cannotConvertPrefix;  // "cannot convert '"
  Message toIntTail;            // "' to int"
  Message toFloatTail;          // "' to float"
  Message toFloatRangeTail;     // "' to float (out of range)"
  Message toFloatSpellingTail;  // "' to float (use inf, -inf or nan)"
  Message emptyToInt;
  Message emptyToFloat;
  Message nonFiniteToInt;
  Message intOutOfRange;
  Message msgExternType;
  Message msgOom;

  // Source positions (PHASE 10.3g). `oskel_fail` prints `oskel: FILE:LINE:COL: `
  // before the message. The blobs and the two slots exist only when the image
  // carries a path, so `--no-source-positions` keeps the image byte for byte.
  int sourceLineSlot = -1;
  int sourceColSlot = -1;
  // The hidden global holding the innermost `pcall` record, or -1. The error
  // sink reads it to hand a message to the handler instead of the process.
  int pcallSlot = -1;
  Message pcallArity;        // "pcall() expects a function as its first argument"
  Message textOskelPrefix;   // "oskel: "
  Message textColon;         // ":"
  Message textPositionTail;  // ": "
  Message textNewline;       // "\n"
  Message textPath;          // the program's path
};

struct Plan {
  const Runtime* rt = nullptr;
  const std::unordered_map<std::string, int>* globals = nullptr;
  std::vector<Encoder::Label>* stringLabels = nullptr;
  std::vector<Blob>* blobs = nullptr;
  std::vector<Arm64Function>* functions = nullptr;
  // The two hidden globals `oskel_fail` reads for its position prefix; -1 when
  // the image carries no source path (PHASE 10.3g).
  int sourceLineSlot = -1;
  int sourceColSlot = -1;
};

// True when the program builds a class, which is what makes a map a possible
// class instance: the binder and the class-field sentence are emitted only then,
// so a program without one keeps its bytes.
bool planHasClasses(const Plan& plan) {
  return plan.globals != nullptr && plan.globals->count("$setClass") != 0;
}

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
  int rangeSlot = -1;
  int rangeFnSlot = -1;
  int errorSlot = -1;
  int isErrorSlot = -1;
  int dollarIsErrorSlot = -1;
  int nonNullSlot = -1;
  int assertSlot = -1;
  int assertEqSlot = -1;
  int panicSlot = -1;
  int reprSlot = -1;
  int pcallSlot = -1;
  int argsSlot = -1;
  int timeSlot = -1;
  int platformSlot = -1;
  int archSlot = -1;
  int memSizeSlot = -1;
  int clockSlot = -1;
  int inputSlot = -1;
  int exitSlot = -1;
  int writeSlot = -1;
  int eprintSlot = -1;
  int randomSlot = -1;
  int seedSlot = -1;
  int randomBytesSlot = -1;
  int randomStateSlot = -1;
  // The monotonic reading `clock()` subtracts from, captured at entry.
  int clockOriginSlot = -1;
  int cErrnoSlot = -1;
  int cSetErrnoSlot = -1;
  // The raw `(argc, argv)` `main` received, reserved only when `args` is read.
  int argsArgcSlot = -1;
  int argsArgvSlot = -1;

  int intSlot = -1;
  int floatSlot = -1;
  int boolSlot = -1;
  std::array<int, kMathNameCount> mathSlots;
  int powSlot = -1;
  int doubleSlot = -1;
  int doubleBitsSlot = -1;
  int bitsDoubleSlot = -1;
  int floatBitsSlot = -1;
  int bitsFloatSlot = -1;
  // Reserved after every user global when the image carries a source path.
  int sourceLineSlot = -1;
  int sourceColSlot = -1;
  int traceTopSlot = -1;
  int traceRingSlot = -1;
  int traceFramesSlot = -1;

  // The pointer builtins (`std.mem`'s handle surface).
  int cstringSlot = -1;
  int bufferSlot = -1;
  int bufferPtrAtSlot = -1;
  int cstrSlot = -1;
  int cstrSourceSlot = -1;
  int byteLenSlot = -1;
  int loadByteSlot = -1;
  int storeByteSlot = -1;
  int intToPtrSlot = -1;
  int ptrToIntSlot = -1;
  int freeSlot = -1;
  int setClassSlot = -1;
  int arenaMarkSlot = -1;
  int arenaReleaseSlot = -1;

  GlobalPlan() { mathSlots.fill(-1); }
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

// True when a chunk (or a child) has a key/value `for k, v in ...` loop: the
// ITER lowering then needs the type-name table for the rejection message.
bool hasKeyValueIteration(const Bytecode& proto) {
  for (const Instruction& ins : proto.code) {
    if (ins.op == OpCode::ITER && ins.d >= 0) return true;
  }
  for (const auto& child : proto.children) {
    if (hasKeyValueIteration(*child)) return true;
  }
  return false;
}

// `**` is the one operator whose helper calls into libSystem (`pow`), so it is
// emitted only for a program that uses it: an image without it keeps the
// import set it had, exactly like a builtin a program never reads.
bool usesPowerOperator(const Bytecode& proto) {
  for (const Instruction& ins : proto.code) {
    if (ins.op == OpCode::POW) return true;
  }
  for (const auto& child : proto.children) {
    if (usesPowerOperator(*child)) return true;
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
// `base` says whether the caller still holds the globals table in x22: a helper
// that uses x22 as scratch passes `false`, and the message then travels with no
// source position instead of dereferencing the clobbered register.
// Where a failure site finds the globals base. Program code and a leaf helper
// still hold it in `x22`; a helper body that reuses `x22` as scratch reads the
// value its prologue saved, which is what lets the failure name its source
// position -- and lets a `pcall` handler find its record -- from inside a
// method. `stp x21, x22, [sp, #-16]!` is the second push after `x29` is set, so
// the pair lands with `x21` at `[x29-32]` and `x22` at `[x29-24]`.
constexpr int kBaseFrame = -2;
void emitFrameBase(Encoder& e, int reg) {
  e.subImm(reg, 29, 24);
  e.ldrUoff(reg, reg, 0);
}
void emitFailCall(Encoder& e, Encoder::Label fail, const Message& message, bool base = true) {
  e.adrLong(0, message.label);
  e.movImm64(1, message.text.size());
  if (base) {
    e.movReg(2, kGlobalsBase);
  } else {
    emitFrameBase(e, 2);
  }
  e.b(fail);
}

// The arity guard keeps the caller's count in x1; move it out of the way before
// the message pointer and length take x0/x1, then tail-call the helper that
// appends `, got N`.
void emitArityFailCall(Encoder& e, Encoder::Label arityFail, const Message& message,
                       bool base = true) {
  e.movReg(2, 1);
  e.adrLong(0, message.label);
  e.movImm64(1, message.text.size());
  if (base) {
    e.movReg(3, kGlobalsBase);
  } else {
    emitFrameBase(e, 3);
  }
  e.b(arityFail);
}

// A method's own arity failure: the prefix names the method and the expected
// count, and the shared body appends `, got N`.
void emitMethodArityFail(Encoder& e, const Runtime& rt, int argc, const Message& message,
                         bool base = true) {
  e.movImm64(2, static_cast<std::uint64_t>(argc));
  e.adrLong(0, message.label);
  e.movImm64(1, message.text.size());
  if (base) {
    e.movReg(3, kGlobalsBase);
  } else {
    emitFrameBase(e, 3);
  }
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
// `unsupported operand types for 'OP': 'A' and 'B'` and its `cannot compare`
// sibling, assembled from the operands in x0:1 (left) and x2:3 (right) and then
// raised. `glue` and `op` are optional pieces, and `swap` names the right
// operand first -- the VM's `lessThan(b, a)` wording for `>` and `<=`.
// The sentence a two-operand failure reports, built from its tail so each piece
// is one `concat`: quote, right name, `between`, left name, `mid`, operator,
// prefix. `cannot compare 'A' with 'B'` passes `between` and nothing else;
// `unsupported operand types for 'OP': 'A' and 'B'` adds `mid` and the operator.
void emitTypePairFail(Encoder& e, const Runtime& rt, const Message& prefix, const Message& between,
                      const Message* mid, const Message* op, bool swap) {
  const std::uint32_t first = swap ? 16 : 0;
  const std::uint32_t second = swap ? 0 : 16;
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 48);
  e.strUoff(0, 31, 0);
  e.strUoff(1, 31, 8);
  e.strUoff(2, 31, 16);
  e.strUoff(3, 31, 24);
  e.ldrUoff(0, 31, second);
  e.ldrUoff(1, 31, second + 8);
  e.bl(rt.typeNameOf);
  e.movReg(1, 0);
  e.adrLong(3, rt.opFailQuote.label);
  e.bl(rt.concat);
  e.movReg(20, 1);
  e.adrLong(1, between.label);
  e.movReg(3, 20);
  e.bl(rt.concat);
  e.movReg(20, 1);
  e.ldrUoff(0, 31, first);
  e.ldrUoff(1, 31, first + 8);
  e.bl(rt.typeNameOf);
  e.movReg(1, 0);
  e.movReg(3, 20);
  e.bl(rt.concat);
  e.movReg(20, 1);
  if (mid != nullptr) {
    e.adrLong(1, mid->label);
    e.movReg(3, 20);
    e.bl(rt.concat);
    e.movReg(20, 1);
  }
  if (op != nullptr) {
    e.adrLong(1, op->label);
    e.movReg(3, 20);
    e.bl(rt.concat);
    e.movReg(20, 1);
  }
  e.adrLong(1, prefix.label);
  e.movReg(3, 20);
  e.bl(rt.concat);
  e.movReg(20, 1);
  // An AotString carries its bytes inline, so the message starts at `+8`.
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.ldrUoff(1, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));
  emitFrameBase(e, 2);
  e.b(rt.fail);
}

void emitNumericBinary(Encoder& e, Encoder::Label label, const Runtime& rt, const Message& op,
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
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &op, false);
}

void emitDiv(Encoder& e, const Runtime& rt, const Message& op) {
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
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &op, false);
  e.bind(zero);
  emitFailCall(e, rt.fail, rt.divZero);
}

// `%` on a float/double calls libSystem's `fmod`, which is `std::fmod` (the
// truncated remainder, sign of the dividend). The rank has to survive the call,
// so it is parked in x19 and the helper keeps a frame.
std::size_t emitMod(Encoder& e, const Runtime& rt, const Message& op) {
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
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &op, false);
  e.bind(zero);
  emitFailCall(e, rt.fail, rt.divZero);
  return fmodCall;
}

// The VM lowers `<=` to `!lessThan(b, a)` and `>=` to `!lessThan(a, b)`, so an
// unordered pair answers true for those two (the same quirk the x86-64 backend
// reproduces with `setae`). `MI` is the ordered less-than and `PL` its negation.
void emitCompare(Encoder& e, Encoder::Label label, const Runtime& rt, Encoder::Cond cond) {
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
  // `>` and `<=` are the VM's `lessThan(b, a)`, so their sentence names the
  // right operand first.
  emitTypePairFail(e, rt, rt.cmpFailPrefix, rt.cmpFailMid, nullptr, nullptr,
                   cond == Encoder::Gt || cond == Encoder::Le);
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
  Encoder::Label rangeCase = e.newLabel();
  Encoder::Label errorCase = e.newLabel();
  Encoder::Label containerCase = e.newLabel();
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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, errorCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, nilCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, numericCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, numericCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, rangeCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, containerCase);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, containerCase);
  e.b(unsupported);

  // Two containers of the same tag compare element by element. `eq` is a leaf
  // with no frame of its own, so the call needs the link register parked.
  e.bind(containerCase);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.movz(5, 0);
  e.bl(rt.deepEqual);
  e.cmpImm(0, 0);
  e.cset(1, cond == Encoder::Eq ? Encoder::Ne : Encoder::Eq);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(valueCase);
  e.cmpReg(1, 3);
  e.cset(1, cond);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

  // An error compares structurally, like the VM: the code first, then the
  // message text. Comparing the payload addresses made two `error("a", 0)`
  // values unequal.
  e.bind(errorCase);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.ldrUoff(10, 3, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  // The message comparison is the string one, in place.
  e.ldrUoff(1, 1, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.ldrUoff(3, 3, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.b(strCase);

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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, scalarPair);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, scalarPair);
  e.b(notEqual);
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
  e.cmpImm(2, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, notEqual);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, notEqual);
  e.b(notEqual);

  // A range is a value: two ranges are equal when their bounds and their
  // inclusivity match, the structural rule the hosted `Range` and the x86-64
  // runtime use (a fresh header per `..` makes identity useless).
  e.bind(rangeCase);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.ldrUoff(10, 3, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.ldrUoff(10, 3, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.ldrUoff(10, 3, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, notEqual);
  e.movz(1, cond == Encoder::Eq ? 1 : 0);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.ret();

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

void emitTypeFail(Encoder& e, const Runtime& rt, int tagReg, int payloadReg, const Message& prefix,
                  int baseReg = kBaseFrame);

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
  emitTypeFail(e, rt, 0, 1, rt.unaryTypePrefix, kGlobalsBase);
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
  emitTypeFail(e, rt, 0, 1, rt.unaryTypePrefix, kGlobalsBase);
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
  // `cannot call a value of type '<t>'`: the callee's tag and payload are
  // still in x0/x1, and the VM's sentence is the one `pcall` observes. This
  // body saves no base of its own -- x22 is scratch here -- so the failure
  // names no position; a fused call site raises the same sentence itself,
  // where the base is still the program's.
  emitTypeFail(e, rt, 0, 1, rt.notCallable, -1);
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
  Encoder::Label printRange = e.newLabel();
  Encoder::Label printError = e.newLabel();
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
  e.adrLong(1, space.label);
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
  e.cmpImm(0, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, printRange);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, printError);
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
  e.adrLong(1, newline.label);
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
  e.adrLong(1, ptrText.label);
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

  // An error value prints its message bare, the VM's `print(error("x"))`.
  e.bind(printError);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.ldrUoff(2, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(1, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  // A range renders `1..3`/`1..=3` through the shared helper, which builds the
  // text from the two bounds with `int_str` and `concat`.
  e.bind(printRange);
  e.movReg(0, 1);
  e.bl(rt.rangeStr);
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
  e.adrLong(1, trueText.label);
  e.movImm64(2, trueText.text.size());
  e.b(printLiteral);
  e.bind(printFalse);
  e.adrLong(1, falseText.label);
  e.movImm64(2, falseText.text.size());
  e.bind(printLiteral);
  e.movz(0, 1);
  e.bl(rt.write);
  e.b(next);

  e.bind(printNil);
  e.adrLong(1, nilText.label);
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
  e.adrLong(1, fnText.label);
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
  Encoder::Label isRange = e.newLabel();
  Encoder::Label isError = e.newLabel();
  Encoder::Label build = e.newLabel();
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
  e.stpPre(23, 24, 31, -2);  // the copy loop's source and destination
  e.subImm(31, 31, 96);      // the number buffer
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
  e.cmpImm(20, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, isRange);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, isError);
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
  e.adrLong(1, trueText.label);
  e.movImm64(2, trueText.text.size());
  e.b(build);
  e.bind(boolFalse);
  e.adrLong(1, falseText.label);
  e.movImm64(2, falseText.text.size());
  e.b(build);

  e.bind(isNil);
  e.adrLong(1, nilText.label);
  e.movImm64(2, nilText.text.size());
  e.b(build);

  e.bind(isFunc);
  e.ldrUoff(9, 21, 24);
  e.cbz(9, funcPlain);
  e.ldrUoff(2, 9, 0);
  e.addImm(1, 9, 8);
  e.b(build);
  e.bind(funcPlain);
  e.adrLong(1, fnText.label);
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
  e.adrLong(1, ptrText.label);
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

  // An error value's text is its message, shared rather than copied.
  e.bind(isError);
  e.ldrUoff(1, 21, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);

  // A range renders `1..3`/`1..=3`; the helper answers the whole text.
  e.bind(isRange);
  e.movReg(0, 21);
  e.bl(rt.rangeStr);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);

  // Copy `(x1, x2)` into a fresh `AotString` and answer `(Str, string)`.
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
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
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(arityFail);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.toStrBad, false);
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
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failNotSliceable);
  emitFailCall(e, rt.fail, notSliceable, false);
  for (const auto& entry : recvFails) {
    e.bind(entry.first);
    emitFailCall(e, rt.fail, entry.second, false);
  }
  e.bind(failStartInt);
  emitFailCall(e, rt.fail, startInt, false);
  e.bind(failEndInt);
  emitFailCall(e, rt.fail, endInt, false);
  e.bind(failStepInt);
  emitFailCall(e, rt.fail, stepInt, false);
  e.bind(failStepZero);
  emitFailCall(e, rt.fail, stepZero, false);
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

// x0 = receiver, x1 = byte offset -> (x0 tag Int, x1 byte). The offset is a
// *byte* offset, like every `byte*` accessor, and the VM's sentence is the one
// `pcall` observes.
void emitStringByteAt(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);  // receiver
  e.movReg(20, 1);  // index
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  Encoder::Label outOfRange = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.movz(9, 0);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 21);
  e.bCond(Encoder::Ge, outOfRange);
  e.addImm(10, 19, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(10, 10, 20);
  e.ldrb(11, 10, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 11);
  e.b(done);
  e.bind(outOfRange);
  emitFailCall(e, rt.fail, rt.byteAtIndexOutOfRange);
  e.bind(done);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// x0 = receiver, x1 = byte, x2 = start -> (x0 tag Int, x1 offset or -1). A byte
// outside 0..255 fails; a start below zero counts from zero and one at or past
// the end answers -1, both as the VM answers them.
void emitStringByteIndexOf(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);  // receiver
  e.movReg(20, 1);  // byte
  e.movReg(21, 2);  // start
  Encoder::Label badByte = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label notFound = e.newLabel();
  e.movz(9, 0);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, badByte);
  e.movz(9, 255);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Gt, badByte);
  e.movz(9, 0);
  Encoder::Label startOk = e.newLabel();
  e.cmpReg(21, 9);
  e.bCond(Encoder::Ge, startOk);
  e.movReg(21, 9);
  e.bind(startOk);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, notFound);
  e.addImm(9, 19, static_cast<std::uint32_t>(kAotStringDataOffset));
  Encoder::Label scan = e.newLabel();
  Encoder::Label found = e.newLabel();
  e.bind(scan);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, notFound);
  e.addReg(10, 9, 21);
  e.ldrb(11, 10, 0);
  e.cmpReg(11, 20);
  e.bCond(Encoder::Eq, found);
  e.addImm(21, 21, 1);
  e.b(scan);
  e.bind(found);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 21);
  e.b(done);
  e.bind(notFound);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movImm64(1, static_cast<std::uint64_t>(-1));
  e.b(done);
  e.bind(badByte);
  emitFailCall(e, rt.fail, rt.byteIndexOfByteInRange);
  e.bind(done);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// x0 = receiver, x1 = start, x2 = end -> (x0 tag Str, x1 AotString*). The bounds
// clamp instead of failing, exactly as the VM's `byteSlice` does, and the copy
// is the one `strSliceCopy` already performs.
void emitStringByteSlice(Encoder& e, const Runtime& rt, Encoder::Label label) {
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.movReg(19, 0);  // receiver
  e.movReg(20, 1);  // start
  e.movReg(21, 2);  // end
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(9, 0);
  Encoder::Label startNotNegative = e.newLabel();
  Encoder::Label startNotPastEnd = e.newLabel();
  e.cmpReg(20, 9);
  e.bCond(Encoder::Ge, startNotNegative);
  e.movReg(20, 9);
  e.bind(startNotNegative);
  e.cmpReg(20, 22);
  e.bCond(Encoder::Le, startNotPastEnd);
  e.movReg(20, 22);
  e.bind(startNotPastEnd);
  Encoder::Label endNotNegative = e.newLabel();
  Encoder::Label endNotPastEnd = e.newLabel();
  e.cmpReg(21, 9);
  e.bCond(Encoder::Ge, endNotNegative);
  e.movReg(21, 9);
  e.bind(endNotNegative);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Le, endNotPastEnd);
  e.movReg(21, 22);
  e.bind(endNotPastEnd);
  Encoder::Label endNotBeforeStart = e.newLabel();
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, endNotBeforeStart);
  e.movReg(21, 20);
  e.bind(endNotBeforeStart);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.movReg(2, 21);
  e.bl(rt.strSliceCopy);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// Copies `[offset, end)` of the `AotString` in x19 into a NUL-terminated block
// at the top of the stack, leaving the block in x24, its size in x26 and the
// slice length in x27. `strtoll`/`strtod` need a terminator and an `AotString`
// carries its length instead, so the parsers below run on a copy.
void emitParseAtCopySlice(Encoder& e) {
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.subReg(27, 21, 20);  // the slice length
  e.addImm(9, 27, 1);
  e.addImm(9, 9, 15);
  e.lsrImm(9, 9, 4);
  e.lslImm(9, 9, 4);
  e.addImm(26, 9, 16);  // size: the block, rounded up, plus the end pointer
  e.neg(9, 26);
  e.addSpReg(9);
  e.addImm(24, 31, 0);  // `mov x24, sp` is `add x24, sp, #0`
  e.movz(25, 0);
  e.bind(copyLoop);
  e.cmpReg(25, 27);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(12, 10, 20);  // data + offset
  e.addReg(12, 12, 25);
  e.ldrb(11, 12, 0);
  e.addReg(13, 24, 25);
  e.strb(11, 13, 0);
  e.addImm(25, 25, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.addReg(13, 24, 27);
  e.movz(11, 0);
  e.strb(11, 13, 0);
}

// x0 = string, x1 = offset -> (x0 tag, x1 payload). The VM's `parseIntAt` scans
// `[+-]?[0-9]+` from the offset, reports "no digits at offset" when the first
// character is not one, and parses the slice with `strtoll`; an out-of-range
// value is the VM's "cannot convert this string to int".
void emitStringParseIntAt(Encoder& e, const Runtime& rt, Encoder::Label label,
                          std::vector<ExternalRef>& refs) {
  Encoder::Label failRange = e.newLabel();
  Encoder::Label failDigits = e.newLabel();
  Encoder::Label failConvert = e.newLabel();
  Encoder::Label failTrailing = e.newLabel();
  Encoder::Label sign = e.newLabel();
  Encoder::Label signDone = e.newLabel();
  Encoder::Label scan = e.newLabel();
  Encoder::Label stopScan = e.newLabel();

  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                       // text
  e.movReg(20, 1);                                                       // offset
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // len
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, failRange);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Ge, failRange);
  e.addImm(10, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // data
  e.movReg(21, 20);                                                    // i
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '+');
  e.bCond(Encoder::Eq, sign);
  e.cmpImm(11, '-');
  e.bCond(Encoder::Ne, signDone);
  e.bind(sign);
  e.addImm(21, 21, 1);
  e.bind(signDone);
  e.movReg(23, 21);  // the digits start
  e.bind(scan);
  e.cmpReg(21, 9);
  e.bCond(Encoder::Ge, stopScan);
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '0');
  e.bCond(Encoder::Lt, stopScan);
  e.cmpImm(11, '9');
  e.bCond(Encoder::Gt, stopScan);
  e.addImm(21, 21, 1);
  e.b(scan);
  e.bind(stopScan);
  e.cmpReg(21, 23);
  e.bCond(Encoder::Eq, failDigits);

  emitParseAtCopySlice(e);
  // `strtoll` leaves `errno` alone on success, so it has to be cleared first:
  // an `ERANGE` from an earlier failure would read as this call's own.
  refs.push_back(ExternalRef{e.blExternal(), rt.errnoAccessor, true, RelocKind::Branch26});
  e.movz(9, 0);
  e.strb(9, 0, 0);
  e.strb(9, 0, 1);
  e.strb(9, 0, 2);
  e.strb(9, 0, 3);
  e.movReg(0, 24);
  e.addReg(1, 24, 26);
  e.subImm(1, 1, 16);
  e.movz(2, 10);
  refs.push_back(ExternalRef{e.blExternal(), "strtoll", true, RelocKind::Branch26});
  e.movReg(28, 0);  // the parsed value
  refs.push_back(ExternalRef{e.blExternal(), rt.errnoAccessor, true, RelocKind::Branch26});
  e.ldrb(9, 0, 0);
  e.cmpImm(9, 34);  // ERANGE
  e.bCond(Encoder::Eq, failConvert);
  e.addReg(9, 24, 26);
  e.subImm(9, 9, 16);
  e.ldrUoff(10, 9, 0);
  e.addReg(11, 24, 27);
  e.cmpReg(10, 11);
  e.bCond(Encoder::Ne, failTrailing);
  e.addSpReg(26);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 28);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(failRange);
  emitFailCall(e, rt.fail, rt.parseIntAtOutOfRange);
  e.bind(failDigits);
  emitFailCall(e, rt.fail, rt.parseIntAtNoDigits);
  e.bind(failConvert);
  emitFailCall(e, rt.fail, rt.parseIntAtCannotConvert);
  e.bind(failTrailing);
  emitFailCall(e, rt.fail, rt.parseIntAtNoDigits);
}

// x0 = string, x1 = offset -> (x0 tag, x1 payload). The VM's `parseDoubleAt`
// scans `[+-]?digits[.digits][e[+-]digits]` -- a `.` counts only when a digit
// follows it and an `e` only when a digit closes its exponent -- and parses the
// slice with `strtod`; `ERANGE` and a non-finite result are the VM's "cannot
// convert this string to double".
void emitStringParseDoubleAt(Encoder& e, const Runtime& rt, Encoder::Label label,
                             std::vector<ExternalRef>& refs) {
  Encoder::Label failRange = e.newLabel();
  Encoder::Label failNumber = e.newLabel();
  Encoder::Label failConvert = e.newLabel();
  Encoder::Label sign = e.newLabel();
  Encoder::Label signDone = e.newLabel();
  Encoder::Label scan = e.newLabel();
  Encoder::Label stopScan = e.newLabel();
  Encoder::Label fractionDone = e.newLabel();
  Encoder::Label fractionLoop = e.newLabel();
  Encoder::Label exponent = e.newLabel();
  Encoder::Label expSign = e.newLabel();
  Encoder::Label expAfterSign = e.newLabel();
  Encoder::Label expScan = e.newLabel();
  Encoder::Label expScanned = e.newLabel();
  Encoder::Label expDone = e.newLabel();

  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  e.movReg(19, 0);                                                       // text
  e.movReg(20, 1);                                                       // offset
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));  // len
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, failRange);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Ge, failRange);
  e.addImm(10, 19, static_cast<std::uint32_t>(kAotStringDataOffset));  // data
  e.movReg(21, 20);                                                    // i
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '+');
  e.bCond(Encoder::Eq, sign);
  e.cmpImm(11, '-');
  e.bCond(Encoder::Ne, signDone);
  e.bind(sign);
  e.addImm(21, 21, 1);
  e.bind(signDone);
  e.movReg(23, 21);  // the digits start
  e.bind(scan);
  e.cmpReg(21, 9);
  e.bCond(Encoder::Ge, stopScan);
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '0');
  e.bCond(Encoder::Lt, stopScan);
  e.cmpImm(11, '9');
  e.bCond(Encoder::Gt, stopScan);
  e.addImm(21, 21, 1);
  e.b(scan);
  e.bind(stopScan);
  e.cmpReg(21, 23);
  e.bCond(Encoder::Eq, failNumber);

  // A `.` is part of the number only when a digit stands right after it.
  e.addImm(9, 21, 1);
  e.ldrUoff(13, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(9, 13);
  e.bCond(Encoder::Ge, fractionDone);
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '.');
  e.bCond(Encoder::Ne, fractionDone);
  e.addReg(12, 10, 9);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '0');
  e.bCond(Encoder::Lt, fractionDone);
  e.cmpImm(11, '9');
  e.bCond(Encoder::Gt, fractionDone);
  e.addImm(21, 21, 2);
  e.bind(fractionLoop);
  e.ldrUoff(13, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(21, 13);
  e.bCond(Encoder::Ge, fractionDone);
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '0');
  e.bCond(Encoder::Lt, fractionDone);
  e.cmpImm(11, '9');
  e.bCond(Encoder::Gt, fractionDone);
  e.addImm(21, 21, 1);
  e.b(fractionLoop);
  e.bind(fractionDone);

  // An exponent counts only when at least one digit follows its sign.
  e.ldrUoff(13, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(21, 13);
  e.bCond(Encoder::Ge, expDone);
  e.addReg(12, 10, 21);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, 'e');
  e.bCond(Encoder::Eq, exponent);
  e.cmpImm(11, 'E');
  e.bCond(Encoder::Ne, expDone);
  e.bind(exponent);
  e.addImm(9, 21, 1);
  e.cmpReg(9, 13);
  e.bCond(Encoder::Ge, expDone);
  e.addReg(12, 10, 9);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '+');
  e.bCond(Encoder::Eq, expSign);
  e.cmpImm(11, '-');
  e.bCond(Encoder::Ne, expAfterSign);
  e.bind(expSign);
  e.addImm(9, 9, 1);
  e.bind(expAfterSign);
  e.movReg(23, 9);  // the exponent digits start
  e.bind(expScan);
  e.ldrUoff(13, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cmpReg(9, 13);
  e.bCond(Encoder::Ge, expScanned);
  e.addReg(12, 10, 9);
  e.ldrb(11, 12, 0);
  e.cmpImm(11, '0');
  e.bCond(Encoder::Lt, expScanned);
  e.cmpImm(11, '9');
  e.bCond(Encoder::Gt, expScanned);
  e.addImm(9, 9, 1);
  e.b(expScan);
  e.bind(expScanned);
  e.cmpReg(9, 23);
  e.bCond(Encoder::Eq, expDone);  // no exponent digits: the `e` is not consumed
  e.movReg(21, 9);
  e.bind(expDone);

  emitParseAtCopySlice(e);
  refs.push_back(ExternalRef{e.blExternal(), rt.errnoAccessor, true, RelocKind::Branch26});
  e.movz(9, 0);
  e.strb(9, 0, 0);
  e.strb(9, 0, 1);
  e.strb(9, 0, 2);
  e.strb(9, 0, 3);
  e.movReg(0, 24);
  e.addReg(1, 24, 26);
  e.subImm(1, 1, 16);
  refs.push_back(ExternalRef{e.blExternal(), "strtod", true, RelocKind::Branch26});
  e.fmovFromFp(28, 0);  // `strtod` answers in d0
  refs.push_back(ExternalRef{e.blExternal(), rt.errnoAccessor, true, RelocKind::Branch26});
  e.ldrb(9, 0, 0);
  e.cmpImm(9, 34);  // ERANGE
  e.bCond(Encoder::Eq, failConvert);
  e.movReg(9, 28);
  e.movImm64(10, 0x7FFFFFFFFFFFFFFFull);
  e.andReg(9, 9, 10);
  e.movImm64(10, 0x7FF0000000000000ull);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Cs, failConvert);  // an infinity or a NaN
  e.addReg(9, 24, 26);
  e.subImm(9, 9, 16);
  e.ldrUoff(10, 9, 0);
  e.addReg(11, 24, 27);
  e.cmpReg(10, 11);
  e.bCond(Encoder::Ne, failNumber);
  e.addSpReg(26);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.movReg(1, 28);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(failRange);
  emitFailCall(e, rt.fail, rt.parseDoubleAtOutOfRange);
  e.bind(failNumber);
  emitFailCall(e, rt.fail, rt.parseDoubleAtNoNumber);
  e.bind(failConvert);
  emitFailCall(e, rt.fail, rt.parseDoubleAtCannotConvert);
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
  emitFailCall(e, rt.fail, rt.repeatNegative, false);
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
  emitFailCall(e, rt.fail, rt.repeatLarge, false);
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
  e.movz(23, 0);  // begin -- initialised before the `side` test, so the
                  // side-2 branch reaches `beginDone` with a real zero
  e.cmpImm(20, 2);
  e.bCond(Encoder::Eq, beginDone);  // side == end only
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
    e.adrLong(0, entry.second);
    e.ret();
    e.bind(next);
  }
  e.adrLong(0, names.unknownName);
  e.ret();
  e.bind(mapPath);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(offsetof(AotMap, className)));
  Encoder::Label plain = e.newLabel();
  e.cbz(9, plain);
  e.movReg(0, 9);
  e.ret();
  e.bind(plain);
  e.adrLong(0, names.mapName);
  e.ret();
  e.bind(ptrPath);
  e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotPtrKindOffset));
  Encoder::Label plainPtr = e.newLabel();
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, plainPtr);
  e.adrLong(0, names.cstringName);
  e.ret();
  e.bind(plainPtr);
  e.adrLong(0, names.ptrName);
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
void emitTypeFail(Encoder& e, const Runtime& rt, int tagReg, int payloadReg, const Message& prefix,
                  int baseReg) {
  e.movReg(0, tagReg);
  e.movReg(1, payloadReg);
  e.bl(rt.typeNameOf);
  e.movReg(23, 0);
  e.adrLong(1, prefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 23);
  e.bl(rt.concat);
  // Append the closing quote to the concatenation already in x0/x1: the tail is
  // the second operand, not the first.
  e.adrLong(3, rt.typeTail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  // `baseReg` is a register that still holds the base, `kBaseFrame` for a
  // helper body's saved copy, or -1 for a body that has neither.
  if (baseReg == kBaseFrame) {
    emitFrameBase(e, 2);
  } else if (baseReg >= 0) {
    e.movReg(2, baseReg);
  } else {
    e.movz(2, 0);
  }
  e.b(rt.fail);
}

// `class '<ClassName>' has no field '<name>'`, the hosted `memberSet` wording.
// A class instance is a map whose header carries the class name, so both names
// the message quotes are already `AotString`s: the sentence is assembled from
// the three fragments and the class name, and a program observes it through
// `pcall`. It never returns, so it may clobber x19/x20 -- the register file
// base included -- the way the other `fail` bodies do.
void emitClassFieldFail(Encoder& e, const Runtime& rt, int classReg, int nameReg) {
  // `rt.concat` keeps x19/x20, so the two names survive the first call.
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, classReg);
  e.movReg(20, nameReg);
  e.adrLong(1, rt.classFieldOpen.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 19);
  e.bl(rt.concat);
  e.adrLong(3, rt.hasNoField.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 20);
  e.bl(rt.concat);
  e.adrLong(3, rt.typeTail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(2, 0);  // no globals base: the caller may have used x22 as scratch
  e.b(rt.fail);
}

// `$setClass(obj, name, methods)`: writes the class-name `AotString` and the
// method-table `AotMap` into the instance header. The class desugaring emits
// exactly three arguments of the three types, and the VM checks all four, so
// this does too.
void emitSetClassBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                         const Message& mapPrefix, const Message& namePrefix,
                         const Message& methodsPrefix) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failMap = e.newLabel();
  Encoder::Label failName = e.newLabel();
  Encoder::Label failMethods = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 3);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);  // the instance map
  e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Ne, failMap);
  e.ldrUoff(9, 19, 16);
  e.ldrUoff(21, 19, 24);  // the class name
  e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, failName);
  e.ldrUoff(9, 19, 32);
  e.ldrUoff(22, 19, 40);  // the method table
  e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Ne, failMethods);
  e.strUoff(21, 20, static_cast<std::uint32_t>(kAotMapClassNameOffset));
  e.strUoff(22, 20, static_cast<std::uint32_t>(kAotMapMethodsOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failMap);
  emitTypeFail(e, rt, 9, 20, mapPrefix);
  e.bind(failName);
  emitTypeFail(e, rt, 9, 21, namePrefix);
  e.bind(failMethods);
  emitTypeFail(e, rt, 9, 22, methodsPrefix);
}

// `oskel_bind_method(AotMap* instance, AotString* name)`: what `instance.name`
// answers for a class instance -- the stored method body with a fresh cell
// holding the receiver in upvalue 0, which is the shape the VM's
// `bindUserMethod` builds. The stored cell belongs to the class's other
// instances, so the copy is what keeps `a.m()` and `b.m()` apart. A body that
// captures nothing never reads `self` and is answered unbound; a name the table
// does not hold is nil.
void emitBindMethod(Encoder& e, const Runtime& rt) {
  Encoder::Label none = e.newLabel();
  Encoder::Label answer = e.newLabel();
  Encoder::Label copy = e.newLabel();
  Encoder::Label copied = e.newLabel();
  e.bind(rt.bindMethod);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);  // the instance
  e.movReg(20, 1);  // the member name
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotMapMethodsOffset));
  e.cbz(21, none);
  e.movReg(0, 21);
  e.movReg(1, 20);
  e.bl(rt.mapGet);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Ne, answer);  // nil, or a non-function the program stored
  e.movReg(22, 1);
  e.ldrUoff(23, 22, static_cast<std::uint32_t>(kAotClosureUpvalueCountOffset));
  e.cbz(23, answer);
  e.ldrUoff(0, 22, 0);
  e.ldrUoff(1, 22, 8);
  e.movReg(2, 23);
  e.ldrUoff(3, 22, 24);
  e.bl(rt.closure);
  e.movReg(24, 0);
  e.movz(9, 1);
  e.bind(copy);
  e.cmpReg(9, 23);
  e.bCond(Encoder::Ge, copied);
  e.addImm(10, 9, 1);
  e.lslImm(10, 10, 3);
  e.addReg(10, 22, 10);
  e.ldrUoff(11, 10, 0);
  e.addImm(12, 9, 1);
  e.lslImm(12, 12, 3);
  e.addReg(12, 24, 12);
  e.strUoff(11, 12, 0);
  e.addImm(9, 9, 1);
  e.b(copy);
  e.bind(copied);
  e.movz(0, static_cast<std::uint16_t>(kTagMap));
  e.movReg(1, 19);
  e.bl(rt.cellNew);
  e.strUoff(0, 24, static_cast<std::uint32_t>(kAotClosureHeaderSize));
  e.movz(0, static_cast<std::uint16_t>(kTagFunc));
  e.movReg(1, 24);
  e.b(answer);
  e.bind(none);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(answer);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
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

// The distance between a range's bounds, saturated at INT64_MAX: the value both
// `len(range)` and `range.length` answer, and the rule the hosted `Range` and
// the x86-64 runtime use (the span magnitude is unsigned, so a span wider than
// INT64_MAX saturates instead of wrapping). `rangeReg` holds the `AotRange*`
// and `resultReg` (x9-x12 are the scratch) receives the count.
void emitRangeLength(Encoder& e, int rangeReg, int resultReg) {
  Encoder::Label ascending = e.newLabel();
  Encoder::Label inclusive = e.newLabel();
  Encoder::Label saturate = e.newLabel();
  Encoder::Label use = e.newLabel();
  e.ldrUoff(9, rangeReg, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.ldrUoff(10, rangeReg, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.cmpReg(10, 9);
  e.bCond(Encoder::Ge, ascending);
  e.subReg(11, 9, 10);
  e.b(inclusive);
  e.bind(ascending);
  e.subReg(11, 10, 9);
  e.bind(inclusive);
  e.ldrUoff(12, rangeReg, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.cbz(12, saturate);
  e.movn(12, 0);  // UINT64_MAX: the span already overflowed
  e.cmpReg(11, 12);
  e.bCond(Encoder::Eq, saturate);
  e.addImm(11, 11, 1);
  e.bind(saturate);
  e.movImm64(12, 0x7FFFFFFFFFFFFFFFULL);
  e.cmpReg(11, 12);
  e.bCond(Encoder::Ls, use);
  e.movReg(11, 12);
  e.bind(use);
  e.movReg(resultReg, 11);
}

// `len(value)`: code points for a string, the item count for an array, the
// field count for a map, the (inclusive-aware, saturated) distance for a range.
// Any other receiver fails with the VM's sentence, assembled from the type-name
// table.
void emitLenBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label strPath = e.newLabel();
  Encoder::Label arrayPath = e.newLabel();
  Encoder::Label mapPath = e.newLabel();
  Encoder::Label rangePath = e.newLabel();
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
  e.cmpImm(20, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, rangePath);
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

  e.bind(rangePath);
  emitRangeLength(e, 21, 1);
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

// The bit casts. A Float/Double slot's payload *is* its binary64 bit pattern
// (`emitNumberToDouble` loads it with `fmov`), so `doubleBits`/`bitsDouble`
// are tag changes and the two binary32 forms narrow or widen around `fmov`:
// `floatBits` reads the binary32 the VM's `Float` is stored as, and `bitsFloat`
// widens the 32 bits back, exactly as `std.mem`'s accessors expect.
enum class BitCastKind { DoubleBits, BitsDouble, FloatBits, BitsFloat };

void emitBitCastBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, BitCastKind kind,
                        const Message& arity, const Message& typePrefix) {
  const bool fromNumber = kind == BitCastKind::DoubleBits || kind == BitCastKind::FloatBits;
  std::uint16_t resultTag = static_cast<std::uint16_t>(kTagInt);
  if (kind == BitCastKind::BitsDouble) resultTag = static_cast<std::uint16_t>(kTagDouble);
  if (kind == BitCastKind::BitsFloat) resultTag = static_cast<std::uint16_t>(kTagFloat);
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label haveNumber = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);   // the argument's tag
  e.ldrUoff(20, 19, 8);  // its payload
  if (fromNumber) {
    e.cmpImm(9, static_cast<std::uint32_t>(kTagDouble));
    e.bCond(Encoder::Eq, haveNumber);
    e.cmpImm(9, static_cast<std::uint32_t>(kTagFloat));
    e.bCond(Encoder::Eq, haveNumber);
  } else {
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    e.bCond(Encoder::Eq, haveNumber);
  }
  e.b(failType);

  e.bind(haveNumber);
  switch (kind) {
    case BitCastKind::DoubleBits:
    case BitCastKind::BitsDouble:
      e.movReg(1, 20);
      break;
    case BitCastKind::FloatBits:
      e.fmovToFp(0, 20);     // d0 = the binary64
      e.fcvtToSingle(0, 0);  // s0 = it narrowed to binary32
      e.fmovFromFp32(0, 0);  // w0 = the 32 bits, zero-extended into x0
      e.movReg(1, 0);
      break;
    case BitCastKind::BitsFloat:
      e.fmovToFp32(0, 20);   // s0 = the low 32 bits as binary32
      e.fcvtToDouble(0, 0);  // d0 = it widened
      e.fmovFromFp(1, 0);    // x1 = the binary64 bits
      break;
  }
  e.movz(0, resultTag);
  e.b(finish);

  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
}
// --- The pointer builtins (section 6 #30) ------------------------------------
//
// `std.mem`'s handle surface. A `Ptr` payload is an `AotPtr` header (kind,
// data, length, released); the header and the bytes it owns ride in one
// allocation, the way a literal's block rides in its map header. The arena
// never reclaims, so `free` only sets `released` and every reader rejects a
// released handle -- that is what turns a use-after-free into the VM's
// reported error instead of a wild read.

// Branches to `typeFail` unless x<tagReg> is a `Ptr`, then to `freedFail` when
// the handle was released. The caller words both sentences.
void emitRequirePtr(Encoder& e, int tagReg, int payloadReg, Encoder::Label typeFail,
                    Encoder::Label freedFail) {
  e.cmpImm(tagReg, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Ne, typeFail);
  e.ldrUoff(9, payloadReg, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.cbnz(9, freedFail);
}

// `"<prefix>" + the decimal index + "<suffix>"`: a bounds message names the
// index, so it is assembled the way `emitTypeFail` assembles a type tail.
void emitIndexFail(Encoder& e, const Runtime& rt, int indexReg, const Message& prefix,
                   const Message& suffix) {
  e.movReg(0, indexReg);
  e.bl(rt.intStr);
  e.movReg(3, 0);
  e.adrLong(1, prefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.adrLong(3, suffix.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(2, 0);  // no globals base: this helper uses x22 as scratch
  e.b(rt.fail);
}

// Writes the four header words: x<hdr> holds the header, `kind` the handle's
// kind, x<data> its bytes and x<length> how many (a cstring counts its NUL).
void emitPtrHeader(Encoder& e, int hdr, std::uint16_t kind, int data, int length) {
  e.movz(9, kind);
  e.strUoff(9, hdr, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.strUoff(data, hdr, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.strUoff(length, hdr, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.strUoff(31, hdr, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.strUoff(31, hdr, static_cast<std::uint32_t>(kAotPtrSourceOffset));
}

// `cstring(s)`: the text plus a terminating NUL, exactly what C expects.
std::size_t emitCstringBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                               const Message& arity, const Message& typePrefix) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label copy = e.newLabel();
  Encoder::Label copied = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);  // the AotString*
  e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, failType);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 21, static_cast<std::uint32_t>(kAotPtrHeaderSize) + 1);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);                                                  // header
  e.addImm(23, 22, static_cast<std::uint32_t>(kAotPtrHeaderSize));  // bytes
  e.movz(24, 0);
  e.bind(copy);
  e.cmpReg(24, 21);
  e.bCond(Encoder::Ge, copied);
  e.addReg(9, 20, 24);
  e.ldrb(10, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(11, 23, 24);
  e.strb(10, 11, 0);
  e.addImm(24, 24, 1);
  e.b(copy);
  e.bind(copied);
  e.addReg(9, 23, 21);
  e.strb(31, 9, 0);  // the NUL C reads
  e.addImm(21, 21, 1);
  emitPtrHeader(e, 22, static_cast<std::uint16_t>(AotPtrKind::CString), 23, 21);
  e.movReg(1, 22);
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  return mallocCall;
}

// `buffer(n)`: `n` zero-initialised bytes the program owns.
std::size_t emitBufferBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                              const Message& arity, const Message& sizePrefix,
                              const Message& negative) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failNegative = e.newLabel();
  Encoder::Label zero = e.newLabel();
  Encoder::Label zeroed = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);  // the size
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, failNegative);
  e.addImm(0, 20, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  e.addImm(23, 22, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  e.movz(24, 0);
  e.bind(zero);
  e.cmpReg(24, 20);
  e.bCond(Encoder::Ge, zeroed);
  e.addReg(9, 23, 24);
  e.strb(31, 9, 0);
  e.addImm(24, 24, 1);
  e.b(zero);
  e.bind(zeroed);
  emitPtrHeader(e, 22, static_cast<std::uint16_t>(AotPtrKind::Buffer), 23, 20);
  e.movReg(1, 22);
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, sizePrefix);
  e.bind(failNegative);
  emitFailCall(e, rt.fail, negative, false);
  return mallocCall;
}

// `bufferPtrAt(b, i)`: a borrowed `void *` into a buffer at `i`, for a C call
// that writes a subrange in place. The handle owns nothing.
std::size_t emitBufferPtrAtBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                                   const Message& arity, const Message& valuePrefix,
                                   const Message& offsetPrefix, const Message& needsBuffer,
                                   const Message& range, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label failOffsetType = e.newLabel();
  Encoder::Label failNeedsBuffer = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 2);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);  // the handle
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(9, 19, 16);
  e.ldrUoff(21, 19, 24);  // the offset
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failOffsetType);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::Buffer));
  e.bCond(Encoder::Ne, failNeedsBuffer);
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.cmpImm(21, 0);
  e.bCond(Encoder::Lt, failRange);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, failRange);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.addReg(23, 23, 21);
  e.movz(0, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  emitPtrHeader(e, 22, static_cast<std::uint16_t>(AotPtrKind::Void), 23, 31);
  e.movReg(1, 22);
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, valuePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
  e.bind(failOffsetType);
  emitTypeFail(e, rt, 9, 21, offsetPrefix);
  e.bind(failNeedsBuffer);
  emitFailCall(e, rt.fail, needsBuffer, false);
  e.bind(failRange);
  emitFailCall(e, rt.fail, range, false);
  return mallocCall;
}

// `cstr(p)`: the bytes back as a Oskel string. A `cstring` stops at the first
// NUL, like C; a buffer yields all its bytes.
void emitCstrBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                     const Message& typePrefix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label scan = e.newLabel();
  Encoder::Label scanned = e.newLabel();
  Encoder::Label haveLength = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.cmpImm(21, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, haveLength);
  e.movz(24, 0);
  e.bind(scan);
  e.cmpReg(24, 23);
  e.bCond(Encoder::Ge, scanned);
  e.addReg(9, 22, 24);
  e.ldrb(10, 9, 0);
  e.cbz(10, scanned);
  e.addImm(24, 24, 1);
  e.b(scan);
  e.bind(scanned);
  e.movReg(23, 24);
  e.bind(haveLength);
  e.movReg(0, 22);
  e.movReg(1, 23);
  e.bl(rt.strFromBuf);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
}

// `cstrSource(p)`: the C allocation a returned `cstring` was copied from, as an
// opaque `Void` handle (nil when the handle owns only its copy).
void emitCstrSourceBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                           const Message& arity, const Message& typePrefix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label failKind = e.newLabel();
  Encoder::Label nil = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(21, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, failKind);
  e.ldrUoff(0, 20, static_cast<std::uint32_t>(kAotPtrSourceOffset));
  e.cbz(0, nil);
  e.bl(rt.voidPtrBox);
  e.b(finish);
  e.bind(nil);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failKind);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
}

// `byteLen(p)`: the bytes a handle owns. A `cstring` counts up to (not
// including) its NUL and a `void *` has no size.
void emitByteLenBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                        const Message& typePrefix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label zero = e.newLabel();
  Encoder::Label answer = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.cmpImm(21, static_cast<std::uint32_t>(AotPtrKind::Void));
  e.bCond(Encoder::Eq, zero);
  e.cmpImm(21, static_cast<std::uint32_t>(AotPtrKind::CString));
  e.bCond(Encoder::Ne, answer);
  e.cbz(22, answer);  // an empty cstring owns only its NUL
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.addReg(9, 23, 22);
  e.subImm(9, 9, 1);
  e.ldrb(10, 9, 0);
  e.cbnz(10, answer);  // no terminator: the length is what it owns
  e.subImm(22, 22, 1);
  e.b(answer);
  e.bind(zero);
  e.movz(22, 0);
  e.bind(answer);
  e.movReg(1, 22);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
}

// `loadByte(p, i)`: one byte (0-255) at `i`, bounds-checked.
void emitLoadByteBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                         const Message& valuePrefix, const Message& indexPrefix,
                         const Message& needsBuffer, const Message& indexFragment,
                         const Message& rangeSuffix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label failIndexType = e.newLabel();
  Encoder::Label failNeedsBuffer = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 2);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(9, 19, 16);
  e.ldrUoff(21, 19, 24);  // the index
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failIndexType);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::Void));
  e.bCond(Encoder::Eq, failNeedsBuffer);
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.cmpImm(21, 0);
  e.bCond(Encoder::Lt, failRange);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, failRange);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.addReg(9, 23, 21);
  e.ldrb(10, 9, 0);
  e.movReg(1, 10);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, valuePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
  e.bind(failIndexType);
  emitTypeFail(e, rt, 9, 21, indexPrefix);
  e.bind(failNeedsBuffer);
  emitFailCall(e, rt.fail, needsBuffer, false);
  e.bind(failRange);
  emitIndexFail(e, rt, 21, indexFragment, rangeSuffix);
}

// `storeByte(p, i, b)`: writes one byte. A `cstring` is read-only, like C's
// `const char *`, so only a buffer accepts a store.
void emitStoreByteBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                          const Message& valuePrefix, const Message& indexPrefix,
                          const Message& bytePrefix, const Message& needsBuffer,
                          const Message& indexFragment, const Message& rangeSuffix,
                          const Message& byteRange, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label failIndexType = e.newLabel();
  Encoder::Label failByteType = e.newLabel();
  Encoder::Label failNeedsBuffer = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label failByte = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 3);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(9, 19, 16);
  e.ldrUoff(21, 19, 24);  // the index
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failIndexType);
  e.ldrUoff(9, 19, 32);
  e.ldrUoff(24, 19, 40);  // the byte
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failByteType);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotPtrKindOffset));
  e.cmpImm(9, static_cast<std::uint32_t>(AotPtrKind::Buffer));
  e.bCond(Encoder::Ne, failNeedsBuffer);
  e.ldrUoff(22, 20, static_cast<std::uint32_t>(kAotPtrLengthOffset));
  e.cmpImm(21, 0);
  e.bCond(Encoder::Lt, failRange);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, failRange);
  e.cmpImm(24, 0);
  e.bCond(Encoder::Lt, failByte);
  e.cmpImm(24, 255);
  e.bCond(Encoder::Gt, failByte);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.addReg(9, 23, 21);
  e.strb(24, 9, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, valuePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed, false);
  e.bind(failIndexType);
  emitTypeFail(e, rt, 9, 21, indexPrefix);
  e.bind(failByteType);
  emitTypeFail(e, rt, 9, 24, bytePrefix);
  e.bind(failNeedsBuffer);
  emitFailCall(e, rt.fail, needsBuffer, false);
  e.bind(failRange);
  emitIndexFail(e, rt, 21, indexFragment, rangeSuffix);
  e.bind(failByte);
  emitFailCall(e, rt.fail, byteRange, false);
}

// `intToPtr(t)`: wraps the opaque token a native returned. It is never a
// dereferenceable address the program can build.
std::size_t emitIntToPtrBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                                const Message& arity, const Message& typePrefix) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);  // the token
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.movz(0, static_cast<std::uint32_t>(kAotPtrHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  emitPtrHeader(e, 22, static_cast<std::uint16_t>(AotPtrKind::Void), 20, 31);
  e.movReg(1, 22);
  e.movz(0, static_cast<std::uint16_t>(kTagPtr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  return mallocCall;
}

// `ptrToInt(p)`: the token back out.
void emitPtrToIntBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                         const Message& typePrefix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  emitRequirePtr(e, 9, 20, failType, failFreed);
  e.ldrUoff(1, 20, static_cast<std::uint32_t>(kAotPtrDataOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed);
}

// `free(p)`: retires the handle. The arena never reclaims, so this only sets
// `released` -- and every reader then reports the VM's use-after-free error.
void emitFreeBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                     const Message& typePrefix, const Message& freed) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failFreed = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(20, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagPtr));
  e.bCond(Encoder::Ne, failType);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.cbnz(9, failFreed);
  e.movz(9, 1);
  e.strUoff(9, 20, static_cast<std::uint32_t>(kAotPtrReleasedOffset));
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 20, typePrefix);
  e.bind(failFreed);
  emitFailCall(e, rt.fail, freed);
}

// `arenaMark()` / `arenaRelease(mark)`: the pair `std.mem.scoped` brackets a
// block with. The arm64 image has no bump arena -- it allocates from the host --
// so the mark is 0 and the release does nothing, which is what the VM answers.
void emitArenaMarkBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                          const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 0);
  e.bCond(Encoder::Ne, failArity);
  e.movz(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

void emitArenaReleaseBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                             const Message& arity, const Message& type) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failType);
  emitTypeFail(e, rt, 9, 11, type);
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

// `AotValue oskel_range(AotValue* args, long argc, AotClosure* self)`: the
// hidden `$range` helper the compiler emits for `a..b`/`a..=b`. It builds the
// 24-byte `AotRange` header (`start`, `end`, inclusive flag) the x86-64 runtime
// and the VM's `Range` share, so `for-in`, `len` and `print` read one layout.
std::size_t emitRangeBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                             const Message& arity, const Message& bounds, const Message& oom) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failBounds = e.newLabel();
  Encoder::Label failOom = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args: start, end, inclusive flag
  e.cmpImm(1, 3);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failBounds);
  e.ldrUoff(9, 19, 16);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failBounds);
  e.movz(0, static_cast<std::uint16_t>(kAotRangeHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.cbz(0, failOom);
  e.ldrUoff(9, 19, 8);  // start payload
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.ldrUoff(9, 19, 24);  // end payload
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.ldrUoff(9, 19, 40);  // inclusive payload
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagRange));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failBounds);
  emitFailCall(e, rt.fail, bounds);
  e.bind(failOom);
  emitFailCall(e, rt.fail, oom);
  return mallocCall;
}

// `AotValue oskel_range_fn(AotValue* args, long argc, AotClosure* self)`: the
// public `range(n)`/`range(start, end)`, both exclusive. `range(n)` is
// `0..n`; a start or an end that is not an integer fails with the VM's
// `range() expects an integer ...` sentence.
std::size_t emitRangeFnBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                               const Message& arity, const Message& startInt, const Message& endInt,
                               const Message& oom) {
  Encoder::Label oneArg = e.newLabel();
  Encoder::Label boundsSet = e.newLabel();
  Encoder::Label failArgc = e.newLabel();
  Encoder::Label failStart = e.newLabel();
  Encoder::Label failEnd = e.newLabel();
  Encoder::Label failOom = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Eq, oneArg);
  e.cmpImm(1, 2);
  e.bCond(Encoder::Ne, failArgc);
  e.ldrUoff(20, 19, 0);  // start tag
  e.ldrUoff(21, 19, 8);  // start payload
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failStart);
  e.ldrUoff(22, 19, 16);  // end tag
  e.ldrUoff(23, 19, 24);  // end payload
  e.cmpImm(22, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failEnd);
  e.b(boundsSet);
  e.bind(oneArg);
  e.movz(21, 0);         // start = 0
  e.ldrUoff(22, 19, 0);  // end tag
  e.ldrUoff(23, 19, 8);  // end payload
  e.cmpImm(22, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failEnd);
  e.bind(boundsSet);
  e.movz(0, static_cast<std::uint16_t>(kAotRangeHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.cbz(0, failOom);
  e.strUoff(21, 0, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.strUoff(23, 0, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.movz(9, 0);
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagRange));
  emitBuiltinEpilogue(e);
  e.bind(failArgc);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failStart);
  emitTypeFail(e, rt, 20, 21, startInt);
  e.bind(failEnd);
  emitTypeFail(e, rt, 22, 23, endInt);
  e.bind(failOom);
  emitFailCall(e, rt.fail, oom, false);
  return mallocCall;
}

// `AotValue oskel_error(AotValue* args, long argc, AotClosure* self)`: the
// public `error(message[, code])`. The message is `str(args[0])` (a string is
// shared, any other value is rendered), the code defaults to 0 and must be an
// integer, and the result is a 16-byte `AotError` (`message`, `code`) tagged
// `Error`, the layout `type()`, `repr` and `.message`/`.code` read.
std::size_t emitErrorBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                             const Message& arity, const Message& codeType, const Message& oom) {
  Encoder::Label haveCode = e.newLabel();
  Encoder::Label codeOk = e.newLabel();
  Encoder::Label failArityLow = e.newLabel();
  Encoder::Label failArityHigh = e.newLabel();
  Encoder::Label failCode = e.newLabel();
  Encoder::Label failOom = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 1);
  e.bCond(Encoder::Lt, failArityLow);
  e.cmpImm(20, 2);
  e.bCond(Encoder::Gt, failArityHigh);
  e.movz(21, 0);  // code = 0
  e.cmpImm(20, 2);
  e.bCond(Encoder::Lt, haveCode);
  e.ldrUoff(9, 19, 16);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, codeOk);
  e.ldrUoff(10, 19, 24);
  e.b(failCode);
  e.bind(codeOk);
  e.ldrUoff(21, 19, 24);
  e.bind(haveCode);
  // message = str(args[0]) through the shared `to_str` body over a one-element
  // window built on the stack.
  e.subImm(31, 31, 16);
  e.ldrUoff(9, 19, 0);
  e.strUoff(9, 31, 0);
  e.ldrUoff(9, 19, 8);
  e.strUoff(9, 31, 8);
  e.addImm(0, 31, 0);  // mov x0, sp (movReg would name xzr)
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.addImm(31, 31, 16);
  e.movReg(22, 1);  // AotString*
  e.movz(0, static_cast<std::uint16_t>(kAotErrorHeaderSize));
  const std::size_t mallocCall = e.blExternal();
  e.cbz(0, failOom);
  e.strUoff(22, 0, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.strUoff(21, 0, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagError));
  emitBuiltinEpilogue(e);
  e.bind(failArityLow);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failArityHigh);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failCode);
  emitTypeFail(e, rt, 9, 10, codeType);
  e.bind(failOom);
  emitFailCall(e, rt.fail, oom, false);
  return mallocCall;
}

// `AotValue oskel_non_null(AotValue* args, long argc, AotClosure* self)`: the
// compiler-private `$nonNull` behind `a!!`. It answers its argument unchanged
// and raises on `nil` with the VM's sentence.
void emitNonNullBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                        const Message& failed) {
  Encoder::Label ok = e.newLabel();
  Encoder::Label failArity = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 0, 0);
  e.ldrUoff(10, 0, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Ne, ok);
  emitFailCall(e, rt.fail, failed);
  e.bind(ok);
  e.movReg(0, 9);
  e.movReg(1, 10);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `AotValue oskel_assert(AotValue* args, long argc, AotClosure* self)`: the
// public `assert(condition[, message])`. Only `false` and `nil` are falsy, the
// language's own rule; a string second argument is the failure message and any
// other shape reports the VM's `assertion failed`. Success answers nil.
void emitAssertBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                       const Message& failed) {
  Encoder::Label notBool = e.newLabel();
  Encoder::Label pass = e.newLabel();
  Encoder::Label fail = e.newLabel();
  Encoder::Label noMsg = e.newLabel();
  Encoder::Label fixed = e.newLabel();
  Encoder::Label failArityLow = e.newLabel();
  Encoder::Label failArityHigh = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 1);
  e.bCond(Encoder::Lt, failArityLow);
  e.cmpImm(20, 2);
  e.bCond(Encoder::Gt, failArityHigh);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(10, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Ne, notBool);
  e.cbz(10, fail);
  e.b(pass);
  e.bind(notBool);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, fail);
  e.b(pass);
  e.bind(pass);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(fail);
  e.cmpImm(20, 2);
  e.bCond(Encoder::Lt, noMsg);
  e.ldrUoff(9, 19, 16);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, noMsg);
  e.ldrUoff(9, 19, 24);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  emitFrameBase(e, 2);
  e.b(rt.fail);
  e.bind(noMsg);
  // `assert(false, value)` renders a non-string value through `str`, exactly
  // like the VM; only the no-message form falls back to the fixed sentence.
  e.cmpImm(20, 2);
  e.bCond(Encoder::Lt, fixed);
  e.subImm(31, 31, 16);
  e.ldrUoff(9, 19, 16);
  e.strUoff(9, 31, 0);
  e.ldrUoff(9, 19, 24);
  e.strUoff(9, 31, 8);
  e.addImm(0, 31, 0);  // mov x0, sp (movReg would name xzr)
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.addImm(31, 31, 16);
  e.movReg(9, 1);  // the rendered AotString*
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movReg(2, kGlobalsBase);
  e.b(rt.fail);
  e.bind(fixed);
  emitFailCall(e, rt.fail, failed);
  e.bind(failArityLow);
  emitArityFailCall(e, rt.arityFail, arity);
  e.bind(failArityHigh);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `AotValue oskel_repr_fn(AotValue* args, long argc, AotClosure* self)`: the
// public `repr`, the `repr` form of one value (`"x"` quoted, a container
// bracketed, an error `error("x")`) as an `AotString`.
// `AotValue oskel_assert_eq(AotValue* args, long argc, AotClosure* self)`: the
// public `assertEq(expected, actual[, message])`. The comparison is the same
// structural `deepEqual` the `==` operator uses; a mismatch reports the VM's
// `message: expected <repr>, got <repr>` sentence, where the message defaults
// to `assertion failed`.
void emitAssertEqBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label pass = e.newLabel();
  Encoder::Label noMessage = e.newLabel();
  Encoder::Label haveMessage = e.newLabel();
  Encoder::Label failArityLow = e.newLabel();
  Encoder::Label failArityHigh = e.newLabel();
  e.bind(rt.assertEqBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 2);
  e.bCond(Encoder::Lt, failArityLow);
  e.cmpImm(20, 3);
  e.bCond(Encoder::Gt, failArityHigh);
  e.ldrUoff(21, 19, 0);   // expected tag
  e.ldrUoff(22, 19, 8);   // expected payload
  e.ldrUoff(23, 19, 16);  // actual tag
  e.ldrUoff(24, 19, 24);  // actual payload
  e.movReg(0, 21);
  e.movReg(1, 22);
  e.movReg(2, 23);
  e.movReg(3, 24);
  e.movz(5, 0);
  e.bl(rt.deepEqual);
  e.cbnz(0, pass);

  // The base message: the third argument through `str`, or the fixed sentence.
  e.cmpImm(20, 3);
  e.bCond(Encoder::Ne, noMessage);
  e.subImm(31, 31, 16);
  e.ldrUoff(9, 19, 32);
  e.strUoff(9, 31, 0);
  e.ldrUoff(9, 19, 40);
  e.strUoff(9, 31, 8);
  e.addImm(0, 31, 0);
  e.movz(1, 1);
  e.movz(2, 0);
  e.bl(rt.toStr);
  e.addImm(31, 31, 16);
  e.movReg(25, 1);  // the rendered AotString*
  e.b(haveMessage);
  e.bind(noMessage);
  e.adrLong(25, rt.assertionFailed);
  e.bind(haveMessage);

  // base + ": expected " + repr(expected) + ", got " + repr(actual).
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, rt.assertEqExpected);
  e.bl(rt.concat);

  e.movReg(26, 1);
  e.movReg(27, 0);
  e.movReg(0, 21);
  e.movReg(1, 22);
  e.movz(2, 0);
  e.bl(rt.repr);
  e.movReg(3, 0);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(0, 27);
  e.movReg(1, 26);
  e.bl(rt.concat);

  e.movReg(26, 1);
  e.movReg(27, 0);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, rt.assertEqGot);
  e.movReg(0, 27);
  e.movReg(1, 26);
  e.bl(rt.concat);

  e.movReg(26, 1);
  e.movReg(27, 0);
  e.movReg(0, 23);
  e.movReg(1, 24);
  e.movz(2, 0);
  e.bl(rt.repr);
  e.movReg(3, 0);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(0, 27);
  e.movReg(1, 26);
  e.bl(rt.concat);

  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movReg(2, kGlobalsBase);
  e.b(rt.fail);

  e.bind(pass);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(failArityLow);
  emitArityFailCall(e, rt.arityFail, rt.assertEqArity);
  e.bind(failArityHigh);
  emitArityFailCall(e, rt.arityFail, rt.assertEqArity);
}

void emitReprBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.movReg(19, 0);
  e.ldrUoff(0, 19, 0);
  e.ldrUoff(1, 19, 8);
  e.movz(2, 0);
  e.bl(rt.repr);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(finish);
  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `AotString* oskel_range_str(AotRange* range)`: the VM's rendering, `1..3` or
// `1..=3`, built by joining `str(start)`, `..`, an optional `=` and
// `str(end)` with the runtime's own concatenation helper.
void emitRangeStr(Encoder& e, const Runtime& rt, Encoder::Label label, Encoder::Label dots,
                  Encoder::Label equals) {
  Encoder::Label noEquals = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: the range, x20: the accumulator
  e.movReg(19, 0);
  e.ldrUoff(0, 19, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.bl(rt.intStr);
  e.movReg(20, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 20);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, dots);
  e.bl(rt.concat);
  e.movReg(20, 1);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.cbz(9, noEquals);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 20);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, equals);
  e.bl(rt.concat);
  e.movReg(20, 1);
  e.bind(noEquals);
  e.ldrUoff(0, 19, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.bl(rt.intStr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 20);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// ---- `int` / `float` / `bool` / `isError` --------------------------------
//
// The VM's scalar conversions. `int` and `float` take an int, a bool, a
// float/double or a string, and the string form follows the VM's own parse:
// `int` picks the base from the literal prefixes (`0x`/`0b`/`0o`, else decimal
// -- never `strtoll`'s base 0, which would read "010" as octal and reject
// `0o`), and `float` keeps a non-finite result only when the text spells
// `inf`/`infinity`/`nan`. A number that converts differently on one engine is a
// silent divergence, so the text is trimmed, copied into a NUL-terminated stack
// block (`strtoll`/`strtod` need one and an `AotString` is not) and parsed with
// the same rules.

// Hands the `AotString` in x1 to `fail`: its bytes and its length.
void emitFailWithString(Encoder& e, const Runtime& rt) {
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  // Every caller is a builtin body, whose prologue parked the globals base at
  // `[x29-24]`, so the failure names its source position like the VM's.
  emitFrameBase(e, 2);
  e.b(rt.fail);
}

// "cannot convert '<type>" + tail, the message a conversion reports for an
// input it does not accept.
void emitConvertTypeFail(Encoder& e, const Runtime& rt, int tagReg, int payloadReg,
                         const Message& tail) {
  e.movReg(0, tagReg);
  e.movReg(1, payloadReg);
  e.bl(rt.typeNameOf);
  e.movReg(23, 0);
  e.adrLong(1, rt.cannotConvertPrefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 23);
  e.bl(rt.concat);
  e.adrLong(3, tail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  emitFailWithString(e, rt);
}

// "cannot convert '<text>" + tail, for a string that does not parse. `textReg`
// holds the `AotString` the program passed, untrimmed, which is what the VM
// quotes.
void emitConvertTextFail(Encoder& e, const Runtime& rt, int textReg, const Message& tail) {
  e.adrLong(1, rt.cannotConvertPrefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, textReg);
  e.bl(rt.concat);
  e.adrLong(3, tail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  emitFailWithString(e, rt);
}

// `bool(x)`: false for `false` and `nil`, true for everything else -- the VM's
// `Value::truthy`, which is also what `not` implements.
void emitBoolBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label falsy = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);
  e.ldrUoff(21, 19, 8);
  e.movz(1, 1);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, falsy);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Ne, finish);
  e.movReg(1, 21);
  e.b(finish);
  e.bind(falsy);
  e.movz(1, 0);
  e.bind(finish);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `isError(x)` and `$isError(x)`: a tag test.
void emitIsErrorBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity) {
  Encoder::Label failArity = e.newLabel();
  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagError));
  e.cset(1, Encoder::Eq);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity);
}

// `int(x)`. An int is answered as it is, a bool as 0/1, a float/double truncated
// after the VM's two checks (a non-finite value and the `[-2^63, 2^63)` range
// report different messages), and a string through `strtoll` on a normalised
// copy: the sign stays, the literal prefix does not, and the base follows the
// prefix rather than `strtoll`'s own guess.
void emitIntBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                    std::vector<ExternalRef>& refs) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failNonFinite = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label failEmpty = e.newLabel();
  Encoder::Label failConvert = e.newLabel();
  Encoder::Label answerInt = e.newLabel();
  Encoder::Label fromNumber = e.newLabel();
  Encoder::Label fromText = e.newLabel();
  Encoder::Label haveSign = e.newLabel();
  Encoder::Label checkPrefix = e.newLabel();
  Encoder::Label base16 = e.newLabel();
  Encoder::Label base2 = e.newLabel();
  Encoder::Label base8 = e.newLabel();
  Encoder::Label havePrefix = e.newLabel();
  Encoder::Label allocBlock = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label finish = e.newLabel();

  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);  // tag
  e.ldrUoff(21, 19, 8);  // payload
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, answerInt);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, answerInt);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, fromNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, fromNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, fromText);
  e.b(failType);

  e.bind(answerInt);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 21);
  e.b(finish);

  e.bind(fromNumber);
  e.fmovToFp(0, 21);
  e.fcmp(0, 0);  // unordered when the value is NaN
  e.bCond(Encoder::Vs, failNonFinite);
  e.movImm64(9, 0x43E0000000000000ULL);  // 2^63
  e.fmovToFp(1, 9);
  e.fcmp(0, 1);
  e.bCond(Encoder::Ge, failRange);
  e.movImm64(9, 0xC3E0000000000000ULL);  // -2^63
  e.fmovToFp(1, 9);
  e.fcmp(0, 1);
  e.bCond(Encoder::Lt, failRange);
  e.fcvtzs(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.b(finish);

  // x20 the trimmed text, x21 its length, x22 its data, x23 the base, x24 the
  // stack block, x25 the loop index, x26 the block size, x27 the body start
  // (past an optional sign); the untrimmed text is parked at [sp+24] because
  // the failure message quotes it.
  e.bind(fromText);
  e.movReg(0, 21);
  e.movz(1, 0);
  e.bl(rt.strTrim);
  e.movReg(20, 1);  // the trimmed text is the payload half
  e.strUoff(21, 31, 24);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.cbz(21, failEmpty);
  e.addImm(22, 20, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(23, 10);
  e.movz(27, 0);
  e.movz(8, 0);
  e.ldrb(9, 22, 0);
  e.cmpImm(9, '+');
  e.bCond(Encoder::Eq, haveSign);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, checkPrefix);
  e.bind(haveSign);
  e.movz(27, 1);
  e.movz(8, 1);  // the sign length, kept for the copy below
  e.bind(checkPrefix);
  e.addImm(9, 27, 2);
  e.cmpReg(21, 9);
  e.bCond(Encoder::Lt, allocBlock);
  e.addReg(10, 22, 27);
  e.ldrb(9, 10, 0);
  e.cmpImm(9, '0');
  e.bCond(Encoder::Ne, allocBlock);
  e.addImm(10, 27, 1);
  e.addReg(10, 22, 10);
  e.ldrb(9, 10, 0);
  e.cmpImm(9, 'x');
  e.bCond(Encoder::Eq, base16);
  e.cmpImm(9, 'X');
  e.bCond(Encoder::Eq, base16);
  e.cmpImm(9, 'b');
  e.bCond(Encoder::Eq, base2);
  e.cmpImm(9, 'B');
  e.bCond(Encoder::Eq, base2);
  e.cmpImm(9, 'o');
  e.bCond(Encoder::Eq, base8);
  e.cmpImm(9, 'O');
  e.bCond(Encoder::Eq, base8);
  e.b(allocBlock);
  e.bind(base16);
  e.movz(23, 16);
  e.b(havePrefix);
  e.bind(base2);
  e.movz(23, 2);
  e.b(havePrefix);
  e.bind(base8);
  e.movz(23, 8);
  e.bind(havePrefix);
  e.addImm(27, 27, 2);  // the digits start past the prefix

  e.bind(allocBlock);
  // size = align16(length - start + 1) + 16, the last 16 bytes for the end
  // pointer `strtoll` writes.
  e.subReg(9, 21, 27);
  e.addImm(9, 9, 1);
  e.addImm(9, 9, 15);
  e.lsrImm(9, 9, 4);
  e.lslImm(9, 9, 4);
  e.addImm(26, 9, 16);
  e.neg(9, 26);
  e.addSpReg(9);
  e.addImm(24, 31, 0);  // `mov x24, sp` is `add x24, sp, #0`: reg 31 is XZR here
  // The block keeps a leading sign and drops the `0x`/`0b`/`0o` prefix:
  // `strtoll` accepts a `0x` prefix only for base 16, so a copied `0b`/`0o`
  // stopped the parse at the `b` and `int("0b101")` failed. x8 is the sign
  // length, so the digits land right after it.
  e.movz(25, 0);  // i
  e.cbz(8, copyLoop);
  e.ldrb(9, 22, 0);
  e.strb(9, 24, 0);
  e.bind(copyLoop);
  e.subReg(12, 21, 27);  // the digits left
  e.cmpReg(25, 12);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(10, 22, 27);
  e.addReg(10, 10, 25);  // text + start + i
  e.ldrb(11, 10, 0);
  e.addReg(10, 8, 25);
  e.addReg(10, 24, 10);  // block + signLen + i
  e.strb(11, 10, 0);
  e.addImm(25, 25, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.subReg(9, 21, 27);
  e.addReg(9, 9, 8);
  e.addReg(9, 24, 9);  // block + signLen + digits
  e.movz(11, 0);
  e.strb(11, 9, 0);
  e.movReg(0, 24);
  e.addReg(1, 24, 26);
  e.subImm(1, 1, 16);
  e.movReg(2, 23);
  refs.push_back(ExternalRef{e.blExternal(), "strtoll", true, RelocKind::Branch26});
  e.movReg(21, 0);  // the parsed value
  e.addReg(9, 24, 26);
  e.subImm(9, 9, 16);
  e.ldrUoff(10, 9, 0);  // the end pointer
  e.cmpReg(10, 24);
  e.bCond(Encoder::Eq, failConvert);  // no digits at all
  e.ldrb(11, 10, 0);
  e.cbnz(11, failConvert);  // trailing bytes
  refs.push_back(ExternalRef{e.blExternal(), rt.errnoAccessor, true, RelocKind::Branch26});
  e.ldrb(9, 0, 0);
  e.cmpImm(9, 34);  // ERANGE
  e.bCond(Encoder::Eq, failConvert);
  e.addSpReg(26);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 21);
  e.b(finish);

  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitConvertTypeFail(e, rt, 20, 21, rt.toIntTail);
  e.bind(failNonFinite);
  emitFailCall(e, rt.fail, rt.nonFiniteToInt, false);
  e.bind(failRange);
  emitFailCall(e, rt.fail, rt.intOutOfRange, false);
  e.bind(failEmpty);
  emitFailCall(e, rt.fail, rt.emptyToInt, false);
  e.bind(failConvert);
  e.addImm(9, 31, 0);
  e.addReg(9, 9, 26);
  e.ldrUoff(9, 9, 24);
  emitConvertTextFail(e, rt, 9, rt.toIntTail);
}

// `float(x)`: a Float is answered as it is, an int/bool/double is narrowed
// through binary32 (how this backend stores a Float), and a string through
// `strtod` on a lowercased copy -- lowercased so the `inf`/`nan` spelling check
// has one form to compare. A finite text that narrows to an infinity is `out of
// range`, which is the VM's own distinction.
void emitFloatBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label, const Message& arity,
                      std::vector<ExternalRef>& refs) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failEmpty = e.newLabel();
  Encoder::Label failConvert = e.newLabel();
  Encoder::Label failSpelling = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label answerFloat = e.newLabel();
  Encoder::Label fromNumber = e.newLabel();
  Encoder::Label fromDouble = e.newLabel();
  Encoder::Label narrowToFloat = e.newLabel();
  Encoder::Label fromText = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyStore = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label skipSign = e.newLabel();
  Encoder::Label haveText = e.newLabel();
  Encoder::Label checkInfinity = e.newLabel();
  Encoder::Label skipNanSign = e.newLabel();
  Encoder::Label nanBody = e.newLabel();
  Encoder::Label nanPath = e.newLabel();
  Encoder::Label infPath = e.newLabel();
  Encoder::Label narrow = e.newLabel();
  Encoder::Label narrowDone = e.newLabel();
  Encoder::Label finish = e.newLabel();

  e.bind(label);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);
  e.ldrUoff(21, 19, 8);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, answerFloat);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, fromNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, fromNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, answerFloat);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, fromDouble);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, fromText);
  e.b(failType);

  e.bind(answerFloat);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.movReg(1, 21);
  e.b(finish);

  e.bind(fromNumber);
  e.scvtf(0, 21);
  e.b(narrowToFloat);

  e.bind(fromDouble);
  e.fmovToFp(0, 21);  // the payload is the binary64 bit pattern

  e.bind(narrowToFloat);
  e.fcvtToSingle(1, 0);
  e.fcvtToDouble(1, 1);
  e.fmovFromFp(1, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.b(finish);

  // x20 the trimmed text, x21 its length, x22 its data, x23 the stack block,
  // x24 the block size, x25 the loop index, x26/x27 the spelling check and x28
  // the "spelled non-finite" flag.
  e.bind(fromText);
  e.movReg(0, 21);
  e.movz(1, 0);
  e.bl(rt.strTrim);
  e.movReg(20, 1);  // the trimmed text is the payload half
  e.strUoff(21, 31, 24);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.cbz(21, failEmpty);
  e.addImm(22, 20, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(9, 21, 1);
  e.addImm(9, 9, 15);
  e.lsrImm(9, 9, 4);
  e.lslImm(9, 9, 4);
  e.addImm(24, 9, 16);
  e.neg(9, 24);
  e.addSpReg(9);
  e.addImm(23, 31, 0);  // `mov x23, sp` is `add x23, sp, #0`: reg 31 is XZR here
  e.movz(25, 0);
  e.bind(copyLoop);
  e.cmpReg(25, 21);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(10, 22, 25);
  e.ldrb(11, 10, 0);
  e.movz(12, 'A');
  e.cmpReg(11, 12);
  e.bCond(Encoder::Lt, copyStore);
  e.movz(12, 'Z');
  e.cmpReg(11, 12);
  e.bCond(Encoder::Gt, copyStore);
  e.movz(12, 0x20);
  e.addReg(11, 11, 12);  // 'A'..'Z' -> 'a'..'z'
  e.bind(copyStore);
  e.addReg(10, 23, 25);
  e.strb(11, 10, 0);
  e.addImm(25, 25, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.addReg(10, 23, 25);
  e.movz(11, 0);
  e.strb(11, 10, 0);
  e.movReg(0, 23);
  e.addReg(1, 23, 24);
  e.subImm(1, 1, 16);
  refs.push_back(ExternalRef{e.blExternal(), "strtod", true, RelocKind::Branch26});
  e.fmovFromFp(9, 0);  // `strtod` answers in d0; keep it in d2 for the checks
  e.fmovToFp(2, 9);
  e.addReg(9, 23, 24);
  e.subImm(9, 9, 16);
  e.ldrUoff(10, 9, 0);
  e.cmpReg(10, 23);
  e.bCond(Encoder::Eq, failConvert);  // no digits
  e.ldrb(11, 10, 0);
  e.cbnz(11, failConvert);  // trailing bytes
  // A non-finite result is kept only when the text spells it out: `strtod`
  // also answers an infinity for a silent overflow like "1e400".
  e.movz(28, 0);
  e.fcmp(2, 2);
  e.bCond(Encoder::Vs, nanPath);
  e.movImm64(9, 0x7FF0000000000000ULL);
  e.fmovToFp(3, 9);
  e.fcmp(2, 3);
  e.bCond(Encoder::Eq, infPath);
  e.b(narrow);
  e.bind(infPath);
  e.movReg(26, 23);
  e.movReg(27, 21);
  e.ldrb(9, 26, 0);
  e.cmpImm(9, '+');
  e.bCond(Encoder::Eq, skipSign);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, haveText);
  e.bind(skipSign);
  e.addImm(26, 26, 1);
  e.subImm(27, 27, 1);
  e.bind(haveText);
  e.cmpImm(27, 3);
  e.bCond(Encoder::Ne, checkInfinity);
  e.ldrb(9, 26, 0);
  e.cmpImm(9, 'i');
  e.bCond(Encoder::Ne, failSpelling);
  e.ldrb(9, 26, 1);
  e.cmpImm(9, 'n');
  e.bCond(Encoder::Ne, failSpelling);
  e.ldrb(9, 26, 2);
  e.cmpImm(9, 'f');
  e.bCond(Encoder::Ne, failSpelling);
  e.movz(28, 1);
  e.b(narrow);
  e.bind(checkInfinity);
  e.cmpImm(27, 8);
  e.bCond(Encoder::Ne, failSpelling);
  {
    const char* const infinity = "infinity";
    for (int i = 0; i < 8; ++i) {
      e.ldrb(9, 26, static_cast<std::uint32_t>(i));
      e.cmpImm(9, static_cast<std::uint32_t>(infinity[i]));
      e.bCond(Encoder::Ne, failSpelling);
    }
  }
  e.movz(28, 1);
  e.b(narrow);
  e.bind(nanPath);
  e.movReg(26, 23);
  e.movReg(27, 21);
  e.ldrb(9, 26, 0);
  e.cmpImm(9, '+');
  e.bCond(Encoder::Eq, skipNanSign);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, nanBody);
  e.bind(skipNanSign);
  e.addImm(26, 26, 1);
  e.subImm(27, 27, 1);
  e.bind(nanBody);
  e.cmpImm(27, 3);
  e.bCond(Encoder::Ne, failSpelling);
  e.ldrb(9, 26, 0);
  e.cmpImm(9, 'n');
  e.bCond(Encoder::Ne, failSpelling);
  e.ldrb(9, 26, 1);
  e.cmpImm(9, 'a');
  e.bCond(Encoder::Ne, failSpelling);
  e.ldrb(9, 26, 2);
  e.cmpImm(9, 'n');
  e.bCond(Encoder::Ne, failSpelling);
  e.movz(28, 1);

  e.bind(narrow);
  // Narrowing a finite value to binary32 must not overflow to an infinity.
  e.fcvtToSingle(1, 2);
  e.fcvtToDouble(1, 1);
  e.cbnz(28, narrowDone);
  e.movImm64(9, 0x7FF0000000000000ULL);
  e.fmovToFp(3, 9);
  e.fcmp(1, 3);
  e.bCond(Encoder::Eq, failRange);
  e.bind(narrowDone);
  e.fmovFromFp(1, 1);
  e.addSpReg(24);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.b(finish);

  e.bind(finish);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, arity, false);
  e.bind(failType);
  emitConvertTypeFail(e, rt, 20, 21, rt.toFloatTail);
  e.bind(failEmpty);
  emitFailCall(e, rt.fail, rt.emptyToFloat, false);
  e.bind(failRange);
  e.addImm(9, 31, 0);
  e.addReg(9, 9, 24);
  e.ldrUoff(9, 9, 24);
  emitConvertTextFail(e, rt, 9, rt.toFloatRangeTail);
  e.bind(failConvert);
  e.addImm(9, 31, 0);
  e.addReg(9, 9, 24);
  e.ldrUoff(9, 9, 24);
  emitConvertTextFail(e, rt, 9, rt.toFloatTail);
  e.bind(failSpelling);
  e.addImm(9, 31, 0);
  e.addReg(9, 9, 24);
  e.ldrUoff(9, 9, 24);
  emitConvertTextFail(e, rt, 9, rt.toFloatSpellingTail);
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
  e.adrLong(24, runs);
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
  emitFailCall(e, rt.fail, empty, false);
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
  emitFailCall(e, rt.fail, large, false);
  e.bind(sized);
  e.ldrUoff(26, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));  // fillLen
  e.cbnz(26, sizedOk);
  emitFailCall(e, rt.fail, empty, false);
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
  e.subImm(31, 31, 944);
  e.movReg(19, 2);  // out
  e.movReg(20, 1);  // bits
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.cset(21, Encoder::Eq);  // isFloat
  e.lsrImm(28, 20, 63);     // sign
  // [sp] and [sp+8] are the outgoing slots of the variadic `snprintf` call, so
  // the buffers start above them.
  e.addImm(22, 31, 16);   // snprintf buffer
  e.addImm(23, 31, 80);   // digits
  e.addImm(24, 31, 144);  // fixed text
  e.addImm(25, 31, 544);  // scientific text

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
  e.adrLong(2, fmt.label);
  // Apple's arm64 ABI passes every variadic argument in an 8-byte stack slot,
  // after rounding NSRN up to 8, while Linux's AAPCS64 reads them from x3/d0.
  // Both copies are written: the slots are what libSystem reads, and the
  // registers cost nothing where they are the ones the callee reads.
  e.strUoff(26, 31, 0);  // precision
  e.strUoff(20, 31, 8);  // the binary64 payload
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
  // x26 (the precision counter) is dead once the text is found, and x18 is not
  // a scratch register: Darwin keeps the platform register -- the thread
  // pointer -- there, so writing it corrupts every later libc call that needs
  // TLS (`snprintf`, `strtod`, `malloc`). The image ran correctly on Linux and
  // produced garbage doubles and a `malloc` crash on macOS for exactly this.
  e.subImm(26, 15, 1);
  e.bind(sciPow);
  e.cbz(26, sciPowDone);
  e.mul(16, 16, 17);
  e.subImm(26, 26, 1);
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
  e.addImm(31, 31, 944);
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

// The sentences the VM assembles at run time -- an index and a length, a type
// name, a member name -- are built in a 64-byte scratch below `sp`: `+0` the
// text so far, `+16` a boxed integer for `str()`, `+32` its result, `+40`/`+48`
// the two operands parked while the pieces are appended. Every path that uses
// one ends in `fail` and never returns, so the scratch is never unwound and no
// callee-saved register has to survive it.
constexpr std::uint32_t kFailScratch = 64;

// The shadow call stack a fatal error walks: ten records for the outermost
// frames, then a ring of the innermost ten, so a deep recursion overwrites the
// middle instead of growing the block. A record is 32 bytes: the function's
// name as an `AotString*`, the call site's line and its column.
constexpr int kTraceOuterFrames = 10;
constexpr int kTraceInnerFrames = 10;
constexpr int kTraceFrameCount = kTraceOuterFrames + kTraceInnerFrames;

void emitAppendText(Encoder& e, const Runtime& rt, Encoder::Label text) {
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.ldrUoff(1, 31, 0);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, text);
  e.bl(rt.concat);
  e.strUoff(1, 31, 0);
}

void emitAppendRendered(Encoder& e, const Runtime& rt) {
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.ldrUoff(1, 31, 0);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.ldrUoff(3, 31, 32);
  e.bl(rt.concat);
  e.strUoff(1, 31, 0);
}

// Appends the integer in `value`, rendered by `str()`. The tag goes to x11, not
// x9: a caller that passes x9 itself must still find its value there.
void emitAppendInt(Encoder& e, const Runtime& rt, int value) {
  e.movz(11, static_cast<std::uint16_t>(kTagInt));
  e.strUoff(11, 31, 16);
  e.strUoff(value, 31, 24);
  e.addImm(0, 31, 16);
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.strUoff(1, 31, 32);
  emitAppendRendered(e, rt);
}

// Appends the type name `type()` answers for the value in (tag, payload).
void emitAppendTypeName(Encoder& e, const Runtime& rt, int tag, int payload) {
  e.movReg(0, tag);
  e.movReg(1, payload);
  e.bl(rt.typeNameOf);
  e.strUoff(0, 31, 32);
  emitAppendRendered(e, rt);
}

// Hands the text built at `[sp]` to `fail`. `frameBase` reads the globals base
// the enclosing helper parked at `[x29-24]`; otherwise `x22` still holds it.
void emitFailScratch(Encoder& e, const Runtime& rt, bool frameBase) {
  e.ldrUoff(9, 31, 0);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  if (frameBase) {
    emitFrameBase(e, 2);
  } else {
    e.movReg(2, kGlobalsBase);
  }
  e.b(rt.fail);
}

// `<open><index> out of range (length <length>)`, the VM's sentence for an index
// outside an array or a string.
void emitIndexOutOfRangeFail(Encoder& e, const Runtime& rt, Encoder::Label open, int index,
                             int length, bool frameBase) {
  e.subImm(31, 31, kFailScratch);
  // Park both operands: `index` may be the register the appends use, and the
  // two sentences are built one after the other.
  e.strUoff(index, 31, 40);
  e.strUoff(length, 31, 48);
  e.adrLong(1, open);
  e.strUoff(1, 31, 0);
  e.ldrUoff(9, 31, 40);
  emitAppendInt(e, rt, 9);
  emitAppendText(e, rt, rt.outOfRangeMid.label);
  e.ldrUoff(9, 31, 48);
  emitAppendInt(e, rt, 9);
  emitAppendText(e, rt, rt.closeParen.label);
  emitFailScratch(e, rt, frameBase);
}

// `<prefix><type name>'`, for the messages that quote the receiver's type after
// a fixed prefix: `cannot index a value of type 'int'` and its siblings.
void emitTypeQuoteFail(Encoder& e, const Runtime& rt, Encoder::Label prefix, int tag, int payload,
                       bool frameBase) {
  e.subImm(31, 31, kFailScratch);
  e.adrLong(1, prefix);
  e.strUoff(1, 31, 0);
  emitAppendTypeName(e, rt, tag, payload);
  emitAppendText(e, rt, rt.quoteClose.label);
  emitFailScratch(e, rt, frameBase);
}

// `type '<t>' has no member '<name>'`, the one sentence that quotes both the
// receiver's type and the member name.
void emitNoMemberFail(Encoder& e, const Runtime& rt, int tag, int payload, Encoder::Label name,
                      bool frameBase) {
  e.subImm(31, 31, kFailScratch);
  e.adrLong(1, rt.typeOpen.label);
  e.strUoff(1, 31, 0);
  emitAppendTypeName(e, rt, tag, payload);
  emitAppendText(e, rt, rt.hasNoMember.label);
  emitAppendText(e, rt, name);
  emitAppendText(e, rt, rt.quoteClose.label);
  emitFailScratch(e, rt, frameBase);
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
  // x20 is the index, x23 the length; the prologue saved x22 at `[x29-24]`.
  emitIndexOutOfRangeFail(e, rt, rt.arrayIndexOpen.label, 20, 23, true);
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
  // x20 is the index (already adjusted), x9 the length. This helper saves no
  // register over x22, so the caller's globals base is still there.
  emitIndexOutOfRangeFail(e, rt, rt.arrayIndexOpen.label, 20, 9, false);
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
  // The key the program wrote travels with the entry.
  e.ldrUoff(16, 14, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.strUoff(16, 15, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(16, 14, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  e.strUoff(16, 15, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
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

// AotString* oskel_map_key(AotValue key): the literal/index form of a map key.
// A string is its own key unless it begins with the tag byte, which is escaped
// with `\x01s` so a literal can never be read as a tagged method key; every
// other value is rendered through `str` with no type prefix, so `{1: ...}` and
// `{"1": ...}` name one entry, exactly as the VM and the x86-64 backend do.
void emitMapKeyLiteral(Encoder& e, const Runtime& rt, Encoder::Label label,
                       Encoder::Label escapePrefix) {
  Encoder::Label asStr = e.newLabel();
  Encoder::Label noEscape = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 16);  // the one-element argument window
  e.movReg(19, 0);       // key tag
  e.movReg(20, 1);       // key payload
  e.cmpImm(19, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, asStr);

  e.strUoff(19, 31, 0);
  e.strUoff(20, 31, 8);
  e.addImm(0, 31, 0);  // mov x0, sp (movReg would name xzr)
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(0, 1);  // the rendered AotString*
  e.b(done);

  e.bind(asStr);
  e.movReg(21, 20);
  e.ldrUoff(22, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cbz(22, noEscape);
  e.ldrb(22, 21, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpImm(22, 1);
  e.bCond(Encoder::Ne, noEscape);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, escapePrefix);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 21);
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  e.bind(noEscape);
  e.movReg(0, 21);
  e.bind(done);
  e.addImm(31, 31, 16);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// AotString* oskel_map_key_typed(tag, payload): the canonical form a map
// *method* uses, which keeps the key's type -- `set(1, ...)` and `set("1", ...)`
// are different entries, exactly as canonicalMapKeyTyped makes them. A string
// keeps the literal form (an escape only when its own text starts with \x01).
void emitMapKeyTyped(Encoder& e, const Runtime& rt, Encoder::Label label,
                     Encoder::Label escapePrefix) {
  Encoder::Label asStr = e.newLabel();
  Encoder::Label noEscape = e.newLabel();
  Encoder::Label nilKey = e.newLabel();
  Encoder::Label boolKey = e.newLabel();
  Encoder::Label falseKey = e.newLabel();
  Encoder::Label intKey = e.newLabel();
  Encoder::Label floatKey = e.newLabel();
  Encoder::Label doubleKey = e.newLabel();
  Encoder::Label otherKey = e.newLabel();
  Encoder::Label concatPrefix = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.subImm(31, 31, 32);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.strUoff(19, 31, 16);
  e.strUoff(20, 31, 24);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, asStr);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Eq, nilKey);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, boolKey);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, intKey);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, floatKey);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, doubleKey);
  e.b(otherKey);

  e.bind(nilKey);
  e.adrLong(0, rt.keyTypedNil.label);
  e.b(done);

  e.bind(boolKey);
  e.cbz(20, falseKey);
  e.adrLong(0, rt.keyTypedTrue.label);
  e.b(done);
  e.bind(falseKey);
  e.adrLong(0, rt.keyTypedFalse.label);
  e.b(done);

  e.bind(intKey);
  e.adrLong(21, rt.keyTypedInt.label);
  e.b(concatPrefix);
  e.bind(floatKey);
  e.adrLong(21, rt.keyTypedFloat.label);
  e.b(concatPrefix);
  e.bind(doubleKey);
  e.adrLong(21, rt.keyTypedDouble.label);
  e.b(concatPrefix);

  // `prefix + str(value)`, over the argument window this frame reserves.
  e.bind(concatPrefix);
  e.strUoff(19, 31, 0);
  e.strUoff(20, 31, 8);
  e.addImm(0, 31, 0);
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(3, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 21);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  // Anything else: "\x01o" + its type name + ":" + its display text.
  e.bind(otherKey);
  e.ldrUoff(19, 31, 16);
  e.ldrUoff(20, 31, 24);
  e.strUoff(19, 31, 0);
  e.strUoff(20, 31, 8);
  e.addImm(0, 31, 0);
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(3, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, rt.keyTypedColon.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(21, 1);  // ":" + the text
  e.ldrUoff(19, 31, 16);
  e.ldrUoff(20, 31, 24);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.typeNameOf);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 21);
  e.bl(rt.concat);
  e.movReg(3, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, rt.keyTypedOther.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  // A string key keeps the literal rule: only its own \x01 needs an escape.
  e.bind(asStr);
  e.movReg(21, 20);
  e.ldrUoff(22, 21, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.cbz(22, noEscape);
  e.ldrb(22, 21, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.cmpImm(22, 1);
  e.bCond(Encoder::Ne, noEscape);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, escapePrefix);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 21);
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  e.bind(noEscape);
  e.movReg(0, 21);
  e.bind(done);
  e.addImm(31, 31, 32);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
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

// `oskel_map_has(map, name) -> 1/0`: whether the map carries the key at all.
// `mapGet` answers the *value*, so a field that holds nil is indistinguishable
// from a missing one; a class instance's fixed field set needs the difference.
void emitMapHas(Encoder& e, Encoder::Label label, Encoder::Label strEq) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label missing = e.newLabel();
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
  e.bCond(Encoder::Ge, missing);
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
  e.movz(0, 1);
  e.b(done);
  e.bind(missing);
  e.movz(0, 0);
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// `oskel_map_clone(map) -> AotMap*`: the entries and nothing else, so a clone
// of a class instance is a plain map -- the answer the VM, the WebAssembly
// backend and `map.clone()` all give. The class desugaring needs it: a child's
// method table is a clone of its parent's.
void emitMapClone(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);
  e.ldrUoff(0, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.bl(rt.mapNew);
  e.movReg(20, 0);
  e.movz(21, 0);
  e.bind(loop);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, done);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 21, 9);
  e.ldrUoff(11, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.addReg(10, 11, 10);
  e.movReg(0, 20);
  e.ldrUoff(1, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.ldrUoff(2, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.ldrUoff(3, 10, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
  e.ldrUoff(4, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(5, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  e.bl(rt.mapSet);
  e.addImm(21, 21, 1);
  e.b(loop);
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagMap));
  e.movReg(1, 20);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// (needleTag, needlePay, hayTag, hayPay) -> x0 kTagBool, x1 0/1: the `in`
// operator. An array is scanned with value equality, a map through its
// canonical key, a string by substring and a range by its integer bounds. The
// wording is the VM's, so the failures match the x86-64 helper's.
void emitContains(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label arr = e.newLabel();
  Encoder::Label arrLoop = e.newLabel();
  Encoder::Label map = e.newLabel();
  Encoder::Label str = e.newLabel();
  Encoder::Label range = e.newLabel();
  Encoder::Label rangeAsc = e.newLabel();
  Encoder::Label rangeAscIncl = e.newLabel();
  Encoder::Label rangeDescIncl = e.newLabel();
  Encoder::Label trueDone = e.newLabel();
  Encoder::Label falseDone = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failRangeType = e.newLabel();
  Encoder::Label failStrOperand = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(19, 0);  // needle tag
  e.movReg(20, 1);  // needle payload
  e.movReg(21, 2);  // haystack tag
  e.movReg(22, 3);  // haystack payload
  e.cmpImm(21, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, arr);
  e.cmpImm(21, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, map);
  e.cmpImm(21, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, str);
  e.cmpImm(21, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, range);
  e.b(failType);

  e.bind(arr);
  e.movz(23, 0);  // index
  e.ldrUoff(24, 22, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.bind(arrLoop);
  e.cmpReg(23, 24);
  e.bCond(Encoder::Ge, falseDone);
  e.ldrUoff(9, 22, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(10, 23, 4);
  e.addReg(10, 9, 10);
  e.ldrUoff(0, 10, 0);
  e.ldrUoff(1, 10, 8);
  e.movReg(2, 19);
  e.movReg(3, 20);
  e.bl(rt.eq);
  e.cbnz(1, trueDone);
  e.addImm(23, 23, 1);
  e.b(arrLoop);

  e.bind(map);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.mapKey);
  e.movReg(1, 0);
  e.movReg(0, 22);
  e.bl(rt.mapHas);
  e.cbnz(0, trueDone);
  e.b(falseDone);

  e.bind(str);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Ne, failStrOperand);
  e.movReg(0, 22);
  e.movReg(1, 20);
  e.bl(rt.strFind);
  e.cmpImm(0, 0);
  e.bCond(Encoder::Ge, trueDone);  // a found offset is non-negative
  e.b(falseDone);

  // A range contains an integer inside its bounds. An ascending range checks
  // `start <= value < end` (`<= end` when inclusive), a descending one the
  // mirror, and a descending exclusive range matches neither bound, exactly as
  // `ops::inRange` answers.
  e.bind(range);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failRangeType);
  e.ldrUoff(9, 22, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.ldrUoff(10, 22, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Le, rangeAsc);
  e.ldrUoff(11, 22, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.cbnz(11, rangeDescIncl);
  e.cmpReg(20, 10);
  e.bCond(Encoder::Le, falseDone);  // value <= end: outside
  e.cmpReg(20, 9);
  e.bCond(Encoder::Ge, falseDone);  // value >= start: outside
  e.b(trueDone);
  e.bind(rangeDescIncl);
  e.cmpReg(20, 10);
  e.bCond(Encoder::Lt, falseDone);  // value < end: outside
  e.cmpReg(20, 9);
  e.bCond(Encoder::Gt, falseDone);  // value > start: outside
  e.b(trueDone);
  e.bind(rangeAsc);
  e.ldrUoff(11, 22, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
  e.cbnz(11, rangeAscIncl);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, falseDone);  // value < start: outside
  e.cmpReg(20, 10);
  e.bCond(Encoder::Ge, falseDone);  // value >= end: outside
  e.b(trueDone);
  e.bind(rangeAscIncl);
  e.cmpReg(20, 9);
  e.bCond(Encoder::Lt, falseDone);  // value < start: outside
  e.cmpReg(20, 10);
  e.bCond(Encoder::Gt, falseDone);  // value > end: outside
  e.b(trueDone);

  e.bind(trueDone);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.movz(1, 1);
  e.b(done);
  e.bind(falseDone);
  e.movz(0, static_cast<std::uint16_t>(kTagBool));
  e.movz(1, 0);
  e.bind(done);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(failStrOperand);
  emitFailCall(e, rt.fail, rt.strMembershipOperand, false);
  e.bind(failRangeType);
  emitFailCall(e, rt.fail, rt.rangeIntType, false);

  // `operator 'in' is not supported for '<a>' and '<b>'`: the two type names
  // come from the same table `type()` reads, and the pieces are joined with the
  // string concatenation helper.
  e.bind(failType);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.bl(rt.typeNameOf);
  e.movReg(23, 0);
  e.movReg(0, 21);
  e.movReg(1, 22);
  e.bl(rt.typeNameOf);
  e.movReg(24, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, rt.badInPrefix.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 23);
  e.bl(rt.concat);
  e.movReg(23, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 23);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, rt.badInMid.label);
  e.bl(rt.concat);
  e.movReg(23, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 23);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 24);
  e.bl(rt.concat);
  e.movReg(23, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 23);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, rt.badInTail.label);
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(2, 0);  // no globals base: this path used x22 as scratch
  e.b(rt.fail);
}

// The prologue/epilogue of a runtime helper that keeps four register pairs. A
// helper that calls back into the runtime has to keep its state across the
// call, and every arm64 helper uses the same frame so the layout is uniform.
void emitArrayHelperPrologue(Encoder& e) {
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
}

void emitArrayHelperEpilogue(Encoder& e) {
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

// `xs.push(a, b, ...)`: every item of the caller's window is appended through
// the one index store, so the growth rule stays in `oskel_array_set`. The
// receiver is the result, as in the VM.
void emitArrayPush(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 1);  // count
  e.movReg(21, 2);  // window
  e.movz(22, 0);    // index
  e.bind(loop);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, done);
  e.lslImm(9, 22, 4);
  e.addReg(9, 21, 9);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 19);
  e.ldrUoff(1, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.bl(rt.arraySet);
  e.addImm(22, 22, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `xs.pop()`: the last item, with the length one shorter. An empty array
// answers nil, which is what the VM's `pop` does.
void emitArrayPop(Encoder& e, Encoder::Label label) {
  Encoder::Label empty = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cbz(20, empty);
  e.subImm(20, 20, 1);
  e.strUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(9, 20, 4);
  e.addReg(9, 21, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.b(done);
  e.bind(empty);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(done);
  emitArrayHelperEpilogue(e);
}

// `xs.shift()`: the first item, and every later one moves down a slot.
void emitArrayShift(Encoder& e, Encoder::Label label) {
  Encoder::Label empty = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label shifted = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cbz(20, empty);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldrUoff(23, 21, 0);  // the item the call answers
  e.ldrUoff(24, 21, 8);
  e.movz(22, 1);  // source index
  e.bind(loop);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, shifted);
  e.lslImm(9, 22, 4);
  e.addReg(9, 21, 9);
  e.ldrUoff(10, 9, 0);
  e.ldrUoff(11, 9, 8);
  e.subImm(12, 9, 16);
  e.strUoff(10, 12, 0);
  e.strUoff(11, 12, 8);
  e.addImm(22, 22, 1);
  e.b(loop);
  e.bind(shifted);
  e.subImm(20, 20, 1);
  e.strUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 23);
  e.movReg(1, 24);
  e.b(done);
  e.bind(empty);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(done);
  emitArrayHelperEpilogue(e);
}

// `xs.unshift(a, b, ...)`: variadic like `push`, and the arguments keep their
// order in front of the receiver. Appending every item through the one index
// store is what grows the storage, so the shift never allocates; then the
// original items move up `count` slots from the last one down (a source is read
// before it is overwritten) and the window is copied into the front.
void emitArrayUnshift(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label growLoop = e.newLabel();
  Encoder::Label grew = e.newLabel();
  Encoder::Label shiftLoop = e.newLabel();
  Encoder::Label shifted = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copied = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 1);  // count
  e.movReg(21, 2);  // window
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));  // len
  e.movz(23, 0);                                                         // index
  e.bind(growLoop);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, grew);
  e.lslImm(9, 23, 4);
  e.addReg(9, 21, 9);  // &window[index]
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 19);
  e.addReg(1, 22, 23);  // len + index
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(growLoop);
  e.bind(grew);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));  // block
  e.movReg(24, 22);                                                     // j = len
  e.bind(shiftLoop);
  e.cbz(24, shifted);
  e.subImm(24, 24, 1);
  e.lslImm(9, 24, 4);
  e.addReg(9, 23, 9);  // &block[j]
  e.addReg(10, 24, 20);
  e.lslImm(10, 10, 4);
  e.addReg(10, 23, 10);  // &block[j + count]
  e.ldrUoff(11, 9, 0);
  e.ldrUoff(12, 9, 8);
  e.strUoff(11, 10, 0);
  e.strUoff(12, 10, 8);
  e.b(shiftLoop);
  e.bind(shifted);
  e.movz(24, 0);  // index
  e.bind(copyLoop);
  e.cmpReg(24, 20);
  e.bCond(Encoder::Ge, copied);
  e.lslImm(9, 24, 4);
  e.addReg(9, 21, 9);  // &window[index]
  e.lslImm(10, 24, 4);
  e.addReg(10, 23, 10);  // &block[index]
  e.ldrUoff(11, 9, 0);
  e.ldrUoff(12, 9, 8);
  e.strUoff(11, 10, 0);
  e.strUoff(12, 10, 8);
  e.addImm(24, 24, 1);
  e.b(copyLoop);
  e.bind(copied);
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `xs.reverse()`: the receiver's own block is walked from both ends and each
// pair is swapped, so the array comes back reversed and nothing is allocated --
// the in-place pair of `reversed`.
void emitArrayReverse(Encoder& e, Encoder::Label label) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);                                                      // array
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));  // block
  e.movz(21, 0);                                                        // low
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cbz(22, done);
  e.subImm(22, 22, 1);  // high
  e.bind(loop);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Ge, done);
  e.lslImm(9, 21, 4);
  e.addReg(9, 20, 9);  // &block[low]
  e.lslImm(10, 22, 4);
  e.addReg(10, 20, 10);  // &block[high]
  e.ldrUoff(11, 9, 0);
  e.ldrUoff(12, 9, 8);
  e.ldrUoff(13, 10, 0);
  e.ldrUoff(14, 10, 8);
  e.strUoff(13, 9, 0);
  e.strUoff(14, 9, 8);
  e.strUoff(11, 10, 0);
  e.strUoff(12, 10, 8);
  e.addImm(21, 21, 1);
  e.subImm(22, 22, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `"<method>() index out of range (length " + str(length) + ")"`, the sentence
// the VM raises for an insertion or removal index outside the array. It never
// returns: it hands the text to `fail`.
void emitIndexRangeFail(Encoder& e, const Runtime& rt, const Message& prefix, int lenReg) {
  e.subImm(31, 31, 32);
  e.strUoff(lenReg, 31, 0);
  e.movz(9, static_cast<std::uint16_t>(kTagInt));
  e.strUoff(9, 31, 16);
  e.strUoff(lenReg, 31, 24);
  e.addImm(0, 31, 16);
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(10, 1);  // the rendered length
  e.addImm(31, 31, 32);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, prefix.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, 10);
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 9);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, rt.closeParen.label);
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  // Both callers are array-helper bodies, whose prologue saved the globals
  // base, so the failure names its source position, as the VM's.
  emitFrameBase(e, 2);
  e.b(rt.fail);
}


// `xs.insert(i, v)`: the item lands at `i`, counted from the end when negative
// and clamped to the ends, which is the VM's rule for an insertion point.
void emitArrayInsert(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label nonNegative = e.newLabel();
  Encoder::Label inRange = e.newLabel();
  Encoder::Label outOfRange = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label shifted = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 1);  // index
  e.movReg(21, 2);  // tag
  e.movReg(22, 3);  // payload
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, nonNegative);
  e.addReg(20, 20, 23);
  e.bind(nonNegative);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 23);
  e.bCond(Encoder::Le, inRange);
  e.bind(outOfRange);
  emitIndexRangeFail(e, rt, rt.insertRangePrefix, 23);
  e.bind(inRange);
  // Append first (that is the growth), then move the tail up one slot.
  e.movReg(0, 19);
  e.movReg(1, 23);
  e.movReg(2, 21);
  e.movReg(3, 22);
  e.bl(rt.arraySet);
  e.ldrUoff(24, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  // The tail moves up one slot, last item first, so nothing is overwritten
  // before it is read.
  e.movReg(25, 23);
  e.subImm(25, 25, 1);
  e.bind(loop);
  e.cmpReg(25, 20);
  e.bCond(Encoder::Lt, shifted);
  e.lslImm(9, 25, 4);
  e.addReg(9, 24, 9);
  e.ldrUoff(10, 9, 0);
  e.ldrUoff(11, 9, 8);
  e.addImm(12, 9, 16);
  e.strUoff(10, 12, 0);
  e.strUoff(11, 12, 8);
  e.subImm(25, 25, 1);
  e.b(loop);
  e.bind(shifted);
  e.lslImm(9, 20, 4);
  e.addReg(9, 24, 9);
  e.strUoff(21, 9, 0);
  e.strUoff(22, 9, 8);
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `xs.removeAt(i)`: the item at `i` (from the end when negative) comes back and
// the tail moves down a slot. An index outside the array is the image's own
// out-of-range failure.
void emitArrayRemoveAt(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label nonNegative = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label shifted = e.newLabel();
  Encoder::Label outOfRange = e.newLabel();
  Encoder::Label exit = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 1);  // index
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, nonNegative);
  e.addReg(20, 20, 21);
  e.bind(nonNegative);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Lt, outOfRange);
  e.cmpReg(20, 21);
  e.bCond(Encoder::Ge, outOfRange);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(9, 20, 4);
  e.addReg(9, 22, 9);
  e.ldrUoff(23, 9, 0);  // the item the call answers
  e.ldrUoff(24, 9, 8);
  e.movReg(25, 20);  // source index
  e.addImm(25, 25, 1);
  e.bind(loop);
  e.cmpReg(25, 21);
  e.bCond(Encoder::Ge, shifted);
  e.lslImm(10, 25, 4);
  e.addReg(10, 22, 10);
  e.ldrUoff(11, 10, 0);
  e.ldrUoff(12, 10, 8);
  e.subImm(13, 10, 16);
  e.strUoff(11, 13, 0);
  e.strUoff(12, 13, 8);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(shifted);
  e.subImm(21, 21, 1);
  e.strUoff(21, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 23);
  e.movReg(1, 24);
  e.b(exit);
  e.bind(outOfRange);
  emitIndexRangeFail(e, rt, rt.removeAtRangePrefix, 21);
  e.bind(exit);
  emitArrayHelperEpilogue(e);
}

// `xs.clear()`: the length drops to zero, the storage stays. The receiver is
// the result, as in the VM.
void emitArrayClear(Encoder& e, Encoder::Label label) {
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.movz(9, 0);
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `xs.indexOf(v)`: the first position whose item compares equal, or -1.
void emitArrayIndexOf(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label absent = e.newLabel();
  Encoder::Label exit = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 1);  // tag
  e.movReg(21, 2);  // payload
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(24, 0);  // index
  e.bind(loop);
  e.cmpReg(24, 22);
  e.bCond(Encoder::Ge, absent);
  e.lslImm(9, 24, 4);
  e.addReg(9, 23, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.movReg(2, 20);
  e.movReg(3, 21);
  e.bl(rt.eq);
  e.cbnz(1, found);
  e.addImm(24, 24, 1);
  e.b(loop);
  e.bind(found);
  e.movReg(0, 24);
  e.b(exit);
  e.bind(absent);
  e.movn(0, 0);
  e.bind(exit);
  emitArrayHelperEpilogue(e);
}

// `xs.join(sep)`: each item through the display renderer, the separator between
// them, appended into one `AotStringBuilder` and copied out once at the end, so
// the work is linear in the result (the x86-64 `emitArrayJoinMethod` shape).
void emitArrayJoin(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label first = e.newLabel();
  Encoder::Label appended = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(20, 2);  // separator payload, 0 when there is none
  {
    // A separator that is not a string is rendered through `str()`, in a
    // one-element window above the parked state, as each item is.
    Encoder::Label sepDone = e.newLabel();
    e.cmpImm(1, static_cast<std::uint32_t>(kTagStr));
    e.bCond(Encoder::Eq, sepDone);
    e.cbz(1, sepDone);
    e.subImm(31, 31, 112);
    e.strUoff(1, 31, 96);
    e.strUoff(2, 31, 104);
    e.stpOff(19, 20, 31, 0);
    e.addImm(0, 31, 96);
    e.movz(1, 1);
    e.bl(rt.toStr);
    e.ldpOff(19, 20, 31, 0);
    e.addImm(31, 31, 112);
    e.movReg(20, 1);
    e.bind(sepDone);
  }
  e.bl(rt.sbNew);
  e.movReg(21, 0);  // builder
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(24, 0);  // index
  e.bind(loop);
  e.cmpReg(24, 22);
  e.bCond(Encoder::Ge, appended);
  e.cbz(24, first);
  e.cbz(20, first);
  e.movReg(0, 21);
  e.movReg(1, 20);
  e.bl(rt.sbAppend);
  e.bind(first);
  e.lslImm(9, 24, 4);
  e.addReg(9, 23, 9);
  e.ldrUoff(10, 9, 0);
  e.ldrUoff(11, 9, 8);
  // The item through `str()`: a one-element window above the parked state,
  // because the renderer is a builtin body and clobbers every scratch register
  // this helper keeps its state in.
  e.subImm(31, 31, 112);
  e.strUoff(10, 31, 96);
  e.strUoff(11, 31, 104);
  e.stpOff(19, 20, 31, 0);
  e.stpOff(21, 22, 31, 2);
  e.stpOff(23, 24, 31, 4);
  e.addImm(0, 31, 96);
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(9, 1);
  e.ldpOff(19, 20, 31, 0);
  e.ldpOff(21, 22, 31, 2);
  e.ldpOff(23, 24, 31, 4);
  e.addImm(31, 31, 112);
  e.movReg(0, 21);
  e.movReg(1, 9);
  e.bl(rt.sbAppend);
  e.addImm(24, 24, 1);
  e.b(loop);
  e.bind(appended);
  e.movReg(0, 21);
  e.bl(rt.sbFinish);  // answers the AotString in x0, the array-method convention
  emitArrayHelperEpilogue(e);
}

// `xs.slice(start?, end?)`: a fresh array over the selected items, with a bound
// counted from the end when negative and clamped to the array, and `end` never
// before `start` -- the VM's rule.
void emitArraySlice(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label haveStart = e.newLabel();
  Encoder::Label startNonNegative = e.newLabel();
  Encoder::Label startNotPastEnd = e.newLabel();
  Encoder::Label startClamped = e.newLabel();
  Encoder::Label haveEnd = e.newLabel();
  Encoder::Label endNonNegative = e.newLabel();
  Encoder::Label endNotPastEnd = e.newLabel();
  Encoder::Label endNotBeforeStart = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cbnz(1, haveStart);
  e.movz(20, 0);
  e.b(startNonNegative);
  e.bind(haveStart);
  e.movReg(20, 2);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, startNonNegative);
  e.addReg(20, 20, 22);
  e.bind(startNonNegative);
  e.cmpImm(20, 0);
  e.bCond(Encoder::Ge, startNotPastEnd);
  e.movz(20, 0);
  e.bind(startNotPastEnd);
  e.cmpReg(20, 22);
  e.bCond(Encoder::Le, startClamped);
  e.movReg(20, 22);
  e.bind(startClamped);
  e.cbnz(3, haveEnd);
  e.movReg(21, 22);
  e.b(endNonNegative);
  e.bind(haveEnd);
  e.movReg(21, 4);
  e.cmpImm(21, 0);
  e.bCond(Encoder::Ge, endNonNegative);
  e.addReg(21, 21, 22);
  e.bind(endNonNegative);
  e.cmpImm(21, 0);
  e.bCond(Encoder::Ge, endNotPastEnd);
  e.movz(21, 0);
  e.bind(endNotPastEnd);
  e.cmpReg(21, 22);
  e.bCond(Encoder::Le, endNotBeforeStart);
  e.movReg(21, 22);
  e.bind(endNotBeforeStart);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, loop);
  e.movReg(21, 20);
  e.bind(loop);
  e.subReg(25, 21, 20);  // count
  e.movReg(0, 25);
  e.bl(rt.arrayNew);
  e.movReg(23, 0);
  e.movz(24, 0);
  Encoder::Label copy = e.newLabel();
  Encoder::Label copied = e.newLabel();
  e.bind(copy);
  e.cmpReg(24, 25);
  e.bCond(Encoder::Ge, copied);
  e.addReg(9, 20, 24);
  e.lslImm(10, 9, 4);
  e.ldrUoff(11, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(10, 11, 10);
  e.ldrUoff(2, 10, 0);
  e.ldrUoff(3, 10, 8);
  e.movReg(0, 23);
  e.movReg(1, 24);
  e.bl(rt.arraySet);
  e.addImm(24, 24, 1);
  e.b(copy);
  e.bind(copied);
  e.movReg(0, 23);
  e.b(done);
  e.bind(done);
  emitArrayHelperEpilogue(e);
}

// `xs.clone()`: a fresh array holding the same items.
void emitArrayClone(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 20);
  e.bl(rt.arrayNew);
  e.movReg(21, 0);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, done);
  e.lslImm(9, 23, 4);
  e.addReg(9, 22, 9);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 21);
  e.movReg(1, 23);
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 21);
  emitArrayHelperEpilogue(e);
}

// `xs.reversed()`: a fresh array with the items in the opposite order.
void emitArrayReversed(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 20);
  e.bl(rt.arrayNew);
  e.movReg(21, 0);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, done);
  e.subReg(9, 20, 23);
  e.subImm(9, 9, 1);
  e.lslImm(9, 9, 4);
  e.addReg(9, 22, 9);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 21);
  e.movReg(1, 23);
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 21);
  emitArrayHelperEpilogue(e);
}

// `xs.concat(other)`: a fresh array with the receiver's items followed by the
// other array's. The dispatch has already checked that the argument is an
// array.
void emitArrayConcat(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loopA = e.newLabel();
  Encoder::Label loopB = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // array
  e.movReg(24, 1);  // other
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(21, 24, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.addReg(0, 20, 21);
  e.bl(rt.arrayNew);
  e.movReg(25, 0);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(23, 0);
  e.bind(loopA);
  e.cmpReg(23, 20);
  e.bCond(Encoder::Ge, loopB);
  e.lslImm(9, 23, 4);
  e.addReg(9, 22, 9);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 25);
  e.movReg(1, 23);
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(loopA);
  e.bind(loopB);
  e.movz(23, 0);
  e.ldrUoff(22, 24, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  Encoder::Label loopC = e.newLabel();
  e.bind(loopC);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, done);
  e.lslImm(9, 23, 4);
  e.addReg(9, 22, 9);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 25);
  e.addReg(1, 20, 23);
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(loopC);
  e.bind(done);
  e.movReg(0, 25);
  emitArrayHelperEpilogue(e);
}

// Structural equality (PHASE 10.3f): two arrays are equal when their lengths
// and every element pair are, two maps when every key of the first is present
// in the second with an equal value. `x5` carries the recursion depth so two
// distinct cyclic structures terminate instead of recursing for ever; the
// identity short-circuit is what answers the common `x == x` without a walk.
void emitDeepEqual(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label inDepth = e.newLabel();
  Encoder::Label scalar = e.newLabel();
  Encoder::Label arrayCase = e.newLabel();
  Encoder::Label mapCase = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // tag of a
  e.movReg(20, 1);  // payload of a
  e.movReg(21, 2);  // tag of b
  e.movReg(23, 3);  // payload of b
  e.movReg(24, 5);  // depth
  e.cmpImm(24, 64);
  e.bCond(Encoder::Lt, inDepth);
  e.movz(0, 1);
  emitArrayHelperEpilogue(e);
  e.bind(inDepth);
  // A different tag still goes through `eq`: it is what promotes an `int`
  // against a `float`/`double`, and it answers false for every other pair.
  e.cmpReg(19, 21);
  e.bCond(Encoder::Ne, scalar);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagArray));
  e.bCond(Encoder::Eq, arrayCase);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagMap));
  e.bCond(Encoder::Eq, mapCase);
  e.bind(scalar);
  e.movReg(0, 19);
  e.movReg(1, 20);
  e.movReg(2, 21);
  e.movReg(3, 23);
  e.bl(rt.eq);
  e.movReg(0, 1);
  emitArrayHelperEpilogue(e);
  e.bind(arrayCase);
  e.movReg(0, 20);
  e.movReg(1, 23);
  e.movReg(5, 24);
  e.bl(rt.arrayEqual);
  emitArrayHelperEpilogue(e);
  e.bind(mapCase);
  e.movReg(0, 20);
  e.movReg(1, 23);
  e.movReg(5, 24);
  e.bl(rt.mapEqual);
  emitArrayHelperEpilogue(e);
}

void emitArrayEqual(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label equal = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // a
  e.movReg(20, 1);  // b
  e.movReg(24, 5);  // depth
  e.cmpReg(19, 20);
  e.bCond(Encoder::Eq, equal);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cmpReg(21, 23);
  e.bCond(Encoder::Ne, done);
  e.ldrUoff(25, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldrUoff(26, 20, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, equal);
  e.lslImm(9, 23, 4);
  e.addReg(10, 26, 9);
  e.addReg(9, 25, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.ldrUoff(2, 10, 0);
  e.ldrUoff(3, 10, 8);
  e.addImm(5, 24, 1);
  e.bl(rt.deepEqual);
  e.cbz(0, done);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(equal);
  e.movz(0, 1);
  emitArrayHelperEpilogue(e);
  e.bind(done);
  e.movz(0, 0);
  emitArrayHelperEpilogue(e);
}

void emitMapEqual(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label equal = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // a
  e.movReg(20, 1);  // b
  e.movReg(24, 5);  // depth
  e.cmpReg(19, 20);
  e.bCond(Encoder::Eq, equal);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.cmpReg(21, 23);
  e.bCond(Encoder::Ne, done);
  e.ldrUoff(25, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, equal);
  // The entry's canonical key is the text itself, so the key lookup is the
  // map's own `has`, and a miss means the maps differ.
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 23, 9);
  e.addReg(26, 25, 10);
  e.movReg(0, 20);
  e.ldrUoff(1, 26, 0);
  e.bl(rt.mapHas);
  e.cbz(0, done);
  e.movReg(0, 20);
  e.ldrUoff(1, 26, 0);
  e.bl(rt.mapGet);
  e.movReg(2, 0);
  e.movReg(3, 1);
  e.ldrUoff(0, 26, 8);
  e.ldrUoff(1, 26, 16);
  e.addImm(5, 24, 1);
  e.bl(rt.deepEqual);
  e.cbz(0, done);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(equal);
  e.movz(0, 1);
  emitArrayHelperEpilogue(e);
  e.bind(done);
  e.movz(0, 0);
  emitArrayHelperEpilogue(e);
}

// The callback methods: the receiver's items are passed one at a time to the
// program's own closure through `oskel_call`, so the window is built on this
// frame -- one 16-byte value, or two for `reduce`. Two registers are not theirs
// to touch: x22 is the globals base a callback body reads its globals through,
// and x27/x28 are the arena cursor and end, so the strings a callback builds
// stay allocated for the caller.
void emitArrayCallbackPrologue(Encoder& e) {
  emitArrayHelperPrologue(e);
  e.subImm(31, 31, 32);  // the argument window
}

void emitArrayCallbackEpilogue(Encoder& e) {
  e.addImm(31, 31, 32);
  emitArrayHelperEpilogue(e);
}

// The VM's truthiness: a bool answers its payload, everything but nil is true.
void emitTruthyInX9(Encoder& e) {
  Encoder::Label notBool = e.newLabel();
  Encoder::Label falsy = e.newLabel();
  Encoder::Label have = e.newLabel();
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Ne, notBool);
  e.movReg(9, 1);
  e.b(have);
  e.bind(notBool);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
  e.bCond(Encoder::Ne, falsy);
  e.movz(9, 0);
  e.b(have);
  e.bind(falsy);
  e.movz(9, 1);
  e.bind(have);
}

// Item `index` of x19 into the window at sp, and the call itself. The item is
// read back from the array afterwards rather than kept across the call: x9-x16
// do not survive it.
void emitCallbackItem(Encoder& e, int indexReg, int windowSlot) {
  e.lslImm(9, indexReg, 4);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(9, 10, 9);
  e.ldrUoff(11, 9, 0);
  e.ldrUoff(12, 9, 8);
  e.addImm(9, 31, 0);
  const auto offset = static_cast<std::uint32_t>(16 * windowSlot);
  e.strUoff(11, 9, offset);
  e.strUoff(12, 9, offset + 8);
}

void emitCallbackCall(Encoder& e, const Runtime& rt, int argc) {
  e.movReg(0, 20);
  e.movReg(1, 21);
  e.movz(2, static_cast<std::uint16_t>(argc));
  e.addImm(3, 31, 0);
  e.bl(rt.call);
}

// `xs.sum()`: the total, an int while every item is one and a double as soon as
// one is not. The int path wraps, as the VM's does; a non-number raises.
void emitArraySum(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label asDouble = e.newLabel();
  Encoder::Label addDouble = e.newLabel();
  Encoder::Label next = e.newLabel();
  Encoder::Label bad = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(21, 0);      // index
  e.movz(23, 1);      // every item so far is an int
  e.movz(24, 0);      // the int total
  e.fmovToFp(0, 31);  // the double total
  e.bind(loop);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.lslImm(9, 21, 4);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(9, 10, 9);
  e.ldrUoff(11, 9, 0);  // tag
  e.ldrUoff(12, 9, 8);  // payload
  e.cmpImm(11, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, asDouble);
  e.cbz(23, addDouble);
  e.addReg(24, 24, 12);
  e.b(next);
  e.bind(addDouble);
  e.scvtf(1, 12);
  e.fadd(0, 0, 1);
  e.b(next);
  e.bind(asDouble);
  // A float's payload is already the binary64 the value holds; a double's is
  // its own bits. Everything else is the VM's sentence.
  e.cmpImm(11, static_cast<std::uint32_t>(kTagFloat));
  Encoder::Label isDouble = e.newLabel();
  e.bCond(Encoder::Eq, isDouble);
  e.cmpImm(11, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Ne, bad);
  e.bind(isDouble);
  Encoder::Label seeded = e.newLabel();
  e.cbz(23, seeded);
  e.scvtf(0, 24);
  e.movz(23, 0);
  e.bind(seeded);
  e.fmovToFp(1, 12);
  e.fadd(0, 0, 1);
  e.bind(next);
  e.addImm(21, 21, 1);
  e.b(loop);
  e.bind(bad);
  emitFailCall(e, rt.fail, rt.sumExpectsNumbers);
  e.bind(done);
  Encoder::Label asInt = e.newLabel();
  e.cbnz(23, asInt);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  emitArrayHelperEpilogue(e);
  e.bind(asInt);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 24);
  emitArrayHelperEpilogue(e);
}

// `xs.sort([cmp])` and `xs.sorted([cmp])`: a stable bottom-up merge sort. The
// VM sorts with `std::stable_sort`, so a merge takes from the right run only
// when the right element is *strictly* less than the left one -- taking the
// right on a tie would reorder equal keys and diverge on any comparator that
// treats distinct items as equal. The sort runs over a copy, so a comparator
// that raises leaves the receiver untouched; `sort` commits the copy back and
// answers the receiver, `sorted` answers a fresh array.
//
// x19 receiver, x20/x21 the comparator, x23 length, x24 "a comparator was
// given", x25/x26 the two work arrays. x22 is the globals base and x27/x28 are
// never touched. The merge state lives on the frame: a comparator call is the
// one thing in here that may clobber a scratch register.
void emitArraySort(Encoder& e, Encoder::Label label, const Runtime& rt, int mode,
                   const Message& comparatorMustReturnBool) {
  constexpr std::uint32_t kWidth = 32;
  constexpr std::uint32_t kLo = 40;
  constexpr std::uint32_t kMid = 48;
  constexpr std::uint32_t kHi = 56;
  constexpr std::uint32_t kI = 64;
  constexpr std::uint32_t kJ = 72;
  constexpr std::uint32_t kK = 80;
  constexpr std::uint32_t kFrame = 96;

  Encoder::Label widthLoop = e.newLabel();
  Encoder::Label passDone = e.newLabel();
  Encoder::Label runLoop = e.newLabel();
  Encoder::Label midFits = e.newLabel();
  Encoder::Label hiFits = e.newLabel();
  Encoder::Label mergeLoop = e.newLabel();
  Encoder::Label drainLeft = e.newLabel();
  Encoder::Label drainRight = e.newLabel();
  Encoder::Label runAdvance = e.newLabel();
  Encoder::Label takeLeft = e.newLabel();
  Encoder::Label takeRight = e.newLabel();
  Encoder::Label haveAnswer = e.newLabel();
  Encoder::Label comparatorAnswer = e.newLabel();
  Encoder::Label noComparator = e.newLabel();
  Encoder::Label runDoneTail = e.newLabel();
  Encoder::Label commitLoop = e.newLabel();
  Encoder::Label commitDone = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label finish = e.newLabel();

  // dst[k] = src[slot]: the index comes from its frame slot, so the copy owns
  // x9-x15 and the caller re-reads what it needs afterwards.
  const auto copyEntryAt = [&](std::uint32_t indexSlot) {
    e.addImm(9, 31, 0);
    e.ldrUoff(10, 9, indexSlot);
    e.lslImm(11, 10, 4);
    e.ldrUoff(12, 25, static_cast<std::uint32_t>(kAotArrayItemsOffset));
    e.addReg(11, 12, 11);
    e.ldrUoff(12, 11, 0);
    e.ldrUoff(13, 11, 8);
    e.ldrUoff(14, 9, kK);
    e.lslImm(15, 14, 4);
    e.ldrUoff(11, 26, static_cast<std::uint32_t>(kAotArrayItemsOffset));
    e.addReg(11, 11, 15);
    e.strUoff(12, 11, 0);
    e.strUoff(13, 11, 8);
  };
  // slot += 1, with sp re-established first.
  const auto bump = [&](std::uint32_t slotOffset) {
    e.addImm(9, 31, 0);
    e.ldrUoff(10, 9, slotOffset);
    e.addImm(10, 10, 1);
    e.strUoff(10, 9, slotOffset);
  };

  e.bind(label);
  // The window at sp, the merge state above it: one reservation, because the
  // comparator call reads its two arguments from the frame's own base.
  emitArrayHelperPrologue(e);
  e.subImm(31, 31, kFrame);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.movReg(24, 3);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));

  // Two work arrays of `len` items each. The sort never grows them, so each is
  // exactly the receiver's own item block, and `sorted` can answer one as is.
  e.movReg(0, 23);
  e.bl(rt.arrayNew);
  e.movReg(25, 0);
  e.movReg(0, 23);
  e.bl(rt.arrayNew);
  e.movReg(26, 0);

  // The receiver's items into the first work array.
  e.movz(15, 0);
  e.bind(copyLoop);
  e.cmpReg(15, 23);
  e.bCond(Encoder::Ge, copyDone);
  e.lslImm(13, 15, 4);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(9, 10, 13);
  e.ldrUoff(10, 9, 0);
  e.ldrUoff(11, 9, 8);
  e.ldrUoff(12, 25, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(12, 12, 13);
  e.strUoff(10, 12, 0);
  e.strUoff(11, 12, 8);
  e.addImm(15, 15, 1);
  e.b(copyLoop);
  e.bind(copyDone);

  e.addImm(9, 31, 0);
  e.movz(10, 1);
  e.strUoff(10, 9, kWidth);
  e.bind(widthLoop);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kWidth);
  e.cmpReg(10, 23);
  e.bCond(Encoder::Ge, finish);
  e.movz(10, 0);
  e.strUoff(10, 9, kLo);

  e.bind(runLoop);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kLo);
  e.cmpReg(10, 23);
  e.bCond(Encoder::Ge, passDone);
  // mid = min(lo + width, len), hi = min(lo + 2 * width, len)
  e.ldrUoff(11, 9, kWidth);
  e.addReg(12, 10, 11);
  e.cmpReg(12, 23);
  e.bCond(Encoder::Le, midFits);
  e.movReg(12, 23);
  e.bind(midFits);
  e.strUoff(12, 9, kMid);
  e.addReg(12, 12, 11);
  e.cmpReg(12, 23);
  e.bCond(Encoder::Le, hiFits);
  e.movReg(12, 23);
  e.bind(hiFits);
  e.strUoff(12, 9, kHi);
  e.strUoff(10, 9, kI);
  e.ldrUoff(12, 9, kMid);
  e.strUoff(12, 9, kJ);
  e.strUoff(10, 9, kK);

  e.bind(mergeLoop);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kI);
  e.ldrUoff(11, 9, kMid);
  e.cmpReg(10, 11);
  e.bCond(Encoder::Ge, drainRight);
  e.ldrUoff(12, 9, kJ);
  e.ldrUoff(13, 9, kHi);
  e.cmpReg(12, 13);
  e.bCond(Encoder::Ge, drainLeft);
  // The window is upward: the right element is argument zero, the left one
  // argument one, so `less(right, left)` reads as written.
  e.ldrUoff(14, 25, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.lslImm(15, 12, 4);
  e.addReg(15, 14, 15);
  e.ldrUoff(10, 15, 0);
  e.ldrUoff(11, 15, 8);
  e.addImm(12, 31, 0);
  e.strUoff(10, 12, 0);
  e.strUoff(11, 12, 8);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kI);
  e.lslImm(15, 10, 4);
  e.addReg(15, 14, 15);
  e.ldrUoff(10, 15, 0);
  e.ldrUoff(11, 15, 8);
  e.addImm(12, 31, 0);
  e.strUoff(10, 12, 16);
  e.strUoff(11, 12, 24);
  e.cbz(24, noComparator);
  e.movReg(0, 20);
  e.movReg(1, 21);
  e.movz(2, 2);
  e.addImm(3, 31, 0);
  e.bl(rt.call);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, comparatorAnswer);
  emitFailCall(e, rt.fail, comparatorMustReturnBool);
  // The answer is the payload; the two paths meet on x0 = 0/1.
  e.bind(comparatorAnswer);
  e.movReg(0, 1);
  e.b(haveAnswer);
  e.bind(noComparator);
  e.addImm(12, 31, 0);
  e.ldrUoff(0, 12, 0);
  e.ldrUoff(1, 12, 8);
  e.ldrUoff(2, 12, 16);
  e.ldrUoff(3, 12, 24);
  e.bl(rt.lt);
  e.movReg(0, 1);
  e.bind(haveAnswer);
  e.cbnz(0, takeRight);

  e.bind(takeLeft);
  copyEntryAt(kI);
  bump(kI);
  e.b(runAdvance);

  e.bind(takeRight);
  copyEntryAt(kJ);
  bump(kJ);

  e.bind(runAdvance);
  bump(kK);
  e.b(mergeLoop);

  // One run's tail, whichever side ran out.
  e.bind(drainLeft);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kI);
  e.ldrUoff(11, 9, kMid);
  e.cmpReg(10, 11);
  e.bCond(Encoder::Ge, runDoneTail);
  copyEntryAt(kI);
  bump(kI);
  bump(kK);
  e.b(drainLeft);

  e.bind(drainRight);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kJ);
  e.ldrUoff(11, 9, kHi);
  e.cmpReg(10, 11);
  e.bCond(Encoder::Ge, runDoneTail);
  copyEntryAt(kJ);
  bump(kJ);
  bump(kK);
  e.b(drainRight);

  e.bind(runDoneTail);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kHi);
  e.strUoff(10, 9, kLo);
  e.b(runLoop);

  e.bind(passDone);
  // Swap the two work arrays and double the run width.
  e.movReg(9, 25);
  e.movReg(25, 26);
  e.movReg(26, 9);
  e.addImm(9, 31, 0);
  e.ldrUoff(10, 9, kWidth);
  e.lslImm(10, 10, 1);
  e.strUoff(10, 9, kWidth);
  e.b(widthLoop);

  e.bind(finish);
  if (mode == 0) {
    // Commit the sorted copy back over the receiver's own items.
    e.movz(15, 0);
    e.bind(commitLoop);
    e.cmpReg(15, 23);
    e.bCond(Encoder::Ge, commitDone);
    e.lslImm(13, 15, 4);
    e.ldrUoff(10, 25, static_cast<std::uint32_t>(kAotArrayItemsOffset));
    e.addReg(9, 10, 13);
    e.ldrUoff(10, 9, 0);
    e.ldrUoff(11, 9, 8);
    e.ldrUoff(12, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
    e.addReg(12, 12, 13);
    e.strUoff(10, 12, 0);
    e.strUoff(11, 12, 8);
    e.addImm(15, 15, 1);
    e.b(commitLoop);
    e.bind(commitDone);
    e.movz(0, static_cast<std::uint16_t>(kTagArray));
    e.movReg(1, 19);
  } else {
    e.strUoff(23, 25, static_cast<std::uint32_t>(kAotArrayLengthOffset));
    e.movz(0, static_cast<std::uint16_t>(kTagArray));
    e.movReg(1, 25);
  }
  e.addImm(31, 31, kFrame);
  emitArrayHelperEpilogue(e);
}

// `xs.map(fn)`: a fresh array of the answers.// `xs.map(fn)`: a fresh array of the answers.
void emitArrayMap(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 23);
  e.bl(rt.arrayNew);
  e.movReg(24, 0);
  e.movz(25, 0);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, done);
  emitCallbackItem(e, 25, 0);
  emitCallbackCall(e, rt, 1);
  e.movReg(2, 0);
  e.movReg(3, 1);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.bl(rt.arraySet);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 24);
  emitArrayCallbackEpilogue(e);
}

// `xs.filter(fn)`: the items whose answer is truthy, in order.
void emitArrayFilter(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label keep = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movReg(0, 23);
  e.bl(rt.arrayNew);
  e.movReg(24, 0);  // out
  e.movz(25, 0);    // index
  e.movz(26, 0);    // kept
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, done);
  emitCallbackItem(e, 25, 0);
  emitCallbackCall(e, rt, 1);
  emitTruthyInX9(e);
  e.cbnz(9, keep);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(keep);
  emitCallbackItem(e, 25, 0);
  e.addImm(9, 31, 0);
  e.ldrUoff(2, 9, 0);
  e.ldrUoff(3, 9, 8);
  e.movReg(0, 24);
  e.movReg(1, 26);
  e.bl(rt.arraySet);
  e.addImm(26, 26, 1);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 24);
  emitArrayCallbackEpilogue(e);
}

// `xs.each(fn)`: the answers are dropped and the receiver is answered.
void emitArrayEach(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(25, 0);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, done);
  emitCallbackItem(e, 25, 0);
  emitCallbackCall(e, rt, 1);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 19);
  emitArrayCallbackEpilogue(e);
}

// `xs.find(fn)`: the first item whose answer is truthy, or nil.
void emitArrayFind(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label missing = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(25, 0);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, missing);
  emitCallbackItem(e, 25, 0);
  emitCallbackCall(e, rt, 1);
  emitTruthyInX9(e);
  e.cbnz(9, found);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(found);
  e.lslImm(9, 25, 4);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.addReg(9, 10, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.b(done);
  e.bind(missing);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(done);
  emitArrayCallbackEpilogue(e);
}

// `xs.any(fn)` (mode 0) and `xs.all(fn)` (mode 1) in x3, answering 0/1.
void emitArrayAnyAll(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label yes = e.newLabel();
  Encoder::Label no = e.newLabel();
  Encoder::Label allMode = e.newLabel();
  Encoder::Label next = e.newLabel();
  Encoder::Label notAll = e.newLabel();
  Encoder::Label falsy = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.movReg(21, 2);
  e.movReg(26, 3);  // mode
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(25, 0);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, no);
  emitCallbackItem(e, 25, 0);
  emitCallbackCall(e, rt, 1);
  emitTruthyInX9(e);
  // `any` stops at the first truthy answer, `all` at the first falsy one.
  e.cbnz(26, allMode);
  e.cbnz(9, yes);
  e.b(next);
  e.bind(allMode);
  e.cbz(9, falsy);
  e.bind(next);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(yes);
  e.movz(0, 1);
  e.b(done);
  e.bind(no);
  e.cbz(26, notAll);
  e.movz(0, 1);  // `all` reached the end with no falsy answer
  e.b(done);
  e.bind(notAll);
  e.bind(falsy);
  e.movz(0, 0);
  e.b(done);
  e.bind(done);
  emitArrayCallbackEpilogue(e);
}

// `xs.reduce(fn[, initial])`: the accumulator is threaded through the window.
// Without an initial value the first item seeds it, and an empty array is the
// VM's dedicated failure.
void emitArrayReduce(Encoder& e, Encoder::Label label, const Runtime& rt,
                     const Message& emptyFail) {
  Encoder::Label noInitial = e.newLabel();
  Encoder::Label seed = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayCallbackPrologue(e);
  e.movReg(19, 0);  // arr
  e.movReg(20, 1);  // fn tag
  e.movReg(21, 2);  // fn payload
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.cbz(3, noInitial);
  e.movReg(24, 4);  // accumulator tag
  e.movReg(26, 5);  // accumulator payload
  e.movz(25, 0);
  e.b(loop);
  e.bind(noInitial);
  e.cbnz(23, seed);
  emitFailCall(e, rt.fail, emptyFail);
  e.bind(seed);
  e.ldrUoff(10, 19, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldrUoff(24, 10, 0);
  e.ldrUoff(26, 10, 8);
  e.movz(25, 1);
  e.bind(loop);
  e.cmpReg(25, 23);
  e.bCond(Encoder::Ge, done);
  // The accumulator is argument zero, the item argument one.
  emitCallbackItem(e, 25, 1);
  e.addImm(9, 31, 0);
  e.strUoff(24, 9, 0);
  e.strUoff(26, 9, 8);
  emitCallbackCall(e, rt, 2);
  e.movReg(24, 0);
  e.movReg(26, 1);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 24);
  e.movReg(1, 26);
  emitArrayCallbackEpilogue(e);
}

// `oskel_map_delete(map, key) -> long`: the entry goes and the tail moves down
// a slot; 1 when it was there, 0 otherwise.
void emitMapDelete(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label found = e.newLabel();
  Encoder::Label shift = e.newLabel();
  Encoder::Label compacted = e.newLabel();
  Encoder::Label missing = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // map
  e.movReg(20, 1);  // key
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.movz(23, 0);
  e.bind(loop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, missing);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 23, 9);
  e.addReg(10, 22, 10);
  e.ldrUoff(11, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.movReg(0, 11);
  e.movReg(1, 20);
  e.bl(rt.strEq);
  e.cbnz(0, found);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(found);
  e.movReg(24, 23);
  e.bind(shift);
  e.addImm(24, 24, 1);
  e.cmpReg(24, 21);
  e.bCond(Encoder::Ge, compacted);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 24, 9);
  e.addReg(10, 22, 10);
  e.subImm(12, 10, static_cast<std::uint32_t>(kAotMapEntrySize));
  for (std::uint32_t off = 0; off < kAotMapEntrySize; off += 8) {
    e.ldrUoff(13, 10, off);
    e.strUoff(13, 12, off);
  }
  e.b(shift);
  e.bind(compacted);
  e.subImm(21, 21, 1);
  e.strUoff(21, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.movz(9, 0);
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotMapHashCapacityOffset));
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotMapHashTableOffset));
  e.movz(0, 1);
  e.b(done);
  e.bind(missing);
  e.movz(0, 0);
  e.bind(done);
  emitArrayHelperEpilogue(e);
}

// `m.keys()`/`m.values()`/`m.entries()`: a fresh array built from the entries,
// in insertion order. The key is the canonical text, which is the text itself
// for a string key (arm64 canonicalises every key, BACKLOG item 28).
void emitMapProject(Encoder& e, Encoder::Label label, const Runtime& rt, int mode) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // map
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.movReg(0, 20);
  e.bl(rt.arrayNew);
  e.movReg(21, 0);  // out
  e.movz(22, 0);    // index
  e.bind(loop);
  e.cmpReg(22, 20);
  e.bCond(Encoder::Ge, done);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 22, 9);
  e.ldrUoff(11, 19, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.addReg(10, 11, 10);
  if (mode == 0) {
    e.ldrUoff(2, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
    e.ldrUoff(3, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  } else if (mode == 1) {
    e.ldrUoff(2, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
    e.ldrUoff(3, 10, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
  } else {
    // A two-element array: the key, then the value.
    e.ldrUoff(24, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
    e.ldrUoff(25, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
    e.ldrUoff(26, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
    e.ldrUoff(27, 10, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
    e.movz(0, 2);
    e.bl(rt.arrayNew);
    e.movReg(23, 0);
    e.movReg(0, 23);
    e.movz(1, 0);
    e.movReg(2, 24);
    e.movReg(3, 25);
    e.bl(rt.arraySet);
    e.movReg(0, 23);
    e.movz(1, 1);
    e.movReg(2, 26);
    e.movReg(3, 27);
    e.bl(rt.arraySet);
    e.movz(2, static_cast<std::uint16_t>(kTagArray));
    e.movReg(3, 23);
  }
  e.movReg(0, 21);
  e.movReg(1, 22);
  e.bl(rt.arraySet);
  e.addImm(22, 22, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 21);
  emitArrayHelperEpilogue(e);
}

// `m.clear()`: the entries go and the storage stays.
void emitMapClear(Encoder& e, Encoder::Label label) {
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  e.movz(9, 0);
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotMapHashCapacityOffset));
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotMapHashTableOffset));
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `m.merge(other)`: every entry of the other map is written through the one
// key store, so an existing key is updated and a new one appended.
void emitMapMerge(Encoder& e, Encoder::Label label, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);  // map
  e.movReg(20, 1);  // other
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.movz(22, 0);
  e.bind(loop);
  e.cmpReg(22, 21);
  e.bCond(Encoder::Ge, done);
  e.movz(9, static_cast<std::uint16_t>(kAotMapEntrySize));
  e.mul(10, 22, 9);
  e.ldrUoff(11, 20, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.addReg(10, 11, 10);
  e.movReg(0, 19);
  e.ldrUoff(1, 10, static_cast<std::uint32_t>(kAotMapEntryKeyOffset));
  e.ldrUoff(2, 10, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.ldrUoff(3, 10, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
  e.ldrUoff(4, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(5, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  e.bl(rt.mapSet);
  e.addImm(22, 22, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 19);
  emitArrayHelperEpilogue(e);
}

// `r.toArray()`: the range's integers as a fresh array, refused above the VM's
// ceiling rather than built and swapped out.
void emitRangeToArray(Encoder& e, Encoder::Label label, const Runtime& rt,
                      const Message& tooLarge) {
  Encoder::Label ascending = e.newLabel();
  Encoder::Label haveStep = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(label);
  emitArrayHelperPrologue(e);
  e.movReg(19, 0);
  emitRangeLength(e, 19, 20);
  e.movImm64(9, 10000000);
  e.cmpReg(20, 9);
  Encoder::Label fits = e.newLabel();
  e.bCond(Encoder::Le, fits);
  emitFailCall(e, rt.fail, tooLarge);
  e.bind(fits);
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotRangeStartOffset));
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotRangeEndOffset));
  e.cmpReg(22, 21);
  e.bCond(Encoder::Ge, ascending);
  e.movn(23, 0);  // -1
  e.b(haveStep);
  e.bind(ascending);
  e.movz(23, 1);
  e.bind(haveStep);
  e.movReg(0, 20);
  e.bl(rt.arrayNew);
  e.movReg(24, 0);  // out
  e.movz(25, 0);    // index
  e.bind(loop);
  e.cmpReg(25, 20);
  e.bCond(Encoder::Ge, done);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagInt));
  e.movReg(3, 21);
  e.bl(rt.arraySet);
  e.addReg(21, 21, 23);
  e.addImm(25, 25, 1);
  e.b(loop);
  e.bind(done);
  e.movReg(0, 24);
  emitArrayHelperEpilogue(e);
}

// void oskel_map_set(AotMap* map, AotString* key, long tag, long payload,
//                    long keyTag, long keyPayload): update the matching entry
// or append a new one (growing first when full). The key the program wrote
// rides beside the canonical one, because `keys()`, `entries()`, iteration and
// printing report it and not the canonical form a lookup uses.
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
  e.subImm(31, 31, 16);
  // The key the program wrote outlives both calls below.
  e.strUoff(4, 31, 0);
  e.strUoff(5, 31, 8);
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
  e.ldrUoff(9, 31, 0);
  e.strUoff(9, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(9, 31, 8);
  e.strUoff(9, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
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
  e.ldrUoff(9, 31, 0);
  e.strUoff(9, 10, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(9, 31, 8);
  e.strUoff(9, 10, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  e.addImm(23, 23, 1);
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.bind(done);
  e.addImm(31, 31, 16);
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

// The growable string builder `join` and the container renderer append into. It
// is the arm64 counterpart of the x86-64 `AotStringBuilder` (BACKLOG §6 item 70):
// without it every `concat` copied the whole accumulator, so a 20 000-part join
// or the `str`/`repr` of a large array was quadratic in time and allocation.
// The block doubles on growth and the old one is freed, so the work is linear in
// the result. The host heap is `malloc`/`free`, the two symbols the runtime
// already imports.
struct BuilderCalls {
  std::size_t newHeader = 0;
  std::size_t newData = 0;
  std::size_t appendMalloc = 0;
  std::size_t appendFree = 0;
  std::size_t finishMalloc = 0;
  std::size_t finishFreeData = 0;
  std::size_t finishFreeBuilder = 0;
};

// AotStringBuilder* oskel_sb_new(void): allocate the 24-byte builder header and
// its initial 64-byte block from the host heap, zero the length and return the
// header. The caller owns it and hands it to `oskel_sb_finish`.
BuilderCalls emitSbNew(Encoder& e, Encoder::Label label) {
  BuilderCalls calls;
  constexpr std::uint16_t kInitialCapacity = 64;
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movz(0, static_cast<std::uint16_t>(kAotSbHeaderSize));
  calls.newHeader = e.blExternal();
  e.movReg(19, 0);  // the builder header
  e.movz(0, kInitialCapacity);
  calls.newData = e.blExternal();
  e.strUoff(0, 19, static_cast<std::uint32_t>(kAotSbDataOffset));
  e.movz(9, 0);
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.movz(9, kInitialCapacity);
  e.strUoff(9, 19, static_cast<std::uint32_t>(kAotSbCapacityOffset));
  e.movReg(0, 19);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return calls;
}

// void oskel_sb_append(AotStringBuilder* sb, AotString* s): append the bytes of
// `s` to the builder, doubling the block (and freeing the old one) when the
// capacity is short. Preserves every callee-saved register it touches.
BuilderCalls emitSbAppend(Encoder& e, Encoder::Label label) {
  BuilderCalls calls;
  Encoder::Label copy = e.newLabel();
  Encoder::Label haveCapacity = e.newLabel();
  Encoder::Label growCopy = e.newLabel();
  Encoder::Label growDone = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: builder, x20: source
  e.stpPre(21, 22, 31, -2);  // x21: source length, x22: bytes needed
  e.stpPre(23, 24, 31, -2);  // x23: capacity, x24: the new block
  e.stpPre(25, 26, 31, -2);  // x25: the old block, x26: bytes to copy
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.ldrUoff(21, 20, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.addReg(22, 22, 21);  // needed = length + source length
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kAotSbCapacityOffset));
  e.cmpReg(22, 23);
  e.bCond(Encoder::Le, copy);
  // Grow: double the capacity, but never below the bytes needed.
  e.lslImm(23, 23, 1);
  e.cmpReg(23, 22);
  e.bCond(Encoder::Ge, haveCapacity);
  e.movReg(23, 22);
  e.bind(haveCapacity);
  e.movReg(0, 23);
  calls.appendMalloc = e.blExternal();
  e.movReg(24, 0);  // the new block
  e.ldrUoff(25, 19, static_cast<std::uint32_t>(kAotSbDataOffset));
  e.ldrUoff(26, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.movz(9, 0);
  e.bind(growCopy);
  e.cmpReg(9, 26);
  e.bCond(Encoder::Ge, growDone);
  e.addReg(10, 25, 9);
  e.ldrb(11, 10, 0);
  e.addReg(12, 24, 9);
  e.strb(11, 12, 0);
  e.addImm(9, 9, 1);
  e.b(growCopy);
  e.bind(growDone);
  e.movReg(0, 25);
  calls.appendFree = e.blExternal();  // the old block is abandoned
  e.strUoff(24, 19, static_cast<std::uint32_t>(kAotSbDataOffset));
  e.strUoff(23, 19, static_cast<std::uint32_t>(kAotSbCapacityOffset));
  e.bind(copy);
  e.ldrUoff(24, 19, static_cast<std::uint32_t>(kAotSbDataOffset));
  e.ldrUoff(25, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.addReg(24, 24, 25);  // dst = data + length
  e.movz(9, 0);
  e.bind(copyLoop);
  e.cmpReg(9, 21);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(10, 20, 9);
  e.ldrb(11, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(12, 24, 9);
  e.strb(11, 12, 0);
  e.addImm(9, 9, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.strUoff(22, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return calls;
}

// AotString* oskel_sb_finish(AotStringBuilder* sb): copy the bytes into one
// `AotString`, free the builder's block and header, and return the string. The
// caller keeps only the result, so a join in a loop leaks nothing.
BuilderCalls emitSbFinish(Encoder& e, Encoder::Label label) {
  BuilderCalls calls;
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // x19: builder, x20: length
  e.stpPre(21, 22, 31, -2);  // x21: the block, x22: the result string
  e.movReg(19, 0);
  e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotSbLengthOffset));
  e.movReg(0, 20);
  e.addImm(0, 0, static_cast<std::uint32_t>(kAotStringHeaderSize));
  calls.finishMalloc = e.blExternal();
  e.movReg(22, 0);
  e.strUoff(20, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.ldrUoff(21, 19, static_cast<std::uint32_t>(kAotSbDataOffset));
  e.movz(9, 0);
  e.bind(copyLoop);
  e.cmpReg(9, 20);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(10, 21, 9);
  e.ldrb(11, 10, 0);
  e.addReg(12, 22, 9);
  e.strb(11, 12, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(9, 9, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movReg(0, 21);
  calls.finishFreeData = e.blExternal();
  e.movReg(0, 19);
  calls.finishFreeBuilder = e.blExternal();
  e.movReg(0, 22);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return calls;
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
  // The code-point length crosses `malloc`, which is free to clobber every
  // scratch register: x11 would come back as garbage and the copy would run
  // past the block. x21 (the string's code-point count) is dead once the
  // bounds are checked, and the prologue already saved it.
  e.movReg(21, 11);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(24, 0);
  e.strUoff(21, 24, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(12, 0);
  e.bind(copyLoop);
  e.cmpReg(12, 21);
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
  // x20 is the index (already adjusted), x21 the code-point count.
  emitIndexOutOfRangeFail(e, rt, rt.stringIndexOpen.label, 20, 21, true);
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
  // Same rule as `oskel_string_index`: the length must survive the `malloc`.
  // x21 held the string's byte length, which the bounds check above consumed.
  e.movReg(21, 11);
  const std::size_t mallocCall = e.blExternal();
  e.movReg(22, 0);
  e.strUoff(21, 22, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(12, 0);
  e.bind(copyLoop);
  e.cmpReg(12, 21);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(13, 19, 20);
  e.addReg(13, 13, 12);
  e.ldrb(14, 13, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addReg(15, 22, 12);
  e.strb(14, 15, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.addImm(12, 12, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.addReg(0, 20, 21);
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

// Writes `reg` in decimal to stderr. The digits are built right to left in the
// 16 bytes at `[sp, sp + 16)`, which the caller has reserved; x9..x16 are the
// scratch set and nothing else survives.
void emitWriteUnsignedDecimal(Encoder& e, const Runtime& rt, int reg) {
  e.addImm(9, 31, 0);
  e.addImm(10, 9, 16);
  e.movReg(11, 10);
  e.movReg(12, reg);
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
}

// Writes `oskel: FILE:LINE:COL: ` -- the x86-64 prefix -- from the two hidden
// globals the lowering publishes, so an arm64 image locates a runtime error the
// same way. A no-op when the image carries no path, and when `baseReg` is
// negative: a helper that uses x22 as scratch passes no base, and the message
// then travels without a position instead of dereferencing the clobbered
// register. The caller has reserved the 16 bytes of decimal scratch at
// `[sp, sp + 16)` and keeps nothing it still needs in x9-x16 or x21.
void emitFailPrefix(Encoder& e, const Runtime& rt, int baseReg) {
  if (rt.textPath.label.id < 0 || baseReg < 0) return;
  const auto writeBlob = [&](const Message& message) {
    e.movz(0, 2);
    e.adrLong(1, message.label);
    e.movImm64(2, message.text.size());
    e.bl(rt.write);
  };
  writeBlob(rt.textOskelPrefix);
  writeBlob(rt.textPath);
  writeBlob(rt.textColon);
  e.ldrUoff(21, baseReg, static_cast<std::uint32_t>(kSlotSize * rt.sourceLineSlot + kSlotPayload));
  emitWriteUnsignedDecimal(e, rt, 21);
  writeBlob(rt.textColon);
  e.ldrUoff(21, baseReg, static_cast<std::uint32_t>(kSlotSize * rt.sourceColSlot + kSlotPayload));
  emitWriteUnsignedDecimal(e, rt, 21);
  writeBlob(rt.textPositionTail);
}

// The `pcall` record `oskel_builtin_pcall` builds: `+0` the record it replaced,
// `+8`/`+16` the sp and `x29` of the frame that installed it, `+24` the address
// the sink resumes at, `+32`/`+40` the message bytes and length the sink fills.
constexpr int kPcallPrev = 0;
constexpr int kPcallSavedSp = 8;
constexpr int kPcallSavedFp = 16;
constexpr int kPcallResume = 24;
constexpr int kPcallMsgBytes = 32;
constexpr int kPcallMsgLength = 40;
// The shadow call stack's depth when the handler was installed: a caught error
// unwinds to that frame, so the records of the frames it skipped are dropped.
constexpr int kPcallSavedTrace = 48;
constexpr int kPcallRecordSize = 56;

// Hand a failure to the innermost `pcall` when one is installed: `x23` is the
// globals base and `x19`/`x20` the message. A site that cannot name the base
// (`x23 == 0`, a leaf helper that used `x22` as scratch) and a program with no
// handler both fall through to `noHandler`, which is the process sink.
void emitPcallCatch(Encoder& e, const Runtime& rt, Encoder::Label noHandler) {
  if (rt.pcallSlot < 0) return;
  e.cbz(23, noHandler);
  e.ldrUoff(24, 23, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));
  e.cbz(24, noHandler);
  e.strUoff(19, 24, kPcallMsgBytes);
  e.strUoff(20, 24, kPcallMsgLength);
  e.ldrUoff(9, 24, kPcallPrev);
  e.strUoff(9, 23, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));
  if (rt.traceTopSlot >= 0) {
    e.ldrUoff(9, 24, kPcallSavedTrace);
    e.strUoff(9, 23, static_cast<std::uint32_t>(kSlotSize * rt.traceTopSlot + kSlotPayload));
  }
  e.ldrUoff(10, 24, kPcallSavedSp);
  e.ldrUoff(11, 24, kPcallSavedFp);
  e.ldrUoff(12, 24, kPcallResume);
  e.addImm(31, 10, 0);  // sp = the frame that installed the record
  e.addImm(29, 11, 0);  // and its x29
  // x22 is the globals base the abandoned frame inherited, and the resume
  // reloads the record from its own frame slot.
  e.br(12);
  e.bind(noHandler);
}

// Pushes this frame's record -- the function's name and the call site the
// caller published -- into the first ten records or into the ring, the same
// split the x86-64 backend keeps. Emitted only for an image with a source path.
void emitTracePush(Encoder& e, const Runtime& rt, Encoder::Label name) {
  if (rt.traceTopSlot < 0) return;
  Encoder::Label ring = e.newLabel();
  Encoder::Label haveIndex = e.newLabel();
  Encoder::Label cursorStored = e.newLabel();
  e.ldrUoff(9, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.traceTopSlot + kSlotPayload));
  e.cmpImm(9, static_cast<std::uint32_t>(kTraceOuterFrames));
  e.bCond(Encoder::Ge, ring);
  e.movReg(11, 9);
  e.b(haveIndex);
  e.bind(ring);
  e.ldrUoff(10, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.traceRingSlot + kSlotPayload));
  e.addImm(11, 10, static_cast<std::uint32_t>(kTraceOuterFrames));
  e.addImm(10, 10, 1);
  e.cmpImm(10, static_cast<std::uint32_t>(kTraceInnerFrames));
  e.bCond(Encoder::Ne, cursorStored);
  e.movz(10, 0);
  e.bind(cursorStored);
  e.strUoff(10, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.traceRingSlot + kSlotPayload));
  e.bind(haveIndex);
  e.lslImm(12, 11, 5);
  e.movImm64(13, static_cast<std::uint64_t>(kSlotSize * rt.traceFramesSlot));
  e.addReg(12, 12, 13);
  e.addReg(12, kGlobalsBase, 12);
  e.adrLong(14, name);
  e.strUoff(14, 12, 0);
  e.ldrUoff(14, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.sourceLineSlot + kSlotPayload));
  e.strUoff(14, 12, 8);
  e.ldrUoff(14, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.sourceColSlot + kSlotPayload));
  e.strUoff(14, 12, 16);
  e.addImm(9, 9, 1);
  e.strUoff(9, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.traceTopSlot + kSlotPayload));
}

// The `stack trace:` block, innermost frame first, with the elision line between
// the inner and outer halves when the trace is deeper than the twenty records.
// Runs after the message and its newline, and the sink never returns from here,
// so every register it touches is free.
void emitStackTrace(Encoder& e, const Runtime& rt) {
  if (rt.traceTopSlot < 0) return;
  const auto writeBlob = [&](const Message& message) {
    e.movz(0, 2);
    e.adrLong(1, message.label);
    e.movImm64(2, message.text.size());
    e.bl(rt.write);
  };
  // x24 is the record and x21 the number being rendered; `write` and the decimal
  // writer clobber x9-x16, so neither is held across them.
  const auto recordAt = [&](int index) {
    e.lslImm(9, index, 5);
    e.movImm64(10, static_cast<std::uint64_t>(kSlotSize * rt.traceFramesSlot));
    e.addReg(9, 9, 10);
    e.addReg(24, 23, 9);
  };
  const auto printRecord = [&]() {
    writeBlob(rt.traceAt);
    e.ldrUoff(9, 24, 0);
    e.ldrUoff(2, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
    e.addImm(1, 9, static_cast<std::uint32_t>(kAotStringHeaderSize));
    e.movz(0, 2);
    e.bl(rt.write);
    writeBlob(rt.traceOpen);
    e.ldrUoff(21, 24, 8);
    emitWriteUnsignedDecimal(e, rt, 21);
    writeBlob(rt.textColon);
    e.ldrUoff(21, 24, 16);
    emitWriteUnsignedDecimal(e, rt, 21);
    writeBlob(rt.traceClose);
  };

  Encoder::Label done = e.newLabel();
  Encoder::Label shortTrace = e.newLabel();
  Encoder::Label shortLoop = e.newLabel();
  Encoder::Label innerStart = e.newLabel();
  Encoder::Label innerStartReady = e.newLabel();
  Encoder::Label innerLoop = e.newLabel();
  Encoder::Label innerDec = e.newLabel();
  Encoder::Label innerDecDone = e.newLabel();
  Encoder::Label outerLoop = e.newLabel();

  // x23 is the base the sink was handed; a helper that used x22 as scratch
  // passes none, and then there is no trace to read.
  e.cbz(23, done);
  e.ldrUoff(19, 23, static_cast<std::uint32_t>(kSlotSize * rt.traceTopSlot + kSlotPayload));
  e.cbz(19, done);
  writeBlob(rt.traceHeader);
  e.cmpImm(19, static_cast<std::uint32_t>(kTraceFrameCount));
  e.bCond(Encoder::Le, shortTrace);

  // Deep trace: the ten innermost, the elision, then the ten outermost. The
  // ring cursor points at the oldest of the inner ten, so the innermost record
  // is the one below it.
  e.ldrUoff(20, 23, static_cast<std::uint32_t>(kSlotSize * rt.traceRingSlot + kSlotPayload));
  e.cbnz(20, innerStartReady);
  e.movz(20, kTraceInnerFrames - 1);
  e.b(innerStart);
  e.bind(innerStartReady);
  e.subImm(20, 20, 1);
  e.bind(innerStart);
  e.movz(25, kTraceInnerFrames);
  e.bind(innerLoop);
  e.addImm(9, 20, static_cast<std::uint32_t>(kTraceOuterFrames));
  recordAt(9);
  printRecord();
  e.cbnz(20, innerDec);
  e.movz(20, kTraceInnerFrames - 1);
  e.b(innerDecDone);
  e.bind(innerDec);
  e.subImm(20, 20, 1);
  e.bind(innerDecDone);
  e.subImm(25, 25, 1);
  e.cbnz(25, innerLoop);

  writeBlob(rt.traceMoreOpen);
  e.movReg(21, 19);
  e.subImm(21, 21, static_cast<std::uint32_t>(kTraceFrameCount));
  emitWriteUnsignedDecimal(e, rt, 21);
  writeBlob(rt.traceMoreClose);

  e.movz(20, kTraceOuterFrames);
  e.bind(outerLoop);
  e.subImm(20, 20, 1);
  recordAt(20);
  printRecord();
  e.cbnz(20, outerLoop);
  e.b(done);

  // A short trace is stored in order; walk it backwards for the VM's
  // innermost-first output.
  e.bind(shortTrace);
  e.movReg(20, 19);
  e.bind(shortLoop);
  e.subImm(20, 20, 1);
  recordAt(20);
  printRecord();
  e.cbnz(20, shortLoop);
  e.bind(done);
}

// `void oskel_fail(const char* msg, long len, long base)`: writes the message to
// stderr and exits 70, preceded by the position prefix when the image carries a
// path and `base` names the globals table. `base == 0` means the caller is a
// helper that used x22 as scratch, so the message travels without a position.
void emitFail(Encoder& e, const Runtime& rt) {
  e.bind(rt.fail);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  if (rt.textPath.label.id < 0) {
    e.movReg(2, 1);
    e.movReg(1, 0);
    e.movz(0, 2);  // stderr
    e.bl(rt.write);
    e.movz(0, 70);
    e.bl(rt.exit);
    e.ret();
    return;
  }
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.subImm(31, 31, 32);  // the decimal buffer the writer builds into
  e.movReg(19, 0);       // message bytes
  e.movReg(20, 1);       // message length
  e.movReg(23, 2);       // globals base, 0 when the caller has none
  Encoder::Label noPrefix = e.newLabel();
  Encoder::Label prefixDone = e.newLabel();
  if (rt.pcallSlot >= 0) {
    const Encoder::Label noHandler = e.newLabel();
    emitPcallCatch(e, rt, noHandler);
  }
  e.cbz(23, noPrefix);
  emitFailPrefix(e, rt, 23);
  e.b(prefixDone);
  e.bind(noPrefix);
  e.movz(0, 2);
  e.adrLong(1, rt.textOskelPrefix.label);
  e.movImm64(2, rt.textOskelPrefix.text.size());
  e.bl(rt.write);
  e.bind(prefixDone);
  e.movz(0, 2);
  e.movReg(1, 19);
  e.movReg(2, 20);
  e.bl(rt.write);
  e.movz(0, 2);
  e.adrLong(1, rt.textNewline.label);
  e.movImm64(2, rt.textNewline.text.size());
  e.bl(rt.write);
  emitStackTrace(e, rt);
  e.addImm(31, 31, 32);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.movz(0, 70);
  e.bl(rt.exit);
  e.ret();
}

// `void oskel_arity_fail(const char* msg, long len, long argc, long base)`:
// writes the fixed prefix, then `, got ` and the count in decimal, and exits 70
// -- the wording the x86-64 backend and the VM share. `base` is the globals
// table, or 0 from a helper that used x22 as scratch.
//
// The sink writes the two halves straight to stderr, but a `pcall` handler gets
// a *value*, so the text it receives has to be the whole sentence: the prefix,
// `, got ` and the count assembled into one string before the catch. Building it
// only when a handler is installed keeps the uncaught path free of the three
// calls, and the sink's own registers (`x19`/`x20` = prefix and length) intact
// for the branch that does not build.
void emitArityFail(Encoder& e, const Runtime& rt, const Message& got, const Message& gotString) {
  e.bind(rt.arityFail);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.subImm(31, 31, 32);  // the decimal buffer
  e.movReg(19, 0);       // msg
  e.movReg(20, 1);       // len
  e.strUoff(2, 31, 16);  // argc, above the digits the writer builds into
  e.movReg(23, 3);       // globals base, 0 when the caller has none
  // An argument-count failure is a runtime error too, so `pcall` catches it --
  // with the count, which the sink path appends itself.
  if (rt.pcallSlot >= 0) {
    const Encoder::Label noHandler = e.newLabel();
    if (gotString.label.id >= 0) {
      const Encoder::Label noTail = e.newLabel();
      e.cbz(23, noTail);
      e.ldrUoff(24, 23, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));
      e.cbz(24, noTail);
      // prefix + ", got " + <count>, all three through `concat`, which keeps
      // x19-x28: the base in x23 survives every call here.
      e.movReg(0, 19);
      e.movReg(1, 20);
      e.bl(rt.strFromBuf);  // x0 = the prefix as an AotString
      e.movReg(19, 0);
      e.ldrUoff(0, 31, 16);  // argc
      e.bl(rt.intStr);       // x0 = the count in decimal
      e.movReg(20, 0);
      e.adrLong(1, gotString.label);
      e.movz(0, static_cast<std::uint16_t>(kTagStr));
      e.movz(2, static_cast<std::uint16_t>(kTagStr));
      e.movReg(3, 20);
      e.bl(rt.concat);  // x1 = ", got N"
      e.movReg(20, 1);
      e.movReg(1, 19);
      e.movz(0, static_cast<std::uint16_t>(kTagStr));
      e.movz(2, static_cast<std::uint16_t>(kTagStr));
      e.movReg(3, 20);
      e.bl(rt.concat);  // x1 = the whole sentence
      e.movReg(19, 1);
      e.ldrUoff(20, 19, static_cast<std::uint32_t>(kAotStringLengthOffset));
      e.addImm(19, 19, static_cast<std::uint32_t>(kAotStringDataOffset));
      e.bind(noTail);
    }
    emitPcallCatch(e, rt, noHandler);
  }
  // A chunk with no source path interns neither the prefix nor the position
  // blobs, so the branch that names them is emitted only when they exist.
  if (rt.textPath.label.id >= 0) {
    Encoder::Label noPrefix = e.newLabel();
    Encoder::Label prefixDone = e.newLabel();
    e.cbz(23, noPrefix);
    emitFailPrefix(e, rt, 23);
    e.b(prefixDone);
    e.bind(noPrefix);
    e.movz(0, 2);
    e.adrLong(1, rt.textOskelPrefix.label);
    e.movImm64(2, rt.textOskelPrefix.text.size());
    e.bl(rt.write);
    e.bind(prefixDone);
  }
  e.movz(0, 2);
  e.movReg(1, 19);
  e.movReg(2, 20);
  e.bl(rt.write);
  e.movz(0, 2);
  e.adrLong(1, got.label);
  e.movImm64(2, got.text.size());
  e.bl(rt.write);
  e.ldrUoff(21, 31, 16);
  emitWriteUnsignedDecimal(e, rt, 21);
  e.movz(0, 70);
  e.bl(rt.exit);
  e.ret();
}

// The `pcall` body. It answers the map the VM builds -- `{ok, value, error}` --
// and it is the one place that installs a handler record, so the error sink can
// hand a failure to it from a plain call: the record carries the frame to
// return to, and the sink restores it and jumps to `resume` with the message.
// A caught error is a value, so the program keeps running; `pcall` is the only
// way an arm64 image turns a runtime error into one.
struct PcallMallocs {
  std::size_t record = 0;
  std::size_t message = 0;
  std::size_t error = 0;
  std::size_t release = 0;
  std::size_t releaseResume = 0;
};

PcallMallocs emitPcallBuiltin(Encoder& e, const Runtime& rt, Encoder::Label label,
                              const Message& arity, const Message& oom, Encoder::Label okKey,
                              Encoder::Label valueKey, Encoder::Label errorKey) {
  // Frame slots, all inside the 96 bytes the prologue reserves below the
  // callee-saved pushes, addressed from sp (an offset from x29 is negative and
  // `strUoff` takes an unsigned one). sp is x29-160 here.
  constexpr int kRecord = 88;
  constexpr int kStatus = 56;
  constexpr int kValueTag = 48;
  constexpr int kValuePayload = 40;
  constexpr int kErrorTag = 32;
  constexpr int kErrorPayload = 24;

  Encoder::Label resume = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label notOk = e.newLabel();
  Encoder::Label buildResult = e.newLabel();
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failOom = e.newLabel();
  PcallMallocs mallocs;

  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // [x29-16], [x29-8]
  e.stpPre(21, 22, 31, -2);  // [x29-32], [x29-24]
  e.stpPre(23, 24, 31, -2);  // [x29-48], [x29-40]
  e.stpPre(25, 26, 31, -2);  // [x29-64], [x29-56]
  e.subImm(31, 31, 96);
  e.movReg(19, 0);  // the argument window
  e.movReg(20, 1);  // its count
  // `pcall` needs a function as its first argument. No handler is installed
  // yet, so this failure reaches an outer `pcall` or the process sink.
  e.cmpImm(20, 1);
  e.bCond(Encoder::Lt, failArity);
  e.ldrUoff(9, 19, 0);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagFunc));
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(21, 19, 8);  // the closure

  e.movImm64(0, static_cast<std::uint64_t>(kPcallRecordSize));
  mallocs.record = e.blExternal();
  e.cbz(0, failOom);
  e.movReg(23, 0);
  e.ldrUoff(9, 22, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));
  e.strUoff(9, 23, kPcallPrev);
  e.addImm(9, 31, 0);
  e.strUoff(9, 23, kPcallSavedSp);
  e.strUoff(29, 23, kPcallSavedFp);
  e.adrLong(9, resume);
  e.strUoff(9, 23, kPcallResume);
  e.movz(9, 0);
  e.strUoff(9, 23, kPcallMsgBytes);
  e.strUoff(9, 23, kPcallMsgLength);
  if (rt.traceTopSlot >= 0) {
    e.ldrUoff(9, 22, static_cast<std::uint32_t>(kSlotSize * rt.traceTopSlot + kSlotPayload));
    e.strUoff(9, 23, kPcallSavedTrace);
  }
  e.strUoff(23, 31, kRecord);
  e.strUoff(23, 22, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));

  // The window grows down, so `args[1]` sits 16 bytes below `args[0]`.
  e.movz(0, static_cast<std::uint16_t>(kTagFunc));
  e.movReg(1, 21);
  e.movReg(2, 20);
  e.subImm(2, 2, 1);
  e.addImm(3, 19, 16);
  e.bl(rt.call);

  e.movReg(24, 0);
  e.movReg(25, 1);
  // `oskel_call` does not preserve x23, so the record comes back from the
  // frame slot the prologue parked it in.
  e.ldrUoff(23, 31, kRecord);
  e.ldrUoff(9, 23, kPcallPrev);
  e.strUoff(9, 22, static_cast<std::uint32_t>(kSlotSize * rt.pcallSlot + kSlotPayload));
  e.movReg(0, 23);
  mallocs.release = e.blExternal();
  e.strUoff(24, 31, kValueTag);
  e.strUoff(25, 31, kValuePayload);
  e.movz(9, 0);
  e.strUoff(9, 31, kStatus);
  e.movz(9, static_cast<std::uint16_t>(kTagNil));
  e.strUoff(9, 31, kErrorTag);
  e.movz(9, 0);
  e.strUoff(9, 31, kErrorPayload);
  e.b(buildResult);

  // The sink landed here with the message in the record: the abandoned frames
  // restored their own registers, so only the handler slot and this frame's
  // state need putting back.
  e.bind(resume);
  e.ldrUoff(23, 31, kRecord);
  e.ldrUoff(25, 23, kPcallMsgBytes);
  e.ldrUoff(26, 23, kPcallMsgLength);
  e.movReg(0, 23);
  mallocs.releaseResume = e.blExternal();
  e.movz(9, 1);
  e.strUoff(9, 31, kStatus);
  e.movz(9, static_cast<std::uint16_t>(kTagNil));
  e.strUoff(9, 31, kValueTag);
  e.movz(9, 0);
  e.strUoff(9, 31, kValuePayload);
  // The message is a copy, so the error value outlives the record.
  e.addImm(0, 26, static_cast<std::uint32_t>(kAotStringHeaderSize));
  mallocs.message = e.blExternal();
  e.cbz(0, failOom);
  e.movReg(24, 0);
  e.strUoff(26, 24, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.movz(9, 0);
  e.addImm(10, 24, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.bind(copyLoop);
  e.cmpReg(9, 26);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(11, 25, 9);
  e.ldrb(12, 11, 0);
  e.addReg(13, 10, 9);
  e.strb(12, 13, 0);
  e.addImm(9, 9, 1);
  e.b(copyLoop);
  e.bind(copyDone);
  e.movImm64(0, static_cast<std::uint64_t>(kAotErrorHeaderSize));
  mallocs.error = e.blExternal();
  e.cbz(0, failOom);
  e.strUoff(24, 0, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.movz(9, 0);
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.strUoff(0, 31, kErrorPayload);
  e.movz(9, static_cast<std::uint16_t>(kTagError));
  e.strUoff(9, 31, kErrorTag);

  e.bind(buildResult);
  e.movz(0, 0);
  e.bl(rt.mapNew);
  e.movReg(24, 0);
  // ok = status == 0
  e.ldrUoff(25, 31, kStatus);
  e.movz(26, 0);
  e.cbnz(25, notOk);
  e.movz(26, 1);
  e.bind(notOk);
  e.movReg(0, 24);
  e.adrLong(1, okKey);
  e.movz(2, static_cast<std::uint16_t>(kTagBool));
  e.movReg(3, 26);
  e.movz(4, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(5, okKey);
  e.bl(rt.mapSet);
  e.movReg(0, 24);
  e.adrLong(1, valueKey);
  e.ldrUoff(2, 31, kValueTag);
  e.ldrUoff(3, 31, kValuePayload);
  e.movz(4, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(5, valueKey);
  e.bl(rt.mapSet);
  e.movReg(0, 24);
  e.adrLong(1, errorKey);
  e.ldrUoff(2, 31, kErrorTag);
  e.ldrUoff(3, 31, kErrorPayload);
  e.movz(4, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(5, errorKey);
  e.bl(rt.mapSet);
  e.movz(0, static_cast<std::uint16_t>(kTagMap));
  e.movReg(1, 24);
  e.addImm(31, 31, 96);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(failArity);
  emitFailCall(e, rt.fail, arity, true);
  e.bind(failOom);
  emitFailCall(e, rt.fail, oom, true);
  return mallocs;
}

// A method a program reads as a value (`var f = xs.push`) answers a closure
// that runs the method for the receiver it was read from, which is what the
// VM's `bindMethod` builds. The four vocabulary arms are emitted per call site,
// so a value cannot point at "the code" of a method: its body runs the same arm
// emitter with the receiver in a slot of its own frame and the arguments in its
// own window. That is what this context carries, and it is why a bound method
// costs one body per name the chunk reads instead of a second implementation of
// every method.
struct MethodArmCtx {
  std::uint32_t recvSlot = 0;  // the receiver, in the current register file
  std::uint32_t destSlot = 0;  // where the answer is stored
  std::uint32_t argvBase = 0;  // the first argument slot
  int staticArgc = 0;          // the count the call site carries
  int argcSlot = -1;           // the frame slot holding the count, inside a body
  Encoder::Label done;         // the answer is in `destSlot`
  Encoder::Label memberValue;  // a member that is a value, not a method
  Encoder::Label refuse;       // the receiver has no such member
};

// The register-file window a bound-method body runs in: the receiver, the
// arguments and the answer. The widest fixed arity in the vocabulary is two and
// `push` is the only variadic, so a bound call copies at most this many
// arguments -- more than any method declares.
constexpr std::uint32_t kMethodValueMaxArgs = 13;
constexpr std::uint32_t kMethodValueResultSlot = 15;
// Where a body keeps the count its call carried: the arguments fill 1..13, the
// answer goes to 15, and the count cannot live in a register because the arm's
// helpers are free to clobber any of them.
constexpr std::uint32_t kMethodValueArgcSlot = 14;
constexpr std::uint32_t kMethodValueFrameBytes = 16 * kSlotSize;

// The count a body is running with. It lives in the body's own frame, never in
// a register: the arm calls runtime helpers between its entry and the test, and
// those are free to clobber every caller-saved register.
void emitArgcLoad(Encoder& e, int argcSlot) {
  e.ldrUoff(11, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * argcSlot));
}

// `...()` arity failure with the count in a register, which is the shape a
// bound-method body has: the count arrives with the call, not with the site.
void emitMethodArityFailReg(Encoder& e, const Runtime& rt, int argcReg, const Message& message) {
  e.movReg(2, argcReg);
  e.adrLong(0, message.label);
  e.movImm64(1, message.text.size());
  e.movReg(3, kGlobalsBase);
  e.b(rt.arityFail);
}

// The count tests a bound-method arm runs. At a fused site the count is a
// constant, so the test folds away; inside a body it is the count the call
// carried, which lives in the frame because a helper may clobber any
// caller-saved register. Answers the "absent" label of an optional argument, or
// nothing when the site's own count proves the argument is there.
void emitArmArityMessage(Encoder& e, const Runtime& rt, const MethodArmCtx& ctx,
                         const Message& message, int count) {
  if (ctx.argcSlot < 0) {
    if (ctx.staticArgc != count) emitMethodArityFail(e, rt, ctx.staticArgc, message);
    return;
  }
  emitArgcLoad(e, ctx.argcSlot);
  Encoder::Label ok = e.newLabel();
  e.cmpImm(11, static_cast<std::uint32_t>(count));
  e.bCond(Encoder::Eq, ok);
  emitMethodArityFailReg(e, rt, 11, message);
  e.bind(ok);
}

void emitArmArityBetweenMessage(Encoder& e, const Runtime& rt, const MethodArmCtx& ctx,
                                const Message& message, int lo, int hi) {
  if (ctx.argcSlot < 0) {
    if (ctx.staticArgc < lo || ctx.staticArgc > hi) {
      emitMethodArityFail(e, rt, ctx.staticArgc, message);
    }
    return;
  }
  emitArgcLoad(e, ctx.argcSlot);
  Encoder::Label bad = e.newLabel();
  Encoder::Label ok = e.newLabel();
  e.cmpImm(11, static_cast<std::uint32_t>(lo));
  e.bCond(Encoder::Lt, bad);
  e.cmpImm(11, static_cast<std::uint32_t>(hi));
  e.bCond(Encoder::Gt, bad);
  e.b(ok);
  e.bind(bad);
  emitMethodArityFailReg(e, rt, 11, message);
  e.bind(ok);
}

// The count, in x1, for a helper that takes it as an argument.
void emitArmArgcCount(Encoder& e, const MethodArmCtx& ctx) {
  if (ctx.argcSlot < 0) {
    e.movImm64(1, static_cast<std::uint64_t>(ctx.staticArgc));
    return;
  }
  emitArgcLoad(e, ctx.argcSlot);
  e.movReg(1, 11);
}

std::optional<Encoder::Label> emitArmArgBelow(Encoder& e, const MethodArmCtx& ctx, int count) {
  if (ctx.argcSlot < 0) {
    if (ctx.staticArgc >= count) return std::nullopt;
    Encoder::Label absent = e.newLabel();
    e.b(absent);
    return absent;
  }
  emitArgcLoad(e, ctx.argcSlot);
  Encoder::Label absent = e.newLabel();
  e.cmpImm(11, static_cast<std::uint32_t>(count));
  e.bCond(Encoder::Lt, absent);
  return absent;
}

// An array's bound methods. Shared by the fused call site and the body of a
// method read as a value.
void emitArrayMethodArm(Encoder& e, const Runtime& rt, const Plan& plan, const std::string& name,
                        const MethodArmCtx& ctx) {
  const auto at = [](std::uint32_t s) { return static_cast<std::uint32_t>(kSlotSize * s); };
  const auto arity = [&](const char* method, const char* expected, int expectedCount) {
    emitArmArityMessage(e, rt, ctx,
                        addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected),
                        expectedCount);
  };
  const auto arityBetween = [&](const char* method, const char* expected, int lo, int hi) {
    emitArmArityBetweenMessage(
        e, rt, ctx, addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected), lo,
        hi);
  };
  const auto arityAtMost = [&](const char* method, const char* expected, int hi) {
    emitArmArityBetweenMessage(
        e, rt, ctx, addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected), 0,
        hi);
  };
  const auto failType = [&](const char* method, const char* expected, int tagReg, int payloadReg) {
    // `emitTypeFail` reads the prefix as an `AotString` and appends the type
    // name and the closing quote, so the blob carries the opening quote.
    const Message prefix = addStringMessage(
        e, *plan.blobs, std::string(method) + "() expects " + expected + ", got '");
    emitTypeFail(e, rt, tagReg, payloadReg, prefix, kGlobalsBase);
  };

  if (name == "push") {
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    emitArmArgcCount(e, ctx);
    e.movImm64(2, static_cast<std::uint64_t>(at(ctx.argvBase)));
    e.addReg(2, kRegFileBase, 2);
    e.bl(rt.arrayPush);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "pop" || name == "shift") {
    arity(name.c_str(), "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(name == "pop" ? rt.arrayPop : rt.arrayShift);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "unshift") {
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    emitArmArgcCount(e, ctx);
    e.movImm64(2, static_cast<std::uint64_t>(at(ctx.argvBase)));
    e.addReg(2, kRegFileBase, 2);
    e.bl(rt.arrayUnshift);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "insert") {
    arity("insert", "2 arguments", 2);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label indexOk = e.newLabel();
    e.bCond(Encoder::Eq, indexOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("insert", "an integer index", 9, 10);
    e.bind(indexOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1));
    e.ldrUoff(3, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
    e.bl(rt.arrayInsert);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "removeAt") {
    arity("removeAt", "1 argument", 1);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label indexOk = e.newLabel();
    e.bCond(Encoder::Eq, indexOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("removeAt", "an integer index", 9, 10);
    e.bind(indexOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(rt.arrayRemoveAt);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "clear") {
    arity("clear", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arrayClear);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "contains") {
    arity("contains", "1 argument", 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.movz(2, static_cast<std::uint16_t>(kTagArray));
    e.ldrUoff(3, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.contains);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "indexOf") {
    arity("indexOf", "1 argument", 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase));
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(rt.arrayIndexOf);
    e.movz(9, static_cast<std::uint16_t>(kTagInt));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "join") {
    arityAtMost("join", "between 0 and 1 arguments", 1);
    {
      const std::optional<Encoder::Label> noArg1 = emitArmArgBelow(e, ctx, 1);
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      Encoder::Label sepReady = e.newLabel();
      e.b(sepReady);
      if (noArg1) {
        e.bind(*noArg1);
        e.movz(1, 0);  // no separator
        e.movz(2, 0);
      }
      e.bind(sepReady);
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arrayJoin);
    e.movz(9, static_cast<std::uint16_t>(kTagStr));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "map" || name == "filter" || name == "each" || name == "find" ||
             name == "any" || name == "all") {
    arity(name.c_str(), "1 argument", 1);
    // The VM guards the callback where it calls it, so a receiver with no items
    // never looks at the argument: `[].map(1)` answers `[]`.
    Encoder::Label fnOk = e.newLabel();
    e.ldrUoff(9, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotArrayLengthOffset));
    e.cbz(9, fnOk);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagFunc));
    e.bCond(Encoder::Eq, fnOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    emitTypeFail(e, rt, 9, 10,
                 addStringMessage(e, *plan.blobs, name + "() must be a function, got '"),
                 kGlobalsBase);
    e.bind(fnOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase));
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    if (name == "map") {
      e.bl(rt.arrayMap);
      e.movz(9, static_cast<std::uint16_t>(kTagArray));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    } else if (name == "filter") {
      e.bl(rt.arrayFilter);
      e.movz(9, static_cast<std::uint16_t>(kTagArray));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    } else if (name == "each") {
      e.bl(rt.arrayEach);
      e.movz(9, static_cast<std::uint16_t>(kTagArray));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    } else if (name == "find") {
      e.bl(rt.arrayFind);
      emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    } else {
      e.movz(3, static_cast<std::uint16_t>(name == "all" ? 1 : 0));
      e.bl(rt.arrayAnyAll);
      e.movz(9, static_cast<std::uint16_t>(kTagBool));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    }
    e.b(ctx.done);
  } else if (name == "sort" || name == "sorted") {
    arityAtMost(name.c_str(), "between 0 and 1 arguments", 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg1 = emitArmArgBelow(e, ctx, 1);
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.movz(3, 1);
      if (noArg1) {
        Encoder::Label afterArg1 = e.newLabel();
        e.b(afterArg1);
        e.bind(*noArg1);
        e.movz(1, 0);
        e.movz(2, 0);
        e.movz(3, 0);
        e.bind(afterArg1);
      }
    }
    e.bl(name == "sort" ? rt.arraySort : rt.arraySorted);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "sum") {
    arity("sum", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arraySum);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "reduce") {
    arityBetween("reduce", "between 1 and 2 arguments", 1, 2);
    Encoder::Label fnOk = e.newLabel();
    e.ldrUoff(9, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotArrayLengthOffset));
    e.cbz(9, fnOk);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagFunc));
    e.bCond(Encoder::Eq, fnOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    emitTypeFail(e, rt, 9, 10,
                 addStringMessage(e, *plan.blobs, "reduce() must be a function, got '"),
                 kGlobalsBase);
    e.bind(fnOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase));
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.movz(3, 1);
      e.ldrUoff(4, kRegFileBase, at(ctx.argvBase + 1));
      e.ldrUoff(5, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      if (noArg2) {
        Encoder::Label afterArg2 = e.newLabel();
        e.b(afterArg2);
        e.bind(*noArg2);
        e.movz(3, 0);
        e.movz(4, 0);
        e.movz(5, 0);
        e.bind(afterArg2);
      }
    }
    e.bl(rt.arrayReduce);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "slice") {
    arityAtMost("slice", "between 0 and 2 arguments", 2);
    for (int arg = 1; arg <= 2; ++arg) {
      const std::optional<Encoder::Label> noArg = emitArmArgBelow(e, ctx, arg);
      if (noArg) {
        // The argument is absent, and so is every later one.
        e.bind(*noArg);
        break;
      }
      e.ldrUoff(9, kRegFileBase, at(ctx.argvBase + arg - 1));
      e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
      Encoder::Label ok = e.newLabel();
      e.bCond(Encoder::Eq, ok);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + arg - 1) + kSlotPayload);
      failType("slice", arg == 1 ? "an integer start" : "an integer end", 9, 10);
      e.bind(ok);
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg1 = emitArmArgBelow(e, ctx, 1);
      e.movz(1, 1);
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      if (noArg1) {
        Encoder::Label afterArg1 = e.newLabel();
        e.b(afterArg1);
        e.bind(*noArg1);
        e.movz(1, 0);
        e.movz(2, 0);
        e.bind(afterArg1);
      }
    }
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.movz(3, 1);
      e.ldrUoff(4, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      if (noArg2) {
        Encoder::Label afterArg2 = e.newLabel();
        e.b(afterArg2);
        e.bind(*noArg2);
        e.movz(3, 0);
        e.movz(4, 0);
        e.bind(afterArg2);
      }
    }
    e.bl(rt.arraySlice);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "concat") {
    arity("concat", "1 argument", 1);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
    Encoder::Label otherIsArray = e.newLabel();
    e.bCond(Encoder::Eq, otherIsArray);
    emitFailCall(e, rt.fail, rt.concatExpectsArray);
    e.bind(otherIsArray);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(rt.arrayConcat);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "reversed") {
    arity("reversed", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arrayReversed);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "reverse") {
    arity("reverse", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arrayReverse);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "clone") {
    arity("clone", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.arrayClone);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "length") {
    e.ldrUoff(13, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotArrayLengthOffset));
    e.movz(9, static_cast<std::uint16_t>(kTagInt));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 13);
    e.b(ctx.memberValue);
  } else {
    e.b(ctx.refuse);
  }
}

// A string's bound methods and `length`. Shared by the fused call site and the
// body of a method read as a value.
void emitStringMethodArm(Encoder& e, const Runtime& rt, const Plan& plan, const std::string& name,
                         const MethodArmCtx& ctx) {
  const auto at = [](std::uint32_t s) { return static_cast<std::uint32_t>(kSlotSize * s); };
  const auto arity = [&](const char* method, const char* expected, int expectedCount) {
    emitArmArityMessage(e, rt, ctx,
                        addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected),
                        expectedCount);
  };
  const auto arityBetween = [&](const char* method, const char* expected, int lo, int hi) {
    emitArmArityBetweenMessage(
        e, rt, ctx, addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected), lo,
        hi);
  };
  const auto failType = [&](const char* method, const char* expected, int tagReg, int payloadReg) {
    // `emitTypeFail` reads the prefix as an `AotString` and appends the type
    // name and the closing quote, so the blob carries the opening quote.
    const Message prefix = addStringMessage(
        e, *plan.blobs, std::string(method) + "() expects " + expected + ", got '");
    emitTypeFail(e, rt, tagReg, payloadReg, prefix, kGlobalsBase);
  };

  if (name == "contains" || name == "startsWith" || name == "endsWith" || name == "indexOf") {
    arity(name.c_str(), "1 argument", 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagStr));
    Encoder::Label argOk = e.newLabel();
    e.bCond(Encoder::Eq, argOk);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType(name.c_str(),
             name == "startsWith" ? "a string prefix"
                                  : (name == "endsWith" ? "a string suffix" : "a string text"),
             10, 11);
    e.bind(argOk);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    if (name == "contains") {
      e.bl(rt.strContains);
    } else if (name == "startsWith") {
      e.bl(rt.strStartsWith);
    } else if (name == "endsWith") {
      e.bl(rt.strEndsWith);
    } else {
      e.bl(rt.strIndexOf);
    }
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "repeat") {
    arity("repeat", "1 argument", 1);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label argOk = e.newLabel();
    e.bCond(Encoder::Eq, argOk);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("repeat", "an integer count", 10, 11);
    e.bind(argOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(rt.strRepeat);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "reversed") {
    arity("reversed", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.strReverse);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "trim" || name == "trimStart" || name == "trimEnd") {
    arity(name.c_str(), "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    const std::uint32_t side = name == "trim" ? 0u : (name == "trimStart" ? 1u : 2u);
    e.movz(1, static_cast<std::uint16_t>(side));
    e.bl(rt.strTrim);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "substr") {
    arityBetween("substr", "between 1 and 2 arguments", 1, 2);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label argOk = e.newLabel();
    e.bCond(Encoder::Eq, argOk);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("substr", "an integer start", 10, 11);
    e.bind(argOk);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + 1));
      e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
      Encoder::Label arg2Ok = e.newLabel();
      e.bCond(Encoder::Eq, arg2Ok);
      e.ldrUoff(11, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      failType("substr", "an integer length", 10, 11);
      e.bind(arg2Ok);
      e.ldrUoff(3, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      e.movz(2, 1);
      if (noArg2) {
        Encoder::Label afterArg2 = e.newLabel();
        e.b(afterArg2);
        e.bind(*noArg2);
        e.movz(2, 0);
        e.movz(3, 0);
        e.bind(afterArg2);
      }
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.strSubstr);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "chars") {
    arity("chars", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.strChars);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "byteAt") {
    arity("byteAt", "1 argument", 1);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label argOk = e.newLabel();
    e.bCond(Encoder::Eq, argOk);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("byteAt", "an integer index", 10, 11);
    e.bind(argOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(rt.strByteAt);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "byteIndexOf") {
    arityBetween("byteIndexOf", "between 1 and 2 arguments", 1, 2);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label byteOk = e.newLabel();
    e.bCond(Encoder::Eq, byteOk);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("byteIndexOf", "an integer byte", 10, 11);
    e.bind(byteOk);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + 1));
      e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
      Encoder::Label startOk = e.newLabel();
      e.bCond(Encoder::Eq, startOk);
      e.ldrUoff(11, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      failType("byteIndexOf", "an integer start", 10, 11);
      e.bind(startOk);
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      if (noArg2) {
        Encoder::Label afterArg2 = e.newLabel();
        e.b(afterArg2);
        e.bind(*noArg2);
        e.movz(2, 0);
        e.bind(afterArg2);
      }
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.strByteIndexOf);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "byteSlice") {
    arity("byteSlice", "2 arguments", 2);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label startTyped = e.newLabel();
    e.bCond(Encoder::Eq, startTyped);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType("byteSlice", "an integer start", 10, 11);
    e.bind(startTyped);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + 1));
    e.cmpImm(10, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label endTyped = e.newLabel();
    e.bCond(Encoder::Eq, endTyped);
    e.ldrUoff(11, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
    failType("byteSlice", "an integer end", 10, 11);
    e.bind(endTyped);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
    e.bl(rt.strByteSlice);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "parseIntAt" || name == "parseDoubleAt") {
    const bool isDouble = name == "parseDoubleAt";
    arity(name.c_str(), "1 argument", 1);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label offsetOk = e.newLabel();
    e.bCond(Encoder::Eq, offsetOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType(name.c_str(), "an integer offset", 9, 10);
    e.bind(offsetOk);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.bl(isDouble ? rt.strParseDoubleAt : rt.strParseIntAt);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "upper" || name == "lower") {
    emitArmArityMessage(e, rt, ctx, name == "upper" ? rt.upperArity : rt.lowerArity, 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(name == "upper" ? rt.strUpper : rt.strLower);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "lines") {
    emitArmArityMessage(e, rt, ctx, rt.linesArity, 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.strLines);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "replace" || name == "replaceFirst") {
    emitArmArityMessage(e, rt, ctx, name == "replace" ? rt.replaceArity : rt.replaceFirstArity, 2);
    for (int arg = 1; arg <= 2; ++arg) {
      e.ldrUoff(9, kRegFileBase, at(ctx.argvBase + arg - 1));
      e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
      Encoder::Label ok = e.newLabel();
      e.bCond(Encoder::Eq, ok);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + arg - 1) + kSlotPayload);
      failType(name.c_str(), arg == 1 ? "a string search text" : "a string replacement text", 9,
               10);
      e.bind(ok);
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
    e.bl(name == "replace" ? rt.strReplace : rt.strReplaceFirst);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "padStart" || name == "padEnd") {
    emitArmArityBetweenMessage(e, rt, ctx, name == "padStart" ? rt.padStartArity : rt.padEndArity,
                               1, 2);
    e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
    e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
    Encoder::Label widthOk = e.newLabel();
    e.bCond(Encoder::Eq, widthOk);
    e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    failType(name.c_str(), "an integer width", 9, 10);
    e.bind(widthOk);
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.ldrUoff(9, kRegFileBase, at(ctx.argvBase + 1));
      e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
      Encoder::Label fillOk = e.newLabel();
      e.bCond(Encoder::Eq, fillOk);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      failType(name.c_str(), "a string fill", 9, 10);
      e.bind(fillOk);
      if (noArg2) e.bind(*noArg2);
    }
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg2 = emitArmArgBelow(e, ctx, 2);
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      if (noArg2) {
        Encoder::Label afterArg2 = e.newLabel();
        e.b(afterArg2);
        e.bind(*noArg2);
        e.adrLong(2, rt.spaceString);
        e.bind(afterArg2);
      }
    }
    e.bl(name == "padStart" ? rt.strPadStart : rt.strPadEnd);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "split") {
    emitArmArityBetweenMessage(e, rt, ctx, rt.splitArity, 0, 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    {
      const std::optional<Encoder::Label> noArg1 = emitArmArgBelow(e, ctx, 1);
      e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
      e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
      Encoder::Label sepOk = e.newLabel();
      e.bCond(Encoder::Eq, sepOk);
      e.ldrUoff(10, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      failType("split", "a string separator", 9, 10);
      e.bind(sepOk);
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.ldrUoff(9, 1, static_cast<std::uint32_t>(kAotStringLengthOffset));
      Encoder::Label withSeparator = e.newLabel();
      Encoder::Label splitDone = e.newLabel();
      e.cbnz(9, withSeparator);
      e.bl(rt.strChars);
      e.b(splitDone);
      e.bind(withSeparator);
      e.movz(1, 1);
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.strSplit);
      e.bind(splitDone);
      if (noArg1) {
        Encoder::Label afterArg1 = e.newLabel();
        e.b(afterArg1);
        e.bind(*noArg1);
        e.movz(1, 0);
        e.movz(2, 0);
        e.bl(rt.strSplit);
        e.bind(afterArg1);
      }
    }
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "length") {
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.utf8Length);
    e.movz(9, static_cast<std::uint16_t>(kTagInt));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.memberValue);
  } else if (name == "byteLength") {
    e.ldrUoff(13, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotStringLengthOffset));
    e.movz(9, static_cast<std::uint16_t>(kTagInt));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 13);
    e.b(ctx.memberValue);
  } else {
    e.b(ctx.refuse);
  }
  // The array methods: the mutations go through the one index store,
  // so growth stays in `oskel_array_set`, and `contains` reuses the
  // membership helper with the receiver as the haystack.
}

// A map's bound methods, `length` and the class-table answers. Shared by the
// fused call site and the body of a method read as a value.
void emitMapMethodArm(Encoder& e, const Runtime& rt, const Plan& plan, const std::string& name,
                      const MethodArmCtx& ctx) {
  const auto at = [](std::uint32_t s) { return static_cast<std::uint32_t>(kSlotSize * s); };
  const auto arity = [&](const char* method, const char* expected, int expectedCount) {
    const Message message =
        addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected);
    if (ctx.argcSlot < 0) {
      if (ctx.staticArgc != expectedCount) emitMethodArityFail(e, rt, ctx.staticArgc, message);
      return;
    }
    emitArgcLoad(e, ctx.argcSlot);
    Encoder::Label ok = e.newLabel();
    e.cmpImm(11, static_cast<std::uint32_t>(expectedCount));
    e.bCond(Encoder::Eq, ok);
    emitMethodArityFailReg(e, rt, 11, message);
    e.bind(ok);
  };
  const auto arityBetween = [&](const char* method, const char* expected, int lo, int hi) {
    const Message message =
        addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected);
    if (ctx.argcSlot < 0) {
      if (ctx.staticArgc < lo || ctx.staticArgc > hi) {
        emitMethodArityFail(e, rt, ctx.staticArgc, message);
      }
      return;
    }
    emitArgcLoad(e, ctx.argcSlot);
    Encoder::Label bad = e.newLabel();
    Encoder::Label ok = e.newLabel();
    e.cmpImm(11, static_cast<std::uint32_t>(lo));
    e.bCond(Encoder::Lt, bad);
    e.cmpImm(11, static_cast<std::uint32_t>(hi));
    e.bCond(Encoder::Gt, bad);
    e.b(ok);
    e.bind(bad);
    emitMethodArityFailReg(e, rt, 11, message);
    e.bind(ok);
  };
  // The label the *absent* case starts at, for an optional argument: none when
  // the site's own count proves the argument is there, so a fused site keeps
  // the bytes it had.
  const auto argcBelow = [&](int count) -> std::optional<Encoder::Label> {
    if (ctx.argcSlot < 0) {
      if (ctx.staticArgc >= count) return std::nullopt;
      Encoder::Label absent = e.newLabel();
      e.b(absent);
      return absent;
    }
    emitArgcLoad(e, ctx.argcSlot);
    Encoder::Label absent = e.newLabel();
    e.cmpImm(11, static_cast<std::uint32_t>(count));
    e.bCond(Encoder::Lt, absent);
    return absent;
  };

  const auto emitMapMemberOrNil = [&] {
    if (name == "length") {
      e.ldrUoff(13, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotMapLengthOffset));
      e.movz(9, static_cast<std::uint16_t>(kTagInt));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 13);
    } else {
      e.movz(9, static_cast<std::uint16_t>(kTagNil));
      e.movz(13, 0);
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 13);
    }
    e.b(ctx.memberValue);
  };

  {
    const Encoder::Label methodName = addString(e, *plan.blobs, name);
    Encoder::Label notAField = e.newLabel();
    Encoder::Label afterMethods = e.newLabel();
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.mapHas);
    e.cbz(0, notAField);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.mapGet);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.memberValue);
    e.bind(notAField);
    if (name == "has") {
      arity("has", "1 argument", 1);
      e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapKeyTyped);
      e.movReg(1, 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapHas);
      e.movz(9, static_cast<std::uint16_t>(kTagBool));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
      e.b(ctx.done);
    } else if (name == "get") {
      arityBetween("get", "between 1 and 2 arguments", 1, 2);
      // A present key may hold nil, so presence is asked first and the
      // key is canonicalised again for the read.
      e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapKeyTyped);
      e.movReg(1, 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapHas);
      Encoder::Label absent = e.newLabel();
      e.cbz(0, absent);
      e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapKeyTyped);
      e.movReg(1, 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapGet);
      emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
      e.b(ctx.done);
      e.bind(absent);
      {
        // `get(key)` answers nil; `get(key, default)` the default. A
        // body learns the count from the call, so the two shapes are a
        // runtime branch there and a compile-time one at a fused site.
        const std::optional<Encoder::Label> noDefault = argcBelow(2);
        e.ldrUoff(9, kRegFileBase, at(ctx.argvBase + 1));
        e.ldrUoff(10, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
        emitStore(e, static_cast<int>(ctx.destSlot), 9, 10);
        if (noDefault) {
          // The compare branched here, so the default is the *other* path: it
          // goes after the answer, and the fall-through is the argument.
          Encoder::Label after = e.newLabel();
          e.b(after);
          e.bind(*noDefault);
          e.movz(9, static_cast<std::uint16_t>(kTagNil));
          emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
          e.bind(after);
        }
        e.b(ctx.done);
      }
    } else if (name == "set") {
      arity("set", "2 arguments", 2);
      e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapKeyTyped);
      e.movReg(1, 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.ldrUoff(2, kRegFileBase, at(ctx.argvBase + 1));
      e.ldrUoff(3, kRegFileBase, at(ctx.argvBase + 1) + kSlotPayload);
      e.ldrUoff(4, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(5, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapSet);
      e.movz(9, static_cast<std::uint16_t>(kTagMap));
      e.ldrUoff(10, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 10);
      e.b(ctx.done);
    } else if (name == "delete") {
      arity("delete", "1 argument", 1);
      e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapKeyTyped);
      e.movReg(1, 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapDelete);
      e.movz(9, static_cast<std::uint16_t>(kTagBool));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
      e.b(ctx.done);
    } else if (name == "clear") {
      arity("clear", "0 arguments", 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapClear);
      e.movz(9, static_cast<std::uint16_t>(kTagMap));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
      e.b(ctx.done);
    } else if (name == "merge") {
      arity("merge", "1 argument", 1);
      e.ldrUoff(9, kRegFileBase, at(ctx.argvBase));
      e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
      Encoder::Label otherIsMap = e.newLabel();
      e.bCond(Encoder::Eq, otherIsMap);
      emitFailCall(e, rt.fail, rt.mergeExpectsMap);
      e.bind(otherIsMap);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
      e.bl(rt.mapMerge);
      e.movz(9, static_cast<std::uint16_t>(kTagMap));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
      e.b(ctx.done);
    } else if (name == "clone") {
      arity("clone", "0 arguments", 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(rt.mapClone);  // answers the tag in x0 and the copy in x1
      emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
      e.b(ctx.done);
    } else if (name == "keys" || name == "values" || name == "entries") {
      arity(name.c_str(), "0 arguments", 0);
      e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
      e.bl(name == "keys" ? rt.mapKeys : (name == "values" ? rt.mapValues : rt.mapEntries));
      e.movz(9, static_cast<std::uint16_t>(kTagArray));
      emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
      e.b(ctx.done);
    } else {
      e.b(afterMethods);
    }
    e.bind(afterMethods);
  }
  if (planHasClasses(plan)) {
    // A class instance answers its own method: the binder hands back
    // the body with the receiver captured, and the call is the ordinary
    // closure call. A name the class does not have leaves nil in the
    // callee slot, so the generic path reports the VM's sentence. A
    // plain map keeps its entries as the callee -- `super.m()` reads
    // the parent's method table, which is one.
    const Encoder::Label methodName = addString(e, *plan.blobs, name);
    Encoder::Label classDispatch = e.newLabel();
    e.ldrUoff(9, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotMapClassNameOffset));
    e.cbnz(9, classDispatch);
    Encoder::Label plainMember = e.newLabel();
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.mapGet);
    e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
    e.bCond(Encoder::Eq, plainMember);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.memberValue);
    e.bind(plainMember);
    emitMapMemberOrNil();
    e.bind(classDispatch);
    // A field the instance carries -- a reassigned method included --
    // is the callee, so it is answered before the class table. The
    // test is presence: a field holding nil is still a field.
    Encoder::Label notAField = e.newLabel();
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.mapHas);
    e.cbz(0, notAField);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.mapGet);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.memberValue);
    e.bind(notAField);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.adrLong(1, methodName);
    e.bl(rt.bindMethod);
    e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
    Encoder::Label bound = e.newLabel();
    e.bCond(Encoder::Eq, bound);
    emitMapMemberOrNil();
    e.bind(bound);
    if (ctx.argcSlot >= 0) {
      emitArgcLoad(e, ctx.argcSlot);
      e.movReg(2, 11);
    } else {
      e.movImm64(2, static_cast<std::uint64_t>(ctx.staticArgc));
    }
    e.movImm64(3, static_cast<std::uint64_t>(kSlotSize * ctx.argvBase));
    e.addReg(3, kRegFileBase, 3);
    e.bl(rt.call);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else {
    // The program declares no class at all, so a map is always plain:
    // `length` or nil, the answer `memberGet` gives past the methods.
    emitMapMemberOrNil();
  }
}

Encoder::Label methodValueBodyLabel(Encoder& e, const Runtime& rt, const std::string& key);

// The bound closure a member read answers for a builtin method: the body the
// chunk asked for, over a cell holding the receiver. Answers the value in
// x0/x1 -- the tag and the closure -- so the caller stores it where it wants.
void emitMethodValueClosure(Encoder& e, const Runtime& rt, const std::string& key,
                            std::uint16_t receiverTag, std::uint32_t recvSlot,
                            std::uint32_t destSlot) {
  const Encoder::Label body = methodValueBodyLabel(e, rt, key);
  const std::uint32_t payload = static_cast<std::uint32_t>(kSlotSize * destSlot + kSlotPayload);
  e.movz(0, receiverTag);
  e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * recvSlot + kSlotPayload));
  e.bl(rt.cellNew);
  e.strUoff(0, kRegFileBase, payload);  // parked across the closure allocation
  e.adrLong(0, body);
  e.movz(1, 0);  // arity: the body checks the count the call carries
  e.movz(2, 1);  // one upvalue, the receiver
  e.movz(3, 0);
  e.bl(rt.closure);
  e.ldrUoff(9, kRegFileBase, payload);
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotClosureHeaderSize));
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagFunc));
}

// A range's methods: `contains` and `toArray`, plus `length`, which is a member
// and therefore a value the call words.
void emitRangeMethodArm(Encoder& e, const Runtime& rt, const Plan& plan, const std::string& name,
                        const MethodArmCtx& ctx) {
  const auto at = [](std::uint32_t s) { return static_cast<std::uint32_t>(kSlotSize * s); };
  const auto arity = [&](const char* method, const char* expected, int expectedCount) {
    const Message message =
        addMessage(e, *plan.blobs, std::string(method) + "() expects " + expected);
    if (ctx.argcSlot < 0) {
      if (ctx.staticArgc != expectedCount) emitMethodArityFail(e, rt, ctx.staticArgc, message);
      return;
    }
    emitArgcLoad(e, ctx.argcSlot);
    Encoder::Label ok = e.newLabel();
    e.cmpImm(11, static_cast<std::uint32_t>(expectedCount));
    e.bCond(Encoder::Eq, ok);
    emitMethodArityFailReg(e, rt, 11, message);
    e.bind(ok);
  };
  if (name == "contains") {
    arity("contains", "1 argument", 1);
    e.ldrUoff(0, kRegFileBase, at(ctx.argvBase));
    e.ldrUoff(1, kRegFileBase, at(ctx.argvBase) + kSlotPayload);
    e.movz(2, static_cast<std::uint16_t>(kTagRange));
    e.ldrUoff(3, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.contains);
    emitStore(e, static_cast<int>(ctx.destSlot), 0, 1);
    e.b(ctx.done);
  } else if (name == "toArray") {
    arity("toArray", "0 arguments", 0);
    e.ldrUoff(0, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    e.bl(rt.rangeToArray);
    e.movz(9, static_cast<std::uint16_t>(kTagArray));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 0);
    e.b(ctx.done);
  } else if (name == "length") {
    // `length` is a member of the four collection receivers, not a method: the
    // VM reads the count and then fails to call it, so answer the value and let
    // the call word that sentence.
    e.ldrUoff(13, kRegFileBase, at(ctx.recvSlot) + kSlotPayload);
    emitRangeLength(e, 13, 13);
    e.movz(9, static_cast<std::uint16_t>(kTagInt));
    emitStore(e, static_cast<int>(ctx.destSlot), 9, 13);
    e.b(ctx.memberValue);
  } else {
    e.b(ctx.refuse);
  }
}

// The label of the body for `<family>.<name>`, created on first use.
Encoder::Label methodValueBodyLabel(Encoder& e, const Runtime& rt, const std::string& key) {
  const auto it = rt.methodValueBodies.find(key);
  if (it != rt.methodValueBodies.end()) return it->second;
  const Encoder::Label label = e.newLabel();
  rt.methodValueBodies.emplace(key, label);
  return label;
}

// One body per method a program reads as a value. It is entered the way
// `oskel_call` enters any body -- x0 the argument window, x1 the count, x2 the
// closure -- takes the receiver out of the closure's first cell, and copies the
// arguments into a window of its own so the arm emitter reads them exactly as
// it does at a fused site.
void emitMethodValueBody(Encoder& e, const Runtime& rt, const Plan& plan, const std::string& key,
                         Encoder::Label label) {
  const std::size_t dot = key.find('.');
  if (dot == std::string::npos) throw LoweringError("arm64: malformed method body '" + key + "'");
  const std::string family = key.substr(0, dot);
  const std::string name = key.substr(dot + 1);
  e.bind(label);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.movReg(23, 1);  // argc, for the copy loop below
  adjustStack(e, kMethodValueFrameBytes, false);
  e.addImm(kRegFileBase, 31, 0);
  e.ldrUoff(9, 2, static_cast<std::uint32_t>(kAotClosureHeaderSize));
  e.ldrUoff(10, 9, 0);
  e.ldrUoff(11, 9, 8);
  e.strUoff(10, kRegFileBase, 0);
  e.strUoff(11, kRegFileBase, static_cast<std::uint32_t>(kSlotPayload));
  e.strUoff(23, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * kMethodValueArgcSlot));
  {
    Encoder::Label copy = e.newLabel();
    Encoder::Label copied = e.newLabel();
    e.movz(9, 0);
    e.bind(copy);
    e.cmpReg(9, 23);
    e.bCond(Encoder::Ge, copied);
    e.cmpImm(9, kMethodValueMaxArgs);
    e.bCond(Encoder::Ge, copied);
    e.lslImm(10, 9, 4);
    e.addReg(11, 0, 10);
    e.ldrUoff(12, 11, 0);
    e.ldrUoff(13, 11, static_cast<std::uint32_t>(kSlotPayload));
    e.addImm(14, 10, static_cast<std::uint32_t>(kSlotSize));
    e.addReg(15, kRegFileBase, 14);
    e.strUoff(12, 15, 0);
    e.strUoff(13, 15, static_cast<std::uint32_t>(kSlotPayload));
    e.addImm(9, 9, 1);
    e.b(copy);
    e.bind(copied);
  }
  Encoder::Label bodyDone = e.newLabel();
  MethodArmCtx ctx;
  ctx.recvSlot = 0;
  ctx.destSlot = kMethodValueResultSlot;
  ctx.argvBase = 1;
  ctx.argcSlot = static_cast<int>(kMethodValueArgcSlot);
  ctx.done = bodyDone;
  ctx.memberValue = bodyDone;  // unreachable: a body exists only for a method
  ctx.refuse = bodyDone;
  if (family == "range") {
    emitRangeMethodArm(e, rt, plan, name, ctx);
  } else if (family == "map") {
    emitMapMethodArm(e, rt, plan, name, ctx);
  } else if (family == "string") {
    emitStringMethodArm(e, rt, plan, name, ctx);
  } else if (family == "array") {
    emitArrayMethodArm(e, rt, plan, name, ctx);
  } else {
    throw LoweringError("arm64: no bound-method body for '" + key + "'");
  }
  e.bind(bodyDone);
  e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * kMethodValueResultSlot));
  e.ldrUoff(1, kRegFileBase,
            static_cast<std::uint32_t>(kSlotSize * kMethodValueResultSlot + kSlotPayload));
  adjustStack(e, kMethodValueFrameBytes, true);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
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

  // A function's frame is on the shadow call stack from here to its return, so
  // a fatal error names the whole chain. Pushed after the arity check: a call
  // that never entered the body has no frame to report.
  if (!frame.isRoot && plan.sourceLineSlot >= 0) {
    emitTracePush(e, requireRuntime(), addString(e, *plan.blobs, proto.name));
  }

  const auto emitEpilogue = [&]() {
    if (!frame.isRoot) {
      const Runtime& traceRuntime = requireRuntime();
      if (traceRuntime.traceTopSlot >= 0) {
        const auto top = static_cast<std::uint32_t>(kSlotSize * traceRuntime.traceTopSlot +
                                                    kSlotPayload);
        e.ldrUoff(9, kGlobalsBase, top);
        e.subImm(9, 9, 1);
        e.strUoff(9, kGlobalsBase, top);
      }
    }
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
  // The member instruction's own line and column: a refusal names the member,
  // not the call, which is the position the VM reports.
  std::unordered_map<std::size_t, std::pair<int, int>> callMemberPos;
  {
    const std::vector<int> fused = fusedMemberCalls(proto, arm64Targets);
    for (std::size_t i = 0; i < proto.code.size(); ++i) {
      if (fused[i] == 0 || proto.code[i].op != OpCode::GETTABLE) continue;
      const std::string name = proto.constants[static_cast<std::size_t>(-fused[i] - 1)].asStr();
      for (std::size_t j = i + 1; j < proto.code.size() && j <= i + 32; ++j) {
        if (fused[j] == fused[i] && proto.code[j].op == OpCode::CALL) {
          skipGet.insert(i);
          callInfo[j] = {proto.code[i].b, name};
          callMemberPos[j] = {proto.code[i].line, proto.code[i].col};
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

  int lastLine = -1;
  int lastCol = -1;
  for (std::size_t i = 0; i < proto.code.size(); ++i) {
    if (labels[i].id >= 0) e.bind(labels[i]);
    const Instruction& ins = proto.code[i];
    // Publish the position so a runtime error names it (PHASE 10.3g). The
    // store is deduplicated by (line, column) except at a jump target, where
    // the path that reached the instruction may have published another one --
    // the same rule the x86-64 backend follows without a position table.
    if (plan.sourceLineSlot >= 0 && ins.line > 0 &&
        (labels[i].id >= 0 || ins.line != lastLine || ins.col != lastCol)) {
      e.movImm64(9, static_cast<std::uint64_t>(ins.line));
      e.strUoff(9, kGlobalsBase,
                static_cast<std::uint32_t>(kSlotSize * plan.sourceLineSlot + kSlotPayload));
      e.movImm64(9, static_cast<std::uint64_t>(ins.col));
      e.strUoff(9, kGlobalsBase,
                static_cast<std::uint32_t>(kSlotSize * plan.sourceColSlot + kSlotPayload));
      lastLine = ins.line;
      lastCol = ins.col;
    }
    switch (ins.op) {
      case OpCode::LOADK: {
        const Value& value = proto.constants.at(static_cast<std::size_t>(ins.b));
        if (value.isStr()) {
          if (plan.stringLabels == nullptr || plan.blobs == nullptr) {
            throw LoweringError("arm64: string constants need a data section");
          }
          Encoder::Label& label = (*plan.stringLabels)[static_cast<std::size_t>(ins.b)];
          if (label.id < 0) label = addString(e, *plan.blobs, value.asStr());
          e.adrLong(0, label);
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
      case OpCode::GTE: {
        const Runtime& rt = requireRuntime();
        if (ins.op == OpCode::ADD) {
          // `a + b` concatenates two strings and adds two numbers; the tag
          // check runs before anything is written, so the numeric helper sees
          // the operands untouched.
          Encoder::Label numeric = e.newLabel();
          Encoder::Label maybeArray = e.newLabel();
          Encoder::Label done = e.newLabel();
          e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
          e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.cmpImm(0, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, maybeArray);
          e.cmpImm(2, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Ne, numeric);
          e.bl(rt.concat);
          emitStore(e, ins.a, 0, 1);
          e.b(done);
          e.bind(maybeArray);
          e.cmpImm(0, static_cast<std::uint32_t>(kTagArray));
          e.bCond(Encoder::Ne, numeric);
          e.cmpImm(2, static_cast<std::uint32_t>(kTagArray));
          e.bCond(Encoder::Ne, numeric);
          e.movReg(0, 1);
          e.movReg(1, 3);
          e.bl(rt.arrayConcat);
          e.movz(9, static_cast<std::uint16_t>(kTagArray));
          emitStore(e, ins.a, 9, 0);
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
          case OpCode::POW:
            helper = rt.powOp;
            break;
          case OpCode::BAND:
            helper = rt.band;
            break;
          case OpCode::BOR:
            helper = rt.bor;
            break;
          case OpCode::BXOR:
            helper = rt.bxor;
            break;
          case OpCode::SHL:
            helper = rt.shl;
            break;
          case OpCode::SHR:
            helper = rt.shr;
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
        Encoder::Label genericCall = e.newLabel();
        Encoder::Label afterFused = e.newLabel();
        // The GETTABLE a fusion replaced would have published this position, and
        // a failure raised by the call names it: publish it on the paths that
        // can raise instead of on every successful call. An unfused site keeps
        // the publish its own GETTABLE emitted.
        const auto publishCallPosition = [&] {
          if (plan.sourceLineSlot < 0 || callInfo.count(i) == 0) return;
          const auto pos = callMemberPos.at(i);
          e.movImm64(9, static_cast<std::uint64_t>(pos.first));
          e.strUoff(9, kGlobalsBase,
                    static_cast<std::uint32_t>(kSlotSize * plan.sourceLineSlot + kSlotPayload));
          e.movImm64(9, static_cast<std::uint64_t>(pos.second));
          e.strUoff(9, kGlobalsBase,
                    static_cast<std::uint32_t>(kSlotSize * plan.sourceColSlot + kSlotPayload));
        };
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
          Encoder::Label done = e.newLabel();
          if (name == "clone") {
            // `clone` copies the entries and nothing else, so it answers the
            // same map for a class instance as for a plain one. The class
            // desugaring calls it: a child's method table is a clone of the
            // parent's. No string receiver and no other map member is
            // lowered, so both fall to the one refusal.
            Encoder::Label cloneNotMap = e.newLabel();
            e.ldrUoff(9, kRegFileBase, slot(recvReg));
            e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
            e.bCond(Encoder::Ne, cloneNotMap);
            if (ins.b != 0) failArity("clone", "0 arguments", ins.b);
            e.ldrUoff(0, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.bl(rt.mapClone);
            emitStore(e, ins.a, 0, 1);
            e.b(done);
            e.bind(cloneNotMap);
          }
          Encoder::Label unsupported = e.newLabel();
          Encoder::Label stringReceiver = e.newLabel();
          Encoder::Label arrayReceiver = e.newLabel();
          Encoder::Label mapReceiver = e.newLabel();
          Encoder::Label rangeReceiver = e.newLabel();
          Encoder::Label errorReceiver = e.newLabel();
          e.ldrUoff(9, kRegFileBase, slot(recvReg));
          e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Eq, stringReceiver);
          e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
          e.bCond(Encoder::Eq, arrayReceiver);
          e.cmpImm(9, static_cast<std::uint32_t>(kTagRange));
          e.bCond(Encoder::Eq, rangeReceiver);
          e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
          e.bCond(Encoder::Eq, mapReceiver);
          e.cmpImm(9, static_cast<std::uint32_t>(kTagError));
          e.bCond(Encoder::Eq, errorReceiver);
          e.b(unsupported);

          // An error quotes its text through `message` and its number through
          // `code`; both are values, so the call words the VM's sentence. Any
          // other name keeps the refusal -- the VM fails there too.
          e.bind(errorReceiver);
          if (name == "message") {
            e.ldrUoff(13, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotErrorMessageOffset));
            e.movz(9, static_cast<std::uint16_t>(kTagStr));
            emitStore(e, ins.a, 9, 13);
            e.b(genericCall);
          } else if (name == "code") {
            e.ldrUoff(13, kRegFileBase, slot(recvReg) + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotErrorCodeOffset));
            e.movz(9, static_cast<std::uint16_t>(kTagInt));
            emitStore(e, ins.a, 9, 13);
            e.b(genericCall);
          } else {
            e.b(unsupported);
          }

          // A range answers `contains` and `toArray`; `length` is a member. The
          // arm is shared with the body a method read as a value runs.
          e.bind(rangeReceiver);
          {
            MethodArmCtx ctx;
            ctx.recvSlot = static_cast<std::uint32_t>(recvReg);
            ctx.destSlot = static_cast<std::uint32_t>(ins.a);
            ctx.argvBase = static_cast<std::uint32_t>(ins.a + 1);
            ctx.staticArgc = ins.b;
            ctx.done = done;
            ctx.memberValue = genericCall;
            ctx.refuse = unsupported;
            emitRangeMethodArm(e, rt, plan, name, ctx);
          }

          // A map answers its entries as the callee first -- a field, a plain
          // map's own key -- then the bound methods, then the class table. The
          // arm is shared with the body a method read as a value runs.
          e.bind(mapReceiver);
          {
            MethodArmCtx ctx;
            ctx.recvSlot = static_cast<std::uint32_t>(recvReg);
            ctx.destSlot = static_cast<std::uint32_t>(ins.a);
            ctx.argvBase = static_cast<std::uint32_t>(ins.a + 1);
            ctx.staticArgc = ins.b;
            ctx.done = done;
            ctx.memberValue = genericCall;
            ctx.refuse = unsupported;
            emitMapMethodArm(e, rt, plan, name, ctx);
          }

          e.bind(stringReceiver);
          {
            MethodArmCtx ctx;
            ctx.recvSlot = static_cast<std::uint32_t>(recvReg);
            ctx.destSlot = static_cast<std::uint32_t>(ins.a);
            ctx.argvBase = static_cast<std::uint32_t>(ins.a + 1);
            ctx.staticArgc = ins.b;
            ctx.done = done;
            ctx.memberValue = genericCall;
            ctx.refuse = unsupported;
            emitStringMethodArm(e, rt, plan, name, ctx);
          }

          e.bind(arrayReceiver);
          {
            MethodArmCtx ctx;
            ctx.recvSlot = static_cast<std::uint32_t>(recvReg);
            ctx.destSlot = static_cast<std::uint32_t>(ins.a);
            ctx.argvBase = static_cast<std::uint32_t>(ins.a + 1);
            ctx.staticArgc = ins.b;
            ctx.done = done;
            ctx.memberValue = genericCall;
            ctx.refuse = unsupported;
            emitArrayMethodArm(e, rt, plan, name, ctx);
          }
          e.bind(unsupported);
          // The VM words this `type '<t>' has no member '<name>'` at the
          // member's position too.
          publishCallPosition();
          {
            const Encoder::Label label = addString(e, *plan.blobs, name);
            e.ldrUoff(9, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * recvReg));
            e.ldrUoff(10, kRegFileBase,
                      static_cast<std::uint32_t>(kSlotSize * recvReg + kSlotPayload));
            emitNoMemberFail(e, rt, 9, 10, label, false);
          }
          e.bind(done);
          e.b(afterFused);
        }

        e.bind(genericCall);
        // A member that answered a value rather than a method (`length`, a map
        // entry holding an int) is the callee here: the VM reads the value and
        // fails to call it, quoting the type at the member's position.
        publishCallPosition();
        {
          Encoder::Label callable = e.newLabel();
          e.ldrUoff(9, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
          e.cmpImm(9, static_cast<std::uint32_t>(kTagFunc));
          e.bCond(Encoder::Eq, callable);
          e.ldrUoff(10, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
          emitTypeFail(e, rt, 9, 10, rt.notCallable, kGlobalsBase);
          e.bind(callable);
        }
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
        e.movImm64(2, static_cast<std::uint64_t>(ins.b));
        e.movImm64(3, static_cast<std::uint64_t>(kSlotSize * (ins.a + 1)));
        e.addReg(3, kRegFileBase, 3);
        e.bl(rt.call);
        emitStore(e, ins.a, 0, 1);
        e.bind(afterFused);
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
        e.adrLong(0, (*frame.childLabels)[static_cast<std::size_t>(ins.b)]);
        e.movImm64(1, static_cast<std::uint64_t>(child.numParams));
        e.movImm64(2, static_cast<std::uint64_t>(child.upvalues.size()));
        e.adrLong(3, (*frame.displayLabels)[static_cast<std::size_t>(ins.b)]);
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
        // `type '<t>' has no member '<name>'`: the type comes from `typeNameOf`,
        // the name from the constant the instruction carries.
        const auto failNoMember = [&](const std::string& member) {
          const Encoder::Label label = addString(e, *plan.blobs, member);
          e.ldrUoff(9, kRegFileBase, recv);
          e.ldrUoff(10, kRegFileBase, recv + kSlotPayload);
          emitNoMemberFail(e, rt, 9, 10, label, false);
        };
        Encoder::Label isArray = e.newLabel();
        Encoder::Label isMap = e.newLabel();
        Encoder::Label isStr = e.newLabel();
        Encoder::Label isRange = e.newLabel();
        Encoder::Label isError = e.newLabel();
        Encoder::Label done = e.newLabel();
        Encoder::Label failIndex = e.newLabel();
        Encoder::Label failArrayType = e.newLabel();
        Encoder::Label failStrIndexType = e.newLabel();
        e.ldrUoff(9, kRegFileBase, recv);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagArray));
        e.bCond(Encoder::Eq, isArray);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagMap));
        e.bCond(Encoder::Eq, isMap);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
        e.bCond(Encoder::Eq, isStr);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagRange));
        e.bCond(Encoder::Eq, isRange);
        e.cmpImm(9, static_cast<std::uint32_t>(kTagError));
        e.bCond(Encoder::Eq, isError);
        e.b(failIndex);

        e.bind(isArray);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name != "length" && native::methods::has(native::methods::Owner::Array, name)) {
            emitMethodValueClosure(e, rt, "array." + name, static_cast<std::uint16_t>(kTagArray),
                                   static_cast<std::uint32_t>(ins.b),
                                   static_cast<std::uint32_t>(ins.a));
            e.strUoff(0, kRegFileBase, dest);
            e.strUoff(1, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else if (name != "length") {
            failNoMember(name);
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
          // A field wins, then a class method, then `length` -- the order the
          // VM's `memberGet` answers, so a method named `length` is not
          // shadowed by the field count.
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          const Encoder::Label nameLabel = addString(e, *plan.blobs, name);
          Encoder::Label store = e.newLabel();
          Encoder::Label noField = e.newLabel();
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.adrLong(1, nameLabel);
          e.bl(rt.mapGet);
          e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
          e.bCond(Encoder::Ne, store);
          if (planHasClasses(plan)) {
            // A field whose value is nil is still a field, and it shadows a
            // method of the same name; only an absent key reaches the table.
            e.ldrUoff(9, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotMapClassNameOffset));
            e.cbz(9, noField);
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adrLong(1, nameLabel);
            e.bl(rt.mapHas);
            e.cbz(0, noField);
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adrLong(1, nameLabel);
            e.bl(rt.mapGet);
            e.b(store);
            e.bind(noField);
          }
          if (name == "length") {
            e.ldrUoff(1, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(1, 1, static_cast<std::uint32_t>(kAotMapLengthOffset));
            e.movz(0, static_cast<std::uint16_t>(kTagInt));
          } else if (planHasClasses(plan)) {
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adrLong(1, nameLabel);
            e.bl(rt.bindMethod);
            if (native::methods::has(native::methods::Owner::Map, name)) {
              // The class's own method wins; a name its table does not hold is
              // the builtin method, read as a value.
              Encoder::Label bound = e.newLabel();
              e.cmpImm(0, static_cast<std::uint32_t>(kTagFunc));
              e.bCond(Encoder::Eq, bound);
              emitMethodValueClosure(e, rt, "map." + name, static_cast<std::uint16_t>(kTagMap),
                                     static_cast<std::uint32_t>(ins.b),
                                     static_cast<std::uint32_t>(ins.a));
              e.bind(bound);
            }
          } else if (native::methods::has(native::methods::Owner::Map, name)) {
            emitMethodValueClosure(e, rt, "map." + name, static_cast<std::uint16_t>(kTagMap),
                                   static_cast<std::uint32_t>(ins.b),
                                   static_cast<std::uint32_t>(ins.a));
          }
          e.bind(store);
          e.strUoff(0, kRegFileBase, dest);
          e.strUoff(1, kRegFileBase, dest + kSlotPayload);
          e.b(done);
        } else {
          e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.bl(rt.mapKey);
          e.movReg(1, 0);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.bl(rt.mapGet);
          if (planHasClasses(plan)) {
            // A string key may name a class method; any other key cannot.
            Encoder::Label store = e.newLabel();
            e.cmpImm(0, static_cast<std::uint32_t>(kTagNil));
            e.bCond(Encoder::Ne, store);
            e.ldrUoff(9, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
            e.cmpImm(9, static_cast<std::uint32_t>(kTagStr));
            e.bCond(Encoder::Ne, store);
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(1, kRegFileBase,
                      static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
            e.bl(rt.bindMethod);
            e.bind(store);
          }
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
          } else if (native::methods::has(native::methods::Owner::String, name)) {
            emitMethodValueClosure(e, rt, "string." + name, static_cast<std::uint16_t>(kTagStr),
                                   static_cast<std::uint32_t>(ins.b),
                                   static_cast<std::uint32_t>(ins.a));
            e.strUoff(0, kRegFileBase, dest);
            e.strUoff(1, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else {
            failNoMember(name);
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

        // An error answers `message` (its text) and `code` (its integer).
        e.bind(isError);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (name == "message") {
            e.ldrUoff(13, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotErrorMessageOffset));
            e.movz(16, static_cast<std::uint16_t>(kTagStr));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(13, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else if (name == "code") {
            e.ldrUoff(13, kRegFileBase, recv + kSlotPayload);
            e.ldrUoff(13, 13, static_cast<std::uint32_t>(kAotErrorCodeOffset));
            e.movz(16, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(13, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else {
            failNoMember(name);
          }
        } else {
          e.b(failIndex);
        }

        // A range answers `length`, and a method read as a value answers the
        // closure the VM's `bindMethod` builds over this receiver.
        e.bind(isRange);
        if (ins.c < 0) {
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          if (native::methods::has(native::methods::Owner::Range, name)) {
            emitMethodValueClosure(e, rt, "range." + name, static_cast<std::uint16_t>(kTagRange),
                                   static_cast<std::uint32_t>(ins.b),
                                   static_cast<std::uint32_t>(ins.a));
            e.strUoff(0, kRegFileBase, dest);
            e.strUoff(1, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          } else if (name != "length") {
            failNoMember(name);
          } else {
            e.ldrUoff(13, kRegFileBase, recv + kSlotPayload);
            emitRangeLength(e, 13, 13);
            e.movz(16, static_cast<std::uint16_t>(kTagInt));
            e.strUoff(16, kRegFileBase, dest);
            e.strUoff(13, kRegFileBase, dest + kSlotPayload);
            e.b(done);
          }
        } else {
          e.b(failIndex);
        }

        e.bind(failIndex);
        e.ldrUoff(9, kRegFileBase, recv);
        e.ldrUoff(10, kRegFileBase, recv + kSlotPayload);
        emitTypeQuoteFail(e, rt, rt.indexFail.label, 9, 10, false);
        e.bind(failArrayType);
        emitFailCall(e, rt.fail, rt.indexTypeFail);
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
        Encoder::Label failMember = e.newLabel();
        Encoder::Label haveKeyValue = e.newLabel();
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
          // `length` is an ordinary key on a map (`m.length = 2` stores it and a
          // later `m.length` reads it back), so it takes the same path.
          const std::string& name = proto.constants[static_cast<std::size_t>(-ins.c - 1)].asStr();
          {
            const Encoder::Label nameLabel = addString(e, *plan.blobs, name);
            if (planHasClasses(plan)) {
              // A class instance has a fixed field set: a name the entries and
              // the class's method table both lack is the VM's
              // `class 'X' has no field 'y'`, not a new field. The test is
              // presence, not the value: a field that holds nil is a field.
              Encoder::Label store = e.newLabel();
              Encoder::Label plainMap = e.newLabel();
              Encoder::Label fail = e.newLabel();
              e.ldrUoff(9, kRegFileBase, recv + kSlotPayload);
              e.ldrUoff(9, 9, static_cast<std::uint32_t>(kAotMapClassNameOffset));
              e.cbz(9, plainMap);
              e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
              e.adrLong(1, nameLabel);
              e.bl(rt.mapHas);
              e.cbnz(0, store);
              e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
              e.ldrUoff(0, 0, static_cast<std::uint32_t>(kAotMapMethodsOffset));
              e.cbz(0, fail);
              e.adrLong(1, nameLabel);
              e.bl(rt.mapHas);
              e.cbnz(0, store);
              e.bind(fail);
              e.ldrUoff(19, kRegFileBase, recv + kSlotPayload);
              e.ldrUoff(19, 19, static_cast<std::uint32_t>(kAotMapClassNameOffset));
              e.adrLong(20, nameLabel);
              emitClassFieldFail(e, rt, 19, 20);
              e.bind(plainMap);
              e.bind(store);
            }
            e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
            e.adrLong(1, nameLabel);
            e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
            e.ldrUoff(3, kRegFileBase,
                      static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
            e.movz(4, static_cast<std::uint16_t>(kTagStr));
            e.adrLong(5, nameLabel);
            e.bl(rt.mapSet);
            e.b(done);
          }
        } else {
          e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.bl(rt.mapKey);
          e.movReg(1, 0);
          e.ldrUoff(0, kRegFileBase, recv + kSlotPayload);
          e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a));
          e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.a + kSlotPayload));
          // A literal key is exposed as its string form, so `m[1]` iterates as
          // a `"1"` entry; a string key keeps its own text, escape and all.
          e.ldrUoff(4, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
          e.ldrUoff(5, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
          e.cmpImm(4, static_cast<std::uint32_t>(kTagStr));
          e.bCond(Encoder::Eq, haveKeyValue);
          e.movz(4, static_cast<std::uint16_t>(kTagStr));
          e.movReg(5, 1);
          e.bind(haveKeyValue);
          e.bl(rt.mapSet);
          e.b(done);
        }

        e.bind(failIndex);
        e.ldrUoff(9, kRegFileBase, recv);
        e.ldrUoff(10, kRegFileBase, recv + kSlotPayload);
        // A constant name is a field write, a dynamic one an index write, and
        // the VM words the two differently.
        emitTypeQuoteFail(e, rt, ins.c < 0 ? rt.setFieldFail.label : rt.assignIndexFail.label, 9,
                          10, false);
        e.bind(failArrayType);
        emitFailCall(e, rt.fail, rt.indexTypeFail);
        e.bind(failMember);
        e.ldrUoff(9, kRegFileBase, recv);
        e.ldrUoff(10, kRegFileBase, recv + kSlotPayload);
        emitTypeQuoteFail(e, rt, rt.setFieldFail.label, 9, 10, false);
        e.bind(done);
        break;
      }
      case OpCode::IN: {
        // R[a] = R[b] in R[c]: the needle in R[b], the haystack in R[c].
        const Runtime& rt = requireRuntime();
        e.ldrUoff(0, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b));
        e.ldrUoff(1, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.b + kSlotPayload));
        e.ldrUoff(2, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c));
        e.ldrUoff(3, kRegFileBase, static_cast<std::uint32_t>(kSlotSize * ins.c + kSlotPayload));
        e.bl(rt.contains);
        emitStore(e, ins.a, 0, 1);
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
        Encoder::Label iterRange = e.newLabel();
        Encoder::Label mapFirst = e.newLabel();
        Encoder::Label arrFirst = e.newLabel();
        Encoder::Label arrHaveCursor = e.newLabel();
        Encoder::Label mapHaveCursor = e.newLabel();
        Encoder::Label mapDone = e.newLabel();
        Encoder::Label strFirst = e.newLabel();
        Encoder::Label strHaveCursor = e.newLabel();
        Encoder::Label strDone = e.newLabel();
        Encoder::Label rangeFirst = e.newLabel();
        Encoder::Label rangeHaveCursor = e.newLabel();
        Encoder::Label rangeAsc = e.newLabel();
        Encoder::Label rangeAscIncl = e.newLabel();
        Encoder::Label rangeDescIncl = e.newLabel();
        Encoder::Label rangeEmit = e.newLabel();
        Encoder::Label rangeStepDesc = e.newLabel();
        Encoder::Label rangeStoreCursor = e.newLabel();
        Encoder::Label rangeAscLast = e.newLabel();
        Encoder::Label rangeAscCmp = e.newLabel();
        Encoder::Label rangeDescLast = e.newLabel();
        Encoder::Label rangeDescCmp = e.newLabel();
        Encoder::Label rangeExhausted = e.newLabel();
        Encoder::Label rangeStored = e.newLabel();
        Encoder::Label iterDone = e.newLabel();
        Encoder::Label iterEnd = e.newLabel();
        Encoder::Label failIter = e.newLabel();
        Encoder::Label failKeyValue = e.newLabel();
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
        e.cmpImm(9, static_cast<std::uint32_t>(kTagRange));
        e.bCond(Encoder::Eq, iterRange);
        e.b(failIter);

        e.bind(iterArray);
        if (ins.d >= 0) e.b(failKeyValue);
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
        e.ldrUoff(17, 16, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
        e.strUoff(17, kRegFileBase, item);
        e.ldrUoff(17, 16, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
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
        if (ins.d >= 0) e.b(failKeyValue);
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

        // A range walks from its start to its end, stepping +1 when ascending
        // and -1 when descending; the exclusive form stops before the end and
        // the inclusive one stops after it, exactly as the VM and the x86-64
        // runtime do. The cursor is the current value, so the first turn uses
        // the start and every later turn the previous value's step.
        e.bind(iterRange);
        if (ins.d >= 0) e.b(failKeyValue);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);  // AotRange*
        e.ldrUoff(11, kRegFileBase, cursor);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagNil));
        e.bCond(Encoder::Eq, rangeFirst);
        // The turn after the last value carries a `Bool` cursor (see the step
        // below) and ends the loop here: stepping past `INT64_MAX` wraps to
        // `INT64_MIN`, which an inclusive range contains again.
        e.cmpImm(11, static_cast<std::uint32_t>(kTagBool));
        e.bCond(Encoder::Eq, iterDone);
        e.cmpImm(11, static_cast<std::uint32_t>(kTagInt));
        e.bCond(Encoder::Ne, failCursor);
        e.ldrUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.b(rangeHaveCursor);
        e.bind(rangeFirst);
        e.ldrUoff(12, 10, static_cast<std::uint32_t>(kAotRangeStartOffset));
        e.bind(rangeHaveCursor);
        e.ldrUoff(13, 10, static_cast<std::uint32_t>(kAotRangeStartOffset));
        e.ldrUoff(14, 10, static_cast<std::uint32_t>(kAotRangeEndOffset));
        e.cmpReg(13, 14);
        e.bCond(Encoder::Le, rangeAsc);
        e.ldrUoff(15, 10, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
        e.cbnz(15, rangeDescIncl);
        e.cmpReg(12, 14);
        e.bCond(Encoder::Le, iterDone);  // exclusive: the value must stay > end
        e.b(rangeEmit);
        e.bind(rangeDescIncl);
        e.cmpReg(12, 14);
        e.bCond(Encoder::Lt, iterDone);  // inclusive: the value must stay >= end
        e.b(rangeEmit);
        e.bind(rangeAsc);
        e.ldrUoff(15, 10, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
        e.cbnz(15, rangeAscIncl);
        e.cmpReg(12, 14);
        e.bCond(Encoder::Ge, iterDone);  // exclusive: the value must stay < end
        e.b(rangeEmit);
        e.bind(rangeAscIncl);
        e.cmpReg(12, 14);
        e.bCond(Encoder::Gt, iterDone);  // inclusive: the value must stay <= end
        e.bind(rangeEmit);
        e.movz(16, static_cast<std::uint16_t>(kTagInt));
        e.strUoff(16, kRegFileBase, item);
        e.strUoff(12, kRegFileBase, item + kSlotPayload);
        // The last value the loop visits: `end` when the range is inclusive and
        // `end - step` when it is exclusive. The turn that visits it yields its
        // item and leaves a `Bool` cursor, so the turn after it stops instead
        // of computing `INT64_MAX + 1` (which wraps to `INT64_MIN` and is back
        // inside an inclusive range). Register 16 is the tag scratch and is
        // rewritten below.
        e.cmpReg(13, 14);
        e.bCond(Encoder::Gt, rangeStepDesc);
        e.ldrUoff(15, 10, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
        e.cbnz(15, rangeAscLast);
        e.subImm(16, 14, 1);
        e.b(rangeAscCmp);
        e.bind(rangeAscLast);
        e.movReg(16, 14);
        e.bind(rangeAscCmp);
        e.cmpReg(12, 16);
        e.bCond(Encoder::Eq, rangeExhausted);
        e.addImm(12, 12, 1);
        e.b(rangeStoreCursor);
        e.bind(rangeStepDesc);
        e.ldrUoff(15, 10, static_cast<std::uint32_t>(kAotRangeInclusiveOffset));
        e.cbnz(15, rangeDescLast);
        e.addImm(16, 14, 1);
        e.b(rangeDescCmp);
        e.bind(rangeDescLast);
        e.movReg(16, 14);
        e.bind(rangeDescCmp);
        e.cmpReg(12, 16);
        e.bCond(Encoder::Eq, rangeExhausted);
        e.subImm(12, 12, 1);
        e.bind(rangeStoreCursor);
        e.strUoff(12, kRegFileBase, cursor + kSlotPayload);
        e.movz(16, static_cast<std::uint16_t>(kTagInt));
        e.strUoff(16, kRegFileBase, cursor);
        e.b(rangeStored);
        e.bind(rangeExhausted);
        e.movz(16, static_cast<std::uint16_t>(kTagBool));
        e.strUoff(16, kRegFileBase, cursor);
        e.movz(16, 1);  // the payload is never read, keep it non-zero
        e.strUoff(16, kRegFileBase, cursor + kSlotPayload);
        e.bind(rangeStored);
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
        // A key/value pair is a map's shape; the hosted engine rejects an
        // array, a string or a range by name instead of answering nil.
        if (ins.d >= 0) {
          e.bind(failKeyValue);
          e.ldrUoff(9, kRegFileBase, iterable);
          e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
          emitTypeFail(e, rt, 9, 10, rt.keyValuePrefix);
        }
        e.bind(failIter);
        e.ldrUoff(9, kRegFileBase, iterable);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
        emitTypeQuoteFail(e, rt, rt.iterateFail.label, 9, 10, false);
        e.bind(failCursor);
        e.ldrUoff(9, kRegFileBase, iterable);
        e.ldrUoff(10, kRegFileBase, iterable + kSlotPayload);
        emitTypeQuoteFail(e, rt, rt.iterateFail.label, 9, 10, false);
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
  e.strUoff(19, 21, static_cast<std::uint32_t>(kAotPtrSourceOffset));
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
  e.strUoff(9, 0, static_cast<std::uint32_t>(kAotPtrSourceOffset));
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
  emitArityFailCall(e, rt.arityFail, thunk.arity, false);
  e.bind(failType);
  emitFailCall(e, rt.fail, rt.msgExternType, false);
  return out;
}

// ---------------------------------------------------------------------------
// Container rendering (`print`/`str` of an array or a map)
// ---------------------------------------------------------------------------

// The static text the renderer brackets a value with. Every one of these is an
// `AotString` blob, because `oskel_repr` answers a string rather than a
// `(pointer, length)` pair.
struct ReprTexts {
  Encoder::Label open;        // "["
  Encoder::Label close;       // "]"
  Encoder::Label mapOpen;     // "{"
  Encoder::Label mapClose;    // "}"
  Encoder::Label mapNamedOpen;   // " { "
  Encoder::Label mapNamedEmpty;  // " {}"
  Encoder::Label mapNamedClose;  // " }"
  Encoder::Label separator;   // ", "
  Encoder::Label colon;       // ": "
  Encoder::Label ellipsis;    // "..."
  Encoder::Label ptr;         // "<ptr>"
  Encoder::Label trueText;    // "true"
  Encoder::Label falseText;   // "false"
  Encoder::Label nilText;     // "nil"
  Encoder::Label fnText;      // "<fn>"
  Encoder::Label errorOpen;   // "error("
  Encoder::Label errorClose;  // ")"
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

// `x ** y`: an int base with a non-negative int exponent is the VM's wrapping
// integer power; every other numeric pair goes through libSystem's `pow`, and
// the answer keeps the wider operand's type (`int ** -1` is a double, because
// `numericRank` ranks an int below a double).
std::size_t emitPow(Encoder& e, const Runtime& rt) {
  Encoder::Label numeric = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label multiply = e.newLabel();
  Encoder::Label square = e.newLabel();
  Encoder::Label one = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label bad = e.newLabel();
  Encoder::Label floatResult = e.newLabel();
  Encoder::Label doubleResult = e.newLabel();
  Encoder::Label callPow = e.newLabel();
  Encoder::Label setFloat = e.newLabel();
  e.bind(rt.powOp);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, numeric);
  e.cbz(3, one);
  // A negative exponent leaves the integer domain.
  e.lsrImm(9, 3, 63);
  e.cbnz(9, numeric);
  e.movz(19, 1);    // result
  e.movReg(20, 1);  // factor
  e.movReg(21, 3);  // exponent
  e.bind(loop);
  e.cbz(21, done);
  e.lslImm(9, 21, 63);
  e.cbnz(9, multiply);
  e.b(square);
  e.bind(multiply);
  e.mul(19, 19, 20);
  e.bind(square);
  e.mul(20, 20, 20);
  e.lsrImm(21, 21, 1);
  e.b(loop);
  e.bind(done);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 19);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(one);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movz(1, 1);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(numeric);
  emitRequireNumber(e, 0, bad);
  emitRequireNumber(e, 2, bad);
  // x19 = 1 when the answer is a Float, 0 when it is a Double.
  e.movz(19, 0);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, callPow);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, callPow);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, setFloat);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Ne, callPow);
  e.bind(setFloat);
  e.movz(19, 1);
  e.bind(callPow);
  emitNumberToDouble(e, 0, 0, 1);
  emitNumberToDouble(e, 1, 2, 3);
  const std::size_t powCall = e.blExternal();
  e.cbnz(19, floatResult);
  e.b(doubleResult);
  e.bind(floatResult);
  e.fcvtToSingle(0, 0);
  e.fcvtToDouble(0, 0);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagFloat));
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(doubleResult);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(bad);
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &rt.symStarStar, false);
  return powCall;
}

// The integer-only bitwise operators. A pair that is not `int`/`int` reports
// the VM's sentence, so `pcall` sees the same text on both engines.
void emitIntBinary(Encoder& e, Encoder::Label label, const Runtime& rt, const Message& op,
                   void (*intOp)(Encoder&)) {
  Encoder::Label bad = e.newLabel();
  e.bind(label);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, bad);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, bad);
  intOp(e);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(bad);
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &op, false);
}

// `<<` and `>>`: int operands, and a count outside 0..63 is the VM's own
// message rather than the operand-type one.
void emitShift(Encoder& e, Encoder::Label label, const Runtime& rt, const Message& op,
               void (*shiftOp)(Encoder&)) {
  Encoder::Label bad = e.newLabel();
  Encoder::Label range = e.newLabel();
  Encoder::Label negative = e.newLabel();
  e.bind(label);
  e.cmpImm(0, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, bad);
  e.cmpImm(2, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, bad);
  e.movz(9, 63);
  e.cmpReg(3, 9);
  e.bCond(Encoder::Gt, range);
  e.lsrImm(9, 3, 63);
  e.cbnz(9, negative);
  shiftOp(e);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.ret();
  e.bind(negative);
  e.bind(range);
  emitFailCall(e, rt.fail, rt.shiftRange);
  e.bind(bad);
  emitTypePairFail(e, rt, rt.opFailPrefix, rt.opFailAnd, &rt.opFailMid, &op, false);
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
  e.adrLong(24, hexDigits);
  // The table is an AotString: the digits start past its length word.
  e.addImm(24, 24, static_cast<std::uint32_t>(kAotStringDataOffset));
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
  Encoder::Label isRange = e.newLabel();
  Encoder::Label isError = e.newLabel();
  Encoder::Label errorNoCode = e.newLabel();
  Encoder::Label arrayLoop = e.newLabel();
  Encoder::Label arrayFirst = e.newLabel();
  Encoder::Label arrayJoin = e.newLabel();
  Encoder::Label mapLoop = e.newLabel();
  Encoder::Label mapFirst = e.newLabel();
  Encoder::Label mapJoin = e.newLabel();
  Encoder::Label mapPlainOpen = e.newLabel();
  Encoder::Label mapEmptyInstance = e.newLabel();
  Encoder::Label mapLoopInit = e.newLabel();
  Encoder::Label mapPlainClose = e.newLabel();
  Encoder::Label mapCloseIt = e.newLabel();
  Encoder::Label mapFinish = e.newLabel();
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
  e.cmpImm(19, static_cast<std::uint32_t>(kTagRange));
  e.bCond(Encoder::Eq, isRange);
  e.cmpImm(19, static_cast<std::uint32_t>(kTagError));
  e.bCond(Encoder::Eq, isError);
  e.b(bad);

  e.bind(depthLimit);
  e.adrLong(0, texts.ellipsis);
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
  e.adrLong(0, texts.trueText);
  e.b(done);
  e.bind(boolFalse);
  e.adrLong(0, texts.falseText);
  e.b(done);

  e.bind(isNil);
  e.adrLong(0, texts.nilText);
  e.b(done);

  // An error renders `error("message")`: the opening text, the quoted message
  // and the closing parenthesis, joined with the shared `concat`.
  e.bind(isError);
  e.ldrUoff(0, 20, static_cast<std::uint32_t>(kAotErrorMessageOffset));
  e.bl(rt.quoteStr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, texts.errorOpen);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(22, 1);  // the accumulator
  // A non-zero code is the second argument the VM renders.
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.cbz(9, errorNoCode);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, texts.separator);
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.ldrUoff(0, 20, static_cast<std::uint32_t>(kAotErrorCodeOffset));
  e.bl(rt.intStr);
  e.movReg(3, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(22, 1);
  e.bind(errorNoCode);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movReg(1, 22);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(3, texts.errorClose);
  e.bl(rt.concat);
  e.movReg(0, 1);
  e.b(done);

  // A range is not a container: `repr` and `print` share the `1..3` form.
  e.bind(isRange);
  e.movReg(0, 20);
  e.bl(rt.rangeStr);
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
  e.adrLong(0, texts.fnText);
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
  e.adrLong(0, texts.ptr);
  e.b(done);

  // An array renders `[a, b]`: each item recurses one level deeper into one
  // `AotStringBuilder`, so a large array is linear rather than quadratic.
  e.bind(isArray);
  e.bl(rt.sbNew);
  e.movReg(22, 0);  // builder
  e.movReg(0, 22);
  e.adrLong(1, texts.open);
  e.bl(rt.sbAppend);
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotArrayItemsOffset));
  e.ldrUoff(24, 20, static_cast<std::uint32_t>(kAotArrayLengthOffset));
  e.movz(25, 0);
  e.bind(arrayLoop);
  e.cmpReg(25, 24);
  e.bCond(Encoder::Ge, arrayJoin);
  e.cbz(25, arrayFirst);
  e.movReg(0, 22);
  e.adrLong(1, texts.separator);
  e.bl(rt.sbAppend);
  e.bind(arrayFirst);
  e.lslImm(9, 25, 4);
  e.addReg(9, 23, 9);
  e.ldrUoff(0, 9, 0);
  e.ldrUoff(1, 9, 8);
  e.addImm(2, 21, 1);
  e.bl(rt.repr);
  e.movReg(1, 0);
  e.movReg(0, 22);
  e.bl(rt.sbAppend);
  e.addImm(25, 25, 1);
  e.b(arrayLoop);
  e.bind(arrayJoin);
  e.movReg(0, 22);
  e.adrLong(1, texts.close);
  e.bl(rt.sbAppend);
  e.movReg(0, 22);
  e.bl(rt.sbFinish);
  e.b(done);

  // A map renders `{k: v}` over the entries in insertion order, with the key the
  // program wrote rather than the canonical form a lookup uses. A class instance
  // puts its name in front -- `Point { "x": 1 }`, and `Point {}` when it has no
  // field -- which is the VM's own wording. The builder makes a large map
  // linear; the entry is recomputed from the index after each render because
  // the recursive `repr` may itself be a map and clobber a scratch register it
  // does not save.
  e.bind(isMap);
  e.bl(rt.sbNew);
  e.movReg(22, 0);  // builder
  e.ldrUoff(23, 20, static_cast<std::uint32_t>(kAotMapEntriesOffset));
  e.ldrUoff(24, 20, static_cast<std::uint32_t>(kAotMapLengthOffset));
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotMapClassNameOffset));
  e.cbz(9, mapPlainOpen);
  e.movReg(0, 22);
  e.movReg(1, 9);
  e.bl(rt.sbAppend);
  e.movReg(0, 22);
  e.cbz(24, mapEmptyInstance);
  e.adrLong(1, texts.mapNamedOpen);
  e.bl(rt.sbAppend);
  e.b(mapLoopInit);
  e.bind(mapEmptyInstance);
  e.adrLong(1, texts.mapNamedEmpty);
  e.bl(rt.sbAppend);
  e.b(mapFinish);
  e.bind(mapPlainOpen);
  e.movReg(0, 22);
  e.adrLong(1, texts.mapOpen);
  e.bl(rt.sbAppend);
  e.bind(mapLoopInit);
  e.movImm64(26, kAotMapEntrySize);
  e.movz(25, 0);
  e.bind(mapLoop);
  e.cmpReg(25, 24);
  e.bCond(Encoder::Ge, mapJoin);
  e.cbz(25, mapFirst);
  e.movReg(0, 22);
  e.adrLong(1, texts.separator);
  e.bl(rt.sbAppend);
  e.bind(mapFirst);
  e.mul(9, 25, 26);
  e.addReg(9, 23, 9);
  // The key is the value the program wrote, rendered the way `repr` renders
  // it: a string key quoted, every other key in its display form.
  e.ldrUoff(0, 9, static_cast<std::uint32_t>(kAotMapEntryKeyTagOffset));
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotMapEntryKeyPayloadOffset));
  e.addImm(2, 21, 1);  // the key recurses like the value, so the depth cap holds
  e.bl(rt.repr);
  e.movReg(1, 0);
  e.movReg(0, 22);
  e.bl(rt.sbAppend);
  e.movReg(0, 22);
  e.adrLong(1, texts.colon);
  e.bl(rt.sbAppend);
  e.mul(9, 25, 26);
  e.addReg(9, 23, 9);
  e.ldrUoff(0, 9, static_cast<std::uint32_t>(kAotMapEntryValueOffset));
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(kAotMapEntryValuePayloadOffset));
  e.addImm(2, 21, 1);
  e.bl(rt.repr);
  e.movReg(1, 0);
  e.movReg(0, 22);
  e.bl(rt.sbAppend);
  e.addImm(25, 25, 1);
  e.b(mapLoop);
  e.bind(mapJoin);
  e.movReg(0, 22);
  e.ldrUoff(9, 20, static_cast<std::uint32_t>(kAotMapClassNameOffset));
  e.cbz(9, mapPlainClose);
  e.cbz(24, mapFinish);  // a named instance with no field is already closed
  e.adrLong(1, texts.mapNamedClose);
  e.b(mapCloseIt);
  e.bind(mapPlainClose);
  e.adrLong(1, texts.mapClose);
  e.bind(mapCloseIt);
  e.bl(rt.sbAppend);
  e.bind(mapFinish);
  e.movReg(0, 22);
  e.bl(rt.sbFinish);

  e.bind(done);
  e.addImm(31, 31, 64);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();

  e.bind(bad);
  emitFailCall(e, rt.fail, rt.printBad, false);
  return 0;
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
  // An `extern "C"` declaration is a global the body reads with GETGLOBAL, so
  // it needs a slot before `collectExternThunks` can seed its thunk.
  for (const ExternSymbol& symbol : proto.externs) slotFor(symbol.name);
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
    else if (name == "$range")
      plan.rangeSlot = slotFor("$range");
    else if (name == "range")
      plan.rangeFnSlot = slotFor("range");
    else if (name == "error")
      plan.errorSlot = slotFor("error");
    else if (name == "isError")
      plan.isErrorSlot = slotFor("isError");
    else if (name == "$isError")
      plan.dollarIsErrorSlot = slotFor("$isError");
    else if (name == "$nonNull")
      plan.nonNullSlot = slotFor("$nonNull");
    else if (name == "assert")
      plan.assertSlot = slotFor("assert");
    else if (name == "assertEq")
      plan.assertEqSlot = slotFor("assertEq");
    else if (name == "panic")
      plan.panicSlot = slotFor("panic");
    else if (name == "pcall")
      plan.pcallSlot = slotFor("pcall");
    else if (name == "repr")
      plan.reprSlot = slotFor("repr");
    else if (name == "args")
      plan.argsSlot = slotFor("args");
    else if (name == "time")
      plan.timeSlot = slotFor("time");
    else if (name == "platform")
      plan.platformSlot = slotFor("platform");
    else if (name == "arch")
      plan.archSlot = slotFor("arch");
    else if (name == "memSize")
      plan.memSizeSlot = slotFor("memSize");
    else if (name == "clock")
      plan.clockSlot = slotFor("clock");
    else if (name == "input")
      plan.inputSlot = slotFor("input");
    else if (name == "exit")
      plan.exitSlot = slotFor("exit");
    else if (name == "write")
      plan.writeSlot = slotFor("write");
    else if (name == "eprint")
      plan.eprintSlot = slotFor("eprint");
    else if (name == "random")
      plan.randomSlot = slotFor("random");
    else if (name == "seed")
      plan.seedSlot = slotFor("seed");
    else if (name == "randomBytes")
      plan.randomBytesSlot = slotFor("randomBytes");
    else if (name == "cErrno")
      plan.cErrnoSlot = slotFor("cErrno");
    else if (name == "cSetErrno")
      plan.cSetErrnoSlot = slotFor("cSetErrno");
    else if (name == "doubleBits")
      plan.doubleBitsSlot = slotFor("doubleBits");
    else if (name == "bitsDouble")
      plan.bitsDoubleSlot = slotFor("bitsDouble");
    else if (name == "floatBits")
      plan.floatBitsSlot = slotFor("floatBits");
    else if (name == "bitsFloat")
      plan.bitsFloatSlot = slotFor("bitsFloat");
    else if (name == "cstring")
      plan.cstringSlot = slotFor("cstring");
    else if (name == "buffer")
      plan.bufferSlot = slotFor("buffer");
    else if (name == "bufferPtrAt")
      plan.bufferPtrAtSlot = slotFor("bufferPtrAt");
    else if (name == "cstr")
      plan.cstrSlot = slotFor("cstr");
    else if (name == "cstrSource")
      plan.cstrSourceSlot = slotFor("cstrSource");
    else if (name == "byteLen")
      plan.byteLenSlot = slotFor("byteLen");
    else if (name == "loadByte")
      plan.loadByteSlot = slotFor("loadByte");
    else if (name == "storeByte")
      plan.storeByteSlot = slotFor("storeByte");
    else if (name == "intToPtr")
      plan.intToPtrSlot = slotFor("intToPtr");
    else if (name == "ptrToInt")
      plan.ptrToIntSlot = slotFor("ptrToInt");
    else if (name == "free")
      plan.freeSlot = slotFor("free");
    else if (name == "arenaMark")
      plan.arenaMarkSlot = slotFor("arenaMark");
    else if (name == "arenaRelease")
      plan.arenaReleaseSlot = slotFor("arenaRelease");
    else if (name == "$setClass")
      plan.setClassSlot = slotFor("$setClass");

    else if (name == "int")
      plan.intSlot = slotFor("int");
    else if (name == "float")
      plan.floatSlot = slotFor("float");
    else if (name == "bool")
      plan.boolSlot = slotFor("bool");
    else if (name == "pow")
      plan.powSlot = slotFor("pow");
    else if (name == "double")
      plan.doubleSlot = slotFor("double");
    else
      for (std::size_t i = 0; i < kMathNameCount; ++i) {
        if (name == kMathNames[i]) plan.mathSlots[i] = slotFor(name);
      }
  }
  for (const auto& child : proto.children) collectGlobalsWalk(*child, plan);
}

void checkGlobalsWalk(const Bytecode& proto, const GlobalPlan& plan) {
  for (const Instruction& ins : proto.code) {
    if (ins.op != OpCode::GETGLOBAL) continue;
    const std::string& name = nameOf(proto, ins.b);
    if (plan.slot.find(name) != plan.slot.end()) continue;
    // A name the builtin catalogue declares is a builtin the language defines,
    // so its absence from the plan is a gap in this backend -- never the
    // "undefined variable" that a typo produces, which is why the two are
    // separate messages. `tests/check_builtin_catalogue.cmake` reads this
    // backend's plan and fails when a catalogued name lands in neither place.
    if (native::builtins::find(name) != nullptr) {
      throw LoweringError("arm64: " + name + "() is a builtin this backend does not lower yet");
    }
    throw LoweringError("arm64: undefined variable '" + name + "'");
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

// --- `std.math` (PHASE 10.3f.4) -------------------------------------------------

// `fail(prefix + <text> + tail)`: a conversion error that quotes the text it
// could not convert. `emitTypeFail` is the same shape with a type name where
// `textReg` is.
void emitFailQuotedText(Encoder& e, const Runtime& rt, const Message& prefix, int textReg,
                        const Message& tail) {
  e.adrLong(1, prefix.label);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.movReg(3, textReg);
  e.bl(rt.concat);
  e.adrLong(3, tail.label);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.concat);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(2, 0);  // no globals base: the caller may have used x22 as scratch
  e.b(rt.fail);
}

// Compares `lenReg` bytes at `ptrReg` against the text of the string blob
// `blob`: `match` when they are equal, `mismatch` otherwise.
void emitCompareTextBlob(Encoder& e, int ptrReg, int lenReg, Encoder::Label blob,
                         Encoder::Label mismatch, Encoder::Label match) {
  Encoder::Label loop = e.newLabel();
  e.adrLong(10, blob);
  e.ldrUoff(9, 10, 0);
  e.cmpReg(lenReg, 9);
  e.bCond(Encoder::Ne, mismatch);
  e.addImm(10, 10, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(11, 0);
  e.bind(loop);
  e.cmpReg(11, lenReg);
  e.bCond(Encoder::Ge, match);
  e.addReg(12, ptrReg, 11);
  e.ldrb(13, 12, 0);
  e.addReg(12, 10, 11);
  e.ldrb(14, 12, 0);
  e.cmpReg(13, 14);
  e.bCond(Encoder::Ne, mismatch);
  e.addImm(11, 11, 1);
  e.b(loop);
}

// `sqrt`, `floor`, `ceil`, `round`, `log`, `exp`, `sin`, `cos` and `tan`: one
// numeric argument and one result. `floor`/`ceil`/`round` answer an `int`
// unchanged, exactly as the VM does. `sqrt` rejects a negative and `log` a
// non-positive argument with the VM's sentence.
//
// The range check reads `fcmp` against zero, whose unordered (NaN) case sets V.
// `b.vs` skips the check first, because `b.mi` and `b.le` are both true for an
// unordered result while the VM's `<` and `<=` are false there.
void emitMathBuiltin(Encoder& e, const Runtime& rt, MathBuiltin& entry) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failRange = e.newLabel();
  Encoder::Label keepInt = e.newLabel();
  Encoder::Label compute = e.newLabel();
  Encoder::Label finish = e.newLabel();
  e.bind(entry.body);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);  // tag
  e.ldrUoff(21, 19, 8);  // payload
  emitRequireNumber(e, 20, failType);
  if (entry.shape == MathShape::Floor || entry.shape == MathShape::Ceil ||
      entry.shape == MathShape::Round) {
    e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
    e.bCond(Encoder::Eq, keepInt);
  }
  emitNumberToDouble(e, 0, 20, 21);
  if (entry.shape == MathShape::Sqrt || entry.shape == MathShape::Log) {
    e.fcmpZero(0);
    e.bCond(Encoder::Vs, compute);
    e.bCond(entry.shape == MathShape::Sqrt ? Encoder::Mi : Encoder::Le, failRange);
  }
  e.bind(compute);
  switch (entry.shape) {
    case MathShape::Sqrt:
      e.fsqrt(0, 0);
      break;
    case MathShape::Floor:
      e.frintm(0, 0);
      break;
    case MathShape::Ceil:
      e.frintp(0, 0);
      break;
    case MathShape::Round:
      e.frinta(0, 0);
      break;
    default:
      entry.call = e.blExternal();
      break;
  }
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.b(finish);

  e.bind(keepInt);
  e.movReg(0, 20);
  e.movReg(1, 21);

  e.bind(finish);
  emitBuiltinEpilogue(e);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, entry.arity);

  e.bind(failRange);
  emitFailCall(e, rt.fail, entry.shape == MathShape::Sqrt ? rt.sqrtNegative : rt.logNonPositive);

  e.bind(failType);
  emitTypeFail(e, rt, 20, 21, entry.typePrefix);
}

// `pow(base, exponent)`: two numeric arguments and one libSystem call.
std::size_t emitMathPow(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failTypeBase = e.newLabel();
  Encoder::Label failTypeExponent = e.newLabel();
  e.bind(rt.powBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 2);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);
  e.ldrUoff(21, 19, 8);
  e.ldrUoff(22, 19, static_cast<std::uint32_t>(kSlotSize));
  e.ldrUoff(23, 19, static_cast<std::uint32_t>(kSlotSize + kSlotPayload));
  emitRequireNumber(e, 20, failTypeBase);
  emitRequireNumber(e, 22, failTypeExponent);
  emitNumberToDouble(e, 0, 20, 21);
  emitNumberToDouble(e, 1, 22, 23);
  const std::size_t call = e.blExternal();
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  emitBuiltinEpilogue(e);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.powArity, false);

  e.bind(failTypeBase);
  emitTypeFail(e, rt, 20, 21, rt.powTypePrefix);

  e.bind(failTypeExponent);
  emitTypeFail(e, rt, 22, 23, rt.powTypePrefix);
  return call;
}

// `panic(msg)`: the message is the value's `str()` text, which is the surface
// this backend already renders, and `panic()` alone reports the word the VM
// does. A value `str()` cannot render fails with its own dedicated message
// instead of printing something wrong.
void emitPanicBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label noArg = e.newLabel();
  e.bind(rt.panicBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cbz(1, noArg);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.movReg(0, 19);
  e.movz(1, 1);
  e.movz(2, 0);
  e.movz(3, 0);
  e.bl(rt.toStr);
  e.movReg(9, 1);
  e.ldrUoff(1, 9, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(0, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  emitFrameBase(e, 2);
  e.b(rt.fail);

  e.bind(noArg);
  emitFailCall(e, rt.fail, rt.panicWord);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.panicArity);
}

// `double(x)`: the conversion `std/math.oskl` needs for its `INFINITY`/`NAN`
// constants and for `double(digits)`.
//
// The VM answers an Int, Float or Double as it is, a Bool as 0.0/1.0, and a
// string through `strtod` on the trimmed text: the whole text must parse, and
// only `inf`/`infinity`/`nan` (any case, optional sign) may name a non-finite
// value. Every other type is `cannot convert '<type>' to double`.
//
// The trimmed copy is lowercased into a stack buffer sized from the text
// itself, so `strtod` sees a NUL-terminated block (an `AotString` is not) and
// the spelling check has one canonical form to compare. The buffer is
// `align16(n + 1)` bytes for the text and 16 more for the end pointer; both are
// released before every exit, including the failure paths.
std::size_t emitDoubleBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label failEmpty = e.newLabel();
  Encoder::Label strPath = e.newLabel();
  Encoder::Label asNumber = e.newLabel();
  Encoder::Label leadLoop = e.newLabel();
  Encoder::Label leadNext = e.newLabel();
  Encoder::Label trailInit = e.newLabel();
  Encoder::Label trailLoop = e.newLabel();
  Encoder::Label trailNext = e.newLabel();
  Encoder::Label haveText = e.newLabel();
  Encoder::Label copyLoop = e.newLabel();
  Encoder::Label copyStore = e.newLabel();
  Encoder::Label copyDone = e.newLabel();
  Encoder::Label restoreValue = e.newLabel();
  Encoder::Label badText = e.newLabel();
  Encoder::Label nonFinite = e.newLabel();
  Encoder::Label signSkip = e.newLabel();
  Encoder::Label signDone = e.newLabel();
  Encoder::Label tryInfinity = e.newLabel();
  Encoder::Label tryNan = e.newLabel();
  Encoder::Label bits = e.newLabel();
  Encoder::Label finish = e.newLabel();

  // The stack the string path took back: the size is recomputed from the
  // trimmed length, which stays in x26 across the `strtod` call.
  const auto release = [&]() {
    e.addImm(9, 26, 1);
    e.addImm(9, 9, 15);
    e.lsrImm(9, 9, 4);
    e.lslImm(9, 9, 4);
    e.addImm(9, 9, 16);  // the end-pointer slot the text block is followed by
    e.addSpReg(9);
  };

  e.bind(rt.doubleBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.cmpImm(1, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(20, 19, 0);  // tag
  e.ldrUoff(21, 19, 8);  // payload
  e.cmpImm(20, static_cast<std::uint32_t>(kTagDouble));
  e.bCond(Encoder::Eq, bits);  // the payload is the binary64 bits already
  e.cmpImm(20, static_cast<std::uint32_t>(kTagFloat));
  e.bCond(Encoder::Eq, bits);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, asNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagBool));
  e.bCond(Encoder::Eq, asNumber);
  e.cmpImm(20, static_cast<std::uint32_t>(kTagStr));
  e.bCond(Encoder::Eq, strPath);
  e.b(failType);

  e.bind(asNumber);
  e.scvtf(0, 21);
  e.fmovFromFp(21, 0);
  e.b(bits);

  // x21 the string, x22 its byte length, x23 its data, x24/x25 the trimmed
  // range and x26 the trimmed length.
  e.bind(strPath);
  e.ldrUoff(22, 21, static_cast<std::uint32_t>(offsetof(AotString, length)));
  e.addImm(23, 21, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(24, 0);
  e.bind(leadLoop);
  e.cmpReg(24, 22);
  e.bCond(Encoder::Ge, trailInit);
  e.addReg(9, 23, 24);
  e.ldrb(10, 9, 0);
  e.cmpImm(10, ' ');
  e.bCond(Encoder::Eq, leadNext);
  e.subImm(11, 10, 9);  // 0x09..0x0D are the rest of `isspace`
  e.cmpImm(11, 4);
  e.bCond(Encoder::Hi, trailInit);
  e.bind(leadNext);
  e.addImm(24, 24, 1);
  e.b(leadLoop);

  e.bind(trailInit);
  e.movReg(25, 22);
  e.bind(trailLoop);
  e.cmpReg(25, 24);
  e.bCond(Encoder::Le, failEmpty);  // all whitespace: an empty string
  e.subImm(9, 25, 1);
  e.addReg(9, 23, 9);
  e.ldrb(10, 9, 0);
  e.cmpImm(10, ' ');
  e.bCond(Encoder::Eq, trailNext);
  e.subImm(11, 10, 9);
  e.cmpImm(11, 4);
  e.bCond(Encoder::Hi, haveText);
  e.bind(trailNext);
  e.subImm(25, 25, 1);
  e.b(trailLoop);

  e.bind(haveText);
  e.subReg(26, 25, 24);
  e.addImm(9, 26, 1);
  e.addImm(9, 9, 15);
  e.lsrImm(9, 9, 4);
  e.lslImm(9, 9, 4);
  e.addImm(9, 9, 16);  // the end pointer's own 16 bytes
  e.subSpReg(9);
  e.addImm(27, 31, 0);  // buffer = sp
  e.addSpToReg(28, 9);
  e.subImm(28, 28, 16);  // &endptr, above the text block
  e.movz(10, 0);
  e.bind(copyLoop);
  e.cmpReg(10, 26);
  e.bCond(Encoder::Ge, copyDone);
  e.addReg(11, 23, 24);
  e.addReg(11, 11, 10);
  e.ldrb(12, 11, 0);
  e.subImm(13, 12, 'A');
  e.cmpImm(13, 25);
  e.bCond(Encoder::Hi, copyStore);
  e.addImm(12, 12, 32);  // `inf`/`nan` in any case
  e.bind(copyStore);
  e.addReg(11, 27, 10);
  e.strb(12, 11, 0);
  e.addImm(10, 10, 1);
  e.b(copyLoop);

  e.bind(copyDone);
  e.movz(12, 0);
  e.addReg(11, 27, 26);
  e.strb(12, 11, 0);
  e.strUoff(12, 28, 0);  // the end pointer starts at null
  e.movReg(0, 27);
  e.movReg(1, 28);
  const std::size_t call = e.blExternal();  // strtod
  e.ldrUoff(9, 28, 0);
  e.addReg(10, 27, 26);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Ne, badText);  // the whole text must parse
  e.fmovFromFp(9, 0);
  e.movImm64(10, 0x7FFFFFFFFFFFFFFFull);
  e.andReg(9, 9, 10);
  e.movImm64(10, 0x7FF0000000000000ull);
  e.cmpReg(9, 10);
  e.bCond(Encoder::Cc, restoreValue);  // below the infinity exponent
  e.movz(8, 0);
  e.ldrb(9, 27, 0);
  e.cmpImm(9, '+');
  e.bCond(Encoder::Eq, signSkip);
  e.cmpImm(9, '-');
  e.bCond(Encoder::Ne, signDone);
  e.bind(signSkip);
  e.movz(8, 1);
  e.bind(signDone);
  e.addReg(15, 27, 8);
  e.subReg(16, 26, 8);
  emitCompareTextBlob(e, 15, 16, rt.infText, tryInfinity, restoreValue);
  e.bind(tryInfinity);
  emitCompareTextBlob(e, 15, 16, rt.infinityText, tryNan, restoreValue);
  e.bind(tryNan);
  emitCompareTextBlob(e, 15, 16, rt.nanText, nonFinite, restoreValue);

  e.bind(restoreValue);
  e.fmovFromFp(21, 0);
  release();
  e.b(bits);

  e.bind(badText);
  release();
  emitFailQuotedText(e, rt, rt.doubleTypePrefix, 21, rt.doubleTail);

  e.bind(nonFinite);
  release();
  emitFailQuotedText(e, rt, rt.doubleTypePrefix, 21, rt.doubleNonFiniteTail);

  e.bind(bits);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  e.movReg(1, 21);

  e.bind(finish);
  emitBuiltinEpilogue(e);

  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.doubleArity, false);

  e.bind(failEmpty);
  emitFailCall(e, rt.fail, rt.doubleEmpty, false);

  e.bind(failType);
  e.movReg(0, 20);
  e.movReg(1, 21);
  e.bl(rt.typeNameOf);
  e.movReg(23, 0);
  emitFailQuotedText(e, rt, rt.doubleTypePrefix, 23, rt.doubleTail);
  return call;
}

// `AotArray* oskel_args_from(long argc, char** argv)`: the script arguments,
// skipping `argv[0]` the way the VM's `scriptArgs` does. Each call builds a
// fresh array, because the VM's `args()` answers a new array every time.
void emitArgsFrom(Encoder& e, const Runtime& rt) {
  Encoder::Label empty = e.newLabel();
  Encoder::Label loop = e.newLabel();
  Encoder::Label scan = e.newLabel();
  Encoder::Label scanned = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(rt.argsFrom);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // argc
  e.movReg(20, 1);  // argv
  e.cmpImm(19, 1);
  e.bCond(Encoder::Le, empty);
  e.subImm(21, 19, 1);  // the script arguments, without argv[0]
  e.movReg(0, 21);
  e.bl(rt.arrayNew);
  e.movReg(22, 0);  // the result
  e.movz(23, 0);    // argv index
  e.bind(loop);
  e.cmpReg(23, 21);
  e.bCond(Encoder::Ge, done);
  e.lslImm(24, 23, 3);
  e.addReg(24, 20, 24);
  e.ldrUoff(24, 24, 8);  // argv[index + 1]
  e.movz(25, 0);         // its byte length
  e.bind(scan);
  e.addReg(9, 24, 25);
  e.ldrb(10, 9, 0);
  e.cbz(10, scanned);
  e.addImm(25, 25, 1);
  e.b(scan);
  e.bind(scanned);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.bl(rt.strFromBuf);
  e.movReg(3, 0);
  e.movReg(0, 22);
  e.movReg(1, 23);
  e.movz(2, static_cast<std::uint16_t>(kTagStr));
  e.bl(rt.arraySet);
  e.addImm(23, 23, 1);
  e.b(loop);
  e.bind(empty);
  e.movz(0, 4);
  e.bl(rt.arrayNew);
  e.movReg(22, 0);
  e.bind(done);
  e.movReg(0, 22);
  emitBuiltinEpilogue(e);
}

// `args()`: the hidden `(argc, argv)` pair `emitMain` stored, rendered through
// `oskel_args_from`. The builtin is seeded only when the program reads it, so
// an image without `args` keeps its globals and its bytes.
void emitArgsBuiltin(Encoder& e, const Runtime& rt, int argcSlot, int argvSlot) {
  Encoder::Label fail = e.newLabel();
  e.bind(rt.argsBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, fail);
  e.ldrUoff(0, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * argcSlot + kSlotPayload));
  e.ldrUoff(1, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * argvSlot + kSlotPayload));
  e.bl(rt.argsFrom);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  emitBuiltinEpilogue(e);
  e.bind(fail);
  e.movReg(2, 1);  // the actual argument count, before x1 becomes the text length
  e.adrLong(0, rt.argsArity.label);
  e.movImm64(1, rt.argsArity.text.size());
  e.movReg(3, kGlobalsBase);
  e.b(rt.arityFail);
}

// `time()`: libc's wall clock, in whole seconds since the Unix epoch, as an
// `int`. The call offset is returned for the image's `ExternalRef`.
std::size_t emitTimeBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  e.bind(rt.timeBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  e.movz(0, 0);  // time(NULL)
  const std::size_t call = e.blExternal();
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.timeArity);
  return call;
}

// `platform()`: the destination's OS name, a compile-time constant.
void emitPlatformBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  e.bind(rt.platformBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, rt.platformText);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.platformArity);
}

// `arch()`: the destination's architecture name, a compile-time constant. The
// VM answers `hostArchName()`, which spells an Apple Silicon host `aarch64`,
// and `native::archName(Arch::Aarch64)` spells the target the same way, so an
// image and the VM on the machine that runs it agree. ("arm64" is the CLI's
// target spelling, not this one.)
void emitArchBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  e.bind(rt.archBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.adrLong(1, rt.archText);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.archArity);
}

// `memSize()`: the machine's physical memory in bytes, which every destination's
// C library can report -- `sysctlbyname("hw.memsize")` on macOS and
// `sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE)` on Linux. One restriction
// applies: a libc entry point takes its arguments in the Microsoft registers on
// Windows, but arm64 is hosted on Linux and macOS only, where the AAPCS64
// registers are the C ones.
struct MemSizeCalls {
  std::size_t first = 0;
  std::size_t second = 0;  // Linux asks twice; macOS once
};

MemSizeCalls emitMemSizeBuiltin(Encoder& e, const Runtime& rt, bool macos) {
  // glibc's `_SC_PHYS_PAGES` and `_SC_PAGESIZE`, which is what a cross-built
  // arm64 Linux image links against.
  constexpr std::uint32_t kScPhysPages = 85;
  constexpr std::uint32_t kScPageSize = 30;
  Encoder::Label failArity = e.newLabel();
  MemSizeCalls calls;
  e.bind(rt.memSizeBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  if (macos) {
    // int sysctlbyname(const char* name, void* oldp, size_t* oldlenp,
    //                  void* newp, size_t newlen)
    e.adrLong(0, rt.memSizeName.label);
    e.addImm(1, 31, 0);   // &value
    e.addImm(2, 31, 16);  // &size, which the call overwrites
    e.movImm64(9, 8);
    e.strUoff(9, 31, 16);
    e.movz(3, 0);
    e.movz(4, 0);
    calls.first = e.blExternal();
    e.ldrUoff(1, 31, 0);
  } else {
    e.movz(0, kScPhysPages);
    calls.first = e.blExternal();
    e.movReg(19, 0);
    e.movz(0, kScPageSize);
    calls.second = e.blExternal();
    e.mul(1, 19, 0);
  }
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.memSizeArity);
  return calls;
}

// `double oskel_monotonic(void)`: seconds on the monotonic clock, in d0. Only
// the clock's id is per destination -- CLOCK_MONOTONIC is 1 on Linux and 6 on
// macOS -- so the reading is the same quantity on both. The sum is split
// (`sec + nsec / 1e9`) rather than scaled once, because `sec * 1e9` in an
// integer loses the nanoseconds on any machine that has been up for a while.
std::size_t emitMonotonic(Encoder& e, const Runtime& rt) {
  constexpr std::uint64_t kOneBillionBits = 0x41CDCD6500000000u;  // 1e9 as a binary64
  e.bind(rt.monotonic);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.subImm(31, 31, 32);  // struct timespec is 16 bytes; the frame keeps 16-byte alignment
  e.movz(0, static_cast<std::uint16_t>(rt.clockId));
  e.addImm(1, 31, 0);
  const std::size_t call = e.blExternal();
  e.ldrUoff(9, 31, 0);   // tv_sec
  e.ldrUoff(10, 31, 8);  // tv_nsec
  e.addImm(31, 31, 32);
  e.ldpPost(29, 30, 31, 2);
  e.scvtf(0, 9);
  e.scvtf(1, 10);
  e.movImm64(11, kOneBillionBits);
  e.fmovToFp(2, 11);
  e.fdiv(1, 1, 2);
  e.fadd(0, 0, 1);
  e.ret();
  return call;
}

// `long oskel_read_line(char* buf, long cap)`: one line of standard input
// without its newline, or -1 at the end of the input. A partial line at the end
// answers the bytes it read, which is what the VM's `input()` does.
std::size_t emitReadLine(Encoder& e, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label finish = e.newLabel();
  Encoder::Label eof = e.newLabel();
  Encoder::Label exit = e.newLabel();
  e.bind(rt.readLine);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);  // start, end
  e.stpPre(21, 22, 31, -2);  // the cursor, and the saved globals base
  e.movReg(19, 0);
  e.addReg(20, 0, 1);
  e.movReg(21, 0);
  e.bind(loop);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Cs, finish);  // the buffer is full; the rest stays for the next call
  e.movz(0, 0);                  // fd 0
  e.movReg(1, 21);
  e.movz(2, 1);
  const std::size_t readCall = e.blExternal();
  e.cmpImm(0, 1);
  e.bCond(Encoder::Ne, eof);  // 0 or an error is the end of the input
  e.ldrb(9, 21, 0);
  e.cmpImm(9, 10);  // the newline, which the answer does not carry
  e.bCond(Encoder::Eq, finish);
  e.addImm(21, 21, 1);
  e.b(loop);
  e.bind(eof);
  e.cmpReg(21, 19);
  e.bCond(Encoder::Ne, finish);  // a partial line before the end
  e.movn(0, 0);
  e.b(exit);
  e.bind(finish);
  e.subReg(0, 21, 19);
  e.bind(exit);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  return readCall;
}

// `input([prompt])`: the prompt through `str`, then one line of standard input
// as a string, or `nil` at the end of it.
void emitInputBuiltin(Encoder& e, const Runtime& rt) {
  constexpr std::uint32_t kBufferBytes = 240;
  Encoder::Label arityOk = e.newLabel();
  Encoder::Label noPrompt = e.newLabel();
  Encoder::Label eof = e.newLabel();
  Encoder::Label done = e.newLabel();
  e.bind(rt.inputBody);
  emitBuiltinPrologue(e);
  e.subImm(31, 31, 256);  // the line buffer, above the prologue's scratch slots
  e.cmpImm(1, 1);
  e.bCond(Encoder::Le, arityOk);
  emitArityFailCall(e, rt.arityFail, rt.inputArity);
  e.bind(arityOk);
  e.cbz(1, noPrompt);
  // The prompt is `str(args[0])`, the same rendering the VM writes. The
  // argument window grows up from the pointer, so `args[0]` is at offset 0.
  e.ldrUoff(10, 0, 0);
  e.ldrUoff(11, 0, 8);
  e.strUoff(10, 31, 0);
  e.strUoff(11, 31, 8);
  e.addImm(0, 31, 0);
  e.movz(1, 1);
  e.bl(rt.toStr);  // x1 = the AotString `str` answered
  e.ldrUoff(2, 1, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(1, 1, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(0, 1);  // stdout, written straight away like the VM's prompt
  e.bl(rt.write);
  e.bind(noPrompt);
  e.addImm(0, 31, 16);
  e.movImm64(1, kBufferBytes);
  e.bl(rt.readLine);
  e.movReg(19, 0);
  e.cmpImm(0, 0);
  e.bCond(Encoder::Lt, eof);
  e.addImm(0, 31, 16);
  e.movReg(1, 19);
  e.bl(rt.strFromBuf);  // x0 = AotString*
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagStr));
  e.b(done);
  e.bind(eof);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  e.bind(done);
  e.addImm(31, 31, 256);
  emitBuiltinEpilogue(e);
}

// `clock()`: the monotonic reading minus the one `main` captured before the
// chunk ran, so it answers elapsed seconds like the VM's `steady_clock` delta.
void emitClockBuiltin(Encoder& e, const Runtime& rt, int originSlot) {
  Encoder::Label failArity = e.newLabel();
  e.bind(rt.clockBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  e.bl(rt.monotonic);
  e.ldrUoff(9, kGlobalsBase, static_cast<std::uint32_t>(kSlotSize * originSlot + kSlotPayload));
  e.fmovToFp(1, 9);
  e.fsub(0, 0, 1);
  e.fmovFromFp(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.clockArity);
}

// `exit([code])`: the C library's `exit`, which ends the process with the code
// and runs the handlers a hosted program may have installed. The argument count
// is checked before the argument is read, and a non-integer code is the VM's
// own sentence.
std::size_t emitExitBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  Encoder::Label haveCode = e.newLabel();
  e.bind(rt.exitBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 1);
  e.bCond(Encoder::Hi, failArity);  // more than one argument
  e.movz(21, 0);                    // the default code
  e.cbz(20, haveCode);
  e.ldrUoff(9, 19, 0);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.ldrUoff(21, 19, 8);
  e.bind(haveCode);
  e.movReg(0, 21);
  const std::size_t call = e.blExternal();
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.exitArity);
  e.bind(failType);
  e.ldrUoff(0, 19, 0);
  e.ldrUoff(1, 19, 8);
  emitTypeFail(e, rt, 0, 1, rt.exitType, kGlobalsBase);
  return call;
}

// `write(...)`/`eprint(...)`: every argument rendered through `str` and
// separated by one space, to `fd` -- stdout for `write`, stderr for `eprint`,
// which also ends the line. Both are variadic in the VM and neither checks its
// count, so `write()` writes nothing rather than failing. The window of one
// argument is built on the frame the prologue reserved; `str` and the writer
// both preserve x19-x28, so the loop's state survives its own calls.
void emitWriteBuiltin(Encoder& e, const Runtime& rt, Encoder::Label body, int fd,
                      const Message& space, const Message& newline, bool newlineAtEnd) {
  Encoder::Label loop = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label noSpace = e.newLabel();
  e.bind(body);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.movz(21, 0);    // index
  e.bind(loop);
  e.cmpReg(21, 20);
  e.bCond(Encoder::Ge, done);
  e.cbz(21, noSpace);
  e.movz(0, static_cast<std::uint16_t>(fd));
  e.adrLong(1, space.label);
  e.movImm64(2, space.text.size());
  e.bl(rt.write);
  e.bind(noSpace);
  e.lslImm(9, 21, 4);
  e.addReg(9, 19, 9);
  e.ldrUoff(10, 9, 0);
  e.strUoff(10, 31, 0);
  e.ldrUoff(10, 9, 8);
  e.strUoff(10, 31, 8);
  e.addImm(0, 31, 0);  // mov x0, sp (movReg would name xzr)
  e.movz(1, 1);
  e.bl(rt.toStr);
  e.movReg(9, 1);  // the AotString `str` answered
  e.ldrUoff(2, 9, static_cast<std::uint32_t>(kAotStringLengthOffset));
  e.addImm(1, 9, static_cast<std::uint32_t>(kAotStringDataOffset));
  e.movz(0, static_cast<std::uint16_t>(fd));
  e.bl(rt.write);
  e.addImm(21, 21, 1);
  e.b(loop);
  e.bind(done);
  if (newlineAtEnd) {
    e.movz(0, static_cast<std::uint16_t>(fd));
    e.adrLong(1, newline.label);
    e.movImm64(2, newline.text.size());
    e.bl(rt.write);
  }
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
}

// --- mt19937_64 in arm64 machine code (BACKLOG §6 item 75) ------------------
//
// `random()`/`seed()` need a generator a native binary reproduces bit for bit:
// the fixture compares the image's output with the VM's. `std::mt19937_64` is
// fully specified by the standard, so the stream is portable, while the
// *distributions* are not -- which is why both engines apply the same two
// reduction formulas (`next() >> 11` over 2^53, and `next() % span`).
//
// The state is the standard's `uint64_t[312]` plus a cursor: 2504 bytes, so it
// lives in a C-heap block whose pointer is cached in the hidden `$randomState`
// global, because an image has no writable data segment. The twist and the
// tempering are leaves; only the state getter and the draw call another helper,
// so those two save `x30` (and `x19` for the state across the call).
// The standard's N and M, then the layout: the 312 words followed by the cursor.
constexpr std::int64_t kMtWords = 312;
constexpr std::int64_t kMtMiddleWord = 156;
constexpr std::int64_t kMtCursorOffset = kMtWords * 8;
constexpr std::int64_t kMtStateTotal = kMtCursorOffset + 8;
// A native binary has no `std::random_device`, and it must not: two runs of the
// same program would then differ. The default seed is the standard's, and a
// program that wants a reproducible stream calls `seed(n)`.
constexpr std::uint64_t kMtDefaultSeed = 5489ULL;

// `void oskel_random_seed(void* state, uint64_t seed)`: the standard's seeding,
// shared by the one-time init and `seed(n)`.
void emitRandomSeedBody(Encoder& e, const Runtime& rt) {
  Encoder::Label loop = e.newLabel();
  e.bind(rt.randomSeedFn);
  e.strUoff(1, 0, 0);  // s[0] = seed
  e.movz(9, 1);        // k
  e.movImm64(11, 6364136223846793005ULL);
  e.movImm64(14, static_cast<std::uint64_t>(kMtWords));
  e.bind(loop);
  // s[k] = 6364136223846793005 * (s[k-1] ^ (s[k-1] >> 62)) + k
  e.subImm(12, 9, 1);
  e.lslImm(12, 12, 3);
  e.addReg(12, 12, 0);  // &s[k-1]
  e.ldrUoff(13, 12, 0);
  e.lsrImm(15, 13, 62);
  e.eorReg(13, 13, 15);
  e.mul(13, 13, 11);
  e.addReg(13, 13, 9);
  e.lslImm(12, 9, 3);
  e.addReg(12, 12, 0);  // &s[k]
  e.strUoff(13, 12, 0);
  e.addImm(9, 9, 1);
  e.cmpReg(9, 14);
  e.bCond(Encoder::Lt, loop);
  e.strUoff(14, 0, static_cast<std::uint32_t>(kMtCursorOffset));  // the first draw twists
  e.ret();
}

// `void oskel_random_twist(void* state)`: the standard's twist, in place.
void emitRandomTwistBody(Encoder& e, const Runtime& rt) {
  constexpr std::uint64_t kUpperMask = 0xFFFFFFFF80000000ULL;
  constexpr std::uint64_t kLowerMask = 0x7FFFFFFFULL;
  constexpr std::uint64_t kMatrixA = 0xB5026F5AA96619E9ULL;
  Encoder::Label loop = e.newLabel();
  Encoder::Label successorReady = e.newLabel();
  Encoder::Label middleReady = e.newLabel();
  Encoder::Label noMatrix = e.newLabel();
  e.bind(rt.randomTwist);
  e.movReg(10, 0);  // state
  e.movz(9, 0);     // k
  e.movImm64(11, kUpperMask);
  e.movImm64(12, kLowerMask);
  e.movImm64(13, kMatrixA);
  e.movImm64(14, static_cast<std::uint64_t>(kMtWords));
  e.movImm64(15, static_cast<std::uint64_t>(kMtMiddleWord));
  e.bind(loop);
  // x = (s[k] & UM) | (s[(k+1) % N] & LM)
  e.lslImm(16, 9, 3);
  e.addReg(17, 10, 16);  // &s[k]
  e.ldrUoff(0, 17, 0);
  e.andReg(0, 0, 11);
  e.addImm(1, 9, 1);
  e.cmpReg(1, 14);
  e.bCond(Encoder::Lt, successorReady);
  e.movz(1, 0);
  e.bind(successorReady);
  e.lslImm(2, 1, 3);
  e.addReg(2, 10, 2);
  e.ldrUoff(3, 2, 0);
  e.andReg(3, 3, 12);
  e.orrReg(0, 0, 3);  // x
  // xa = (x >> 1) ^ ((x & 1) ? MATRIX_A : 0)
  e.lsrImm(4, 0, 1);
  e.movz(5, 1);
  e.andReg(6, 0, 5);
  e.cbz(6, noMatrix);
  e.eorReg(4, 4, 13);
  e.bind(noMatrix);
  // s[k] = s[(k+M) % N] ^ xa; k < N, so one subtraction is enough
  e.addReg(7, 9, 15);
  e.cmpReg(7, 14);
  e.bCond(Encoder::Lt, middleReady);
  e.subReg(7, 7, 14);
  e.bind(middleReady);
  e.lslImm(8, 7, 3);
  e.addReg(8, 10, 8);
  e.ldrUoff(5, 8, 0);
  e.eorReg(5, 5, 4);
  e.strUoff(5, 17, 0);
  e.addImm(9, 9, 1);
  e.cmpReg(9, 14);
  e.bCond(Encoder::Lt, loop);
  e.movz(9, 0);
  e.strUoff(9, 10, static_cast<std::uint32_t>(kMtCursorOffset));
  e.ret();
}

// `uint64_t oskel_random_next(void* state)`: one tempered draw, twisting first
// when the cursor has run out. Answers the value in `x0`.
void emitRandomNextBody(Encoder& e, const Runtime& rt) {
  Encoder::Label loaded = e.newLabel();
  e.bind(rt.randomNext);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.movReg(19, 0);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kMtCursorOffset));
  e.movImm64(10, static_cast<std::uint64_t>(kMtWords));
  e.cmpReg(9, 10);
  e.bCond(Encoder::Lt, loaded);
  e.movReg(0, 19);
  e.bl(rt.randomTwist);  // resets the cursor
  e.bind(loaded);
  e.ldrUoff(9, 19, static_cast<std::uint32_t>(kMtCursorOffset));
  e.lslImm(10, 9, 3);
  e.addReg(10, 19, 10);
  e.ldrUoff(0, 10, 0);  // y = s[cursor]
  e.addImm(11, 9, 1);
  e.strUoff(11, 19, static_cast<std::uint32_t>(kMtCursorOffset));
  // Tempering, exactly as the standard states it. `x1`/`x2` are scratch and the
  // result stays in `x0`; no call happens here, so nothing else is needed.
  const auto temper = [&](bool shiftLeft, int shift, std::uint64_t mask) {
    if (shiftLeft) {
      e.lslImm(1, 0, shift);
    } else {
      e.lsrImm(1, 0, shift);
    }
    e.movImm64(2, mask);
    e.andReg(1, 1, 2);
    e.eorReg(0, 0, 1);
  };
  temper(false, 29, 0x5555555555555555ULL);
  temper(true, 17, 0x71D67FFFEDA60000ULL);
  temper(true, 37, 0xFFF7EEE000000000ULL);
  e.lsrImm(1, 0, 43);  // the last step masks nothing
  e.eorReg(0, 0, 1);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
}

struct RandomCalls {
  std::size_t stateMalloc = 0;
};

struct RandomBytesCalls {
  std::size_t malloc = 0;
  std::size_t entropy = 0;
};

// `randomBytes(n)` (`std.crypto`): `n` bytes from the platform CSPRNG as a fresh
// array of integers in `0..255`.
//
// macOS reaches `arc4random_buf(buf, len)`, which never fails; arm64 Linux
// reaches glibc's `getrandom(buf, len, 0)`, which may answer a short count and
// is interruptible, so the loop asks again until the buffer is full. A failure
// raises: answering zeros, or a shorter array, would hand a program bytes an
// attacker can predict. Only x19-x28 carry state across the calls, because
// x9-x17 do not survive them.
RandomBytesCalls emitRandomBytesBuiltin(Encoder& e, const Runtime& rt, bool macos) {
  RandomBytesCalls calls;
  Encoder::Label arityOk = e.newLabel();
  Encoder::Label typeOk = e.newLabel();
  Encoder::Label nonNegative = e.newLabel();
  Encoder::Label withinCap = e.newLabel();
  Encoder::Label empty = e.newLabel();
  Encoder::Label entropyLoop = e.newLabel();
  Encoder::Label entropyDone = e.newLabel();
  Encoder::Label fillLoop = e.newLabel();
  Encoder::Label filled = e.newLabel();
  Encoder::Label entropyFailed = e.newLabel();  // arm64 Linux only
  Encoder::Label mallocFailed = e.newLabel();

  e.bind(rt.randomBytesBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 1);
  e.bCond(Encoder::Eq, arityOk);
  emitArityFailCall(e, rt.arityFail, rt.randomBytesArity);
  e.bind(arityOk);
  e.ldrUoff(9, 19, 0);  // args[0] tag
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Eq, typeOk);
  e.ldrUoff(0, 19, 0);
  e.ldrUoff(1, 19, 8);
  emitTypeFail(e, rt, 0, 1, rt.randomBytesType, kGlobalsBase);
  e.bind(typeOk);
  e.ldrUoff(21, 19, 8);  // count
  e.movz(9, 0);
  e.cmpReg(21, 9);
  e.bCond(Encoder::Ge, nonNegative);
  emitFailCall(e, rt.fail, rt.randomBytesNegative);
  e.bind(nonNegative);
  e.movImm64(9, static_cast<std::uint64_t>(native::kMaxRandomBytes));
  e.cmpReg(21, 9);
  e.bCond(Encoder::Le, withinCap);
  emitFailCall(e, rt.fail, rt.randomBytesCap);
  e.bind(withinCap);
  e.cbz(21, empty);  // zero bytes: an empty array, and no entropy needed
  // The scratch buffer the CSPRNG fills. Its address travels in x23, the
  // cursor in x27 and the remaining count in x26, all callee-saved.
  e.movReg(0, 21);
  calls.malloc = e.blExternal();
  e.movReg(23, 0);
  e.cbz(23, mallocFailed);  // a failed allocation must not reach the CSPRNG
  if (macos) {
    e.movReg(0, 23);
    e.movReg(1, 21);
    calls.entropy = e.blExternal();  // arc4random_buf: fills or never returns
  } else {
    e.movReg(27, 23);  // cursor
    e.movReg(26, 21);  // remaining
    e.bind(entropyLoop);
    e.cbz(26, entropyDone);
    e.movReg(0, 27);
    e.movReg(1, 26);
    e.movz(2, 0);                    // flags = 0
    calls.entropy = e.blExternal();  // getrandom
    e.cmpImm(0, 0);
    e.bCond(Encoder::Le, entropyFailed);
    e.addReg(27, 27, 0);
    e.subReg(26, 26, 0);
    e.b(entropyLoop);
  }
  e.bind(entropyDone);
  e.bind(empty);
  // The array, then one `arraySet` per byte; `arrayNew`/`arraySet` preserve
  // x19-x28, so the loop state survives them.
  e.movReg(0, 21);
  e.bl(rt.arrayNew);
  e.movReg(24, 0);  // array
  e.movz(25, 0);    // index
  e.bind(fillLoop);
  e.cmpReg(25, 21);
  e.bCond(Encoder::Ge, filled);
  e.addReg(9, 23, 25);
  e.ldrb(27, 9, 0);
  e.movReg(0, 24);
  e.movReg(1, 25);
  e.movz(2, static_cast<std::uint16_t>(kTagInt));
  e.movReg(3, 27);
  e.bl(rt.arraySet);
  e.addImm(25, 25, 1);
  e.b(fillLoop);
  e.bind(filled);
  e.movz(0, static_cast<std::uint16_t>(kTagArray));
  e.movReg(1, 24);
  emitBuiltinEpilogue(e);
  e.bind(mallocFailed);
  emitFailCall(e, rt.fail, rt.oomText);
  if (!macos) {
    e.bind(entropyFailed);
    emitFailCall(e, rt.fail, rt.randomBytesEntropy);
  }
  return calls;
}

// `void* oskel_random_state(void)`: the generator state, allocated and seeded on
// first use and cached in the hidden global's payload. Answers the pointer in x0.
RandomCalls emitRandomStateBody(Encoder& e, const Runtime& rt) {
  Encoder::Label haveState = e.newLabel();
  Encoder::Label outOfMemory = e.newLabel();
  RandomCalls calls;
  e.bind(rt.randomState);
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  e.stpPre(19, 20, 31, -2);
  e.ldrUoff(19, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.randomStateSlot + kSlotPayload));
  e.cbnz(19, haveState);
  e.movImm64(0, static_cast<std::uint64_t>(kMtStateTotal));
  calls.stateMalloc = e.blExternal();
  e.cbz(0, outOfMemory);
  e.movReg(19, 0);
  e.strUoff(19, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.randomStateSlot + kSlotPayload));
  e.movReg(0, 19);
  e.movImm64(1, kMtDefaultSeed);
  e.bl(rt.randomSeedFn);
  e.bind(haveState);
  e.movReg(0, 19);
  e.ldpPost(19, 20, 31, 2);
  e.ldpPost(29, 30, 31, 2);
  e.ret();
  e.bind(outOfMemory);
  emitFailCall(e, rt.fail, rt.randomOom);
  return calls;
}

// The state pointer a draw starts from: the hidden slot holds it once
// `random()` or `seed(n)` has run, and the getter fills it on the first use.
void emitRandomStateLoad(Encoder& e, const Runtime& rt) {
  e.ldrUoff(0, kGlobalsBase,
            static_cast<std::uint32_t>(kSlotSize * rt.randomStateSlot + kSlotPayload));
  e.bl(rt.randomState);
}

// One draw: x0 = the next `uint64_t` of the stream.
void emitRandomDraw(Encoder& e, const Runtime& rt) {
  emitRandomStateLoad(e, rt);
  e.bl(rt.randomNext);
}

// `random(...)`: no argument draws a double in `[0, 1)`, one draws `next() %
// high`, two draw `low + next() % (high - low)`. The window grows up from `x0`,
// so `args[0]` is at `+0` and `args[1]` at `+16`.
void emitRandomBuiltin(Encoder& e, const Runtime& rt) {
  constexpr std::uint64_t kTwoPow53 = 0x4340000000000000ULL;  // 2^53 as a binary64
  Encoder::Label zeroArgs = e.newLabel();
  Encoder::Label oneArg = e.newLabel();
  Encoder::Label done = e.newLabel();
  Encoder::Label badHigh = e.newLabel();
  Encoder::Label badBounds = e.newLabel();
  Encoder::Label badArgc = e.newLabel();
  Encoder::Label badType = e.newLabel();
  e.bind(rt.randomBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);  // args
  e.movReg(20, 1);  // argc
  e.cmpImm(20, 2);
  e.bCond(Encoder::Hi, badArgc);
  e.cbz(20, zeroArgs);
  e.cmpImm(20, 1);
  e.bCond(Encoder::Eq, oneArg);

  // --- two arguments: low = args[0], high = args[1] ---
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(10, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, badType);
  e.ldrUoff(9, 19, 16);
  e.ldrUoff(10, 19, 24);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, badType);
  // The operands live in x23/x24: x22 is the globals base, so it is never
  // scratch, and x21 is left for the one-argument form below.
  e.ldrUoff(23, 19, 8);   // low
  e.ldrUoff(24, 19, 24);  // high
  e.cmpReg(24, 23);
  e.bCond(Encoder::Le, badBounds);
  e.subReg(24, 24, 23);  // span
  emitRandomDraw(e, rt);
  e.udiv(9, 0, 24);
  e.msub(9, 9, 24, 0);  // next() % span
  e.addReg(9, 9, 23);   // low + the remainder
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 9);
  e.b(done);

  // --- one argument: 0 <= r < high ---
  e.bind(oneArg);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(10, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, badType);
  e.ldrUoff(21, 19, 8);  // high
  e.cmpImm(21, 0);
  e.bCond(Encoder::Le, badHigh);
  emitRandomDraw(e, rt);
  e.udiv(9, 0, 21);
  e.msub(9, 9, 21, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  e.movReg(1, 9);
  e.b(done);

  // --- no argument: (next() >> 11) / 2^53, every value exact in a double ---
  e.bind(zeroArgs);
  emitRandomDraw(e, rt);
  e.lsrImm(0, 0, 11);
  e.scvtf(0, 0);
  e.movImm64(9, kTwoPow53);
  e.fmovToFp(1, 9);
  e.fdiv(0, 0, 1);
  e.fmovFromFp(1, 0);  // the payload is the double's bit pattern
  e.movz(0, static_cast<std::uint16_t>(kTagDouble));

  e.bind(done);
  emitBuiltinEpilogue(e);
  // Out of line, so the draws stay straight.
  e.bind(badHigh);
  emitFailCall(e, rt.fail, rt.randomHigh);
  e.bind(badBounds);
  emitFailCall(e, rt.fail, rt.randomBounds);
  e.bind(badArgc);
  e.movReg(1, 20);  // the shared helper reads the count from x1
  emitArityFailCall(e, rt.arityFail, rt.randomArity);
  e.bind(badType);
  emitTypeFail(e, rt, 9, 10, rt.randomType, kGlobalsBase);
}

// `seed(n)`: reseed the generator and answer nil, the VM's contract.
void emitSeedBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label badArgc = e.newLabel();
  Encoder::Label badType = e.newLabel();
  e.bind(rt.seedBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.cmpImm(20, 1);
  e.bCond(Encoder::Ne, badArgc);
  e.ldrUoff(9, 19, 0);
  e.ldrUoff(10, 19, 8);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, badType);
  emitRandomStateLoad(e, rt);  // x0 = the state
  e.ldrUoff(1, 19, 8);         // the seed; `x19` survives the call
  e.bl(rt.randomSeedFn);
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(badArgc);
  emitArityFailCall(e, rt.arityFail, rt.seedArity);
  e.bind(badType);
  emitTypeFail(e, rt, 9, 10, rt.seedType, kGlobalsBase);
}

// `cErrno()`: the C library's error slot, read through its accessor. The
// offset is returned for the image's `ExternalRef`.
std::size_t emitCErrnoBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  e.bind(rt.cErrnoBody);
  emitBuiltinPrologue(e);
  e.cbnz(1, failArity);
  const std::size_t call = e.blExternal();
  e.ldrUoff(0, 0, 0);
  e.lslImm(0, 0, 32);
  e.asrImm(0, 0, 32);
  e.movReg(1, 0);
  e.movz(0, static_cast<std::uint16_t>(kTagInt));
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.cErrnoArity);
  return call;
}

// `cSetErrno(code)`: the same slot, written four bytes at a time so the
// neighbouring bytes of the C library's storage stay untouched.
std::size_t emitCSetErrnoBuiltin(Encoder& e, const Runtime& rt) {
  Encoder::Label failArity = e.newLabel();
  Encoder::Label failType = e.newLabel();
  e.bind(rt.cSetErrnoBody);
  emitBuiltinPrologue(e);
  e.movReg(19, 0);
  e.movReg(20, 1);
  e.cmpImm(20, 1);
  e.bCond(Encoder::Ne, failArity);
  e.ldrUoff(9, 19, 0);
  e.cmpImm(9, static_cast<std::uint32_t>(kTagInt));
  e.bCond(Encoder::Ne, failType);
  e.ldrUoff(21, 19, 8);  // the code
  const std::size_t call = e.blExternal();
  e.movReg(9, 0);
  e.movReg(10, 21);
  for (std::uint32_t i = 0; i < 4; ++i) {
    e.strb(10, 9, i);
    if (i != 3) e.lsrImm(10, 10, 8);
  }
  e.movz(0, static_cast<std::uint16_t>(kTagNil));
  e.movz(1, 0);
  emitBuiltinEpilogue(e);
  e.bind(failArity);
  emitArityFailCall(e, rt.arityFail, rt.cSetErrnoArity);
  e.bind(failType);
  e.ldrUoff(0, 19, 0);
  e.ldrUoff(1, 19, 8);
  emitTypeFail(e, rt, 0, 1, rt.cSetErrnoType, kGlobalsBase);
  return call;
}

void emitMain(Encoder& e, const GlobalPlan& globals, Encoder::Label program, const Runtime& rt) {
  e.stpPre(29, 30, 31, -2);
  e.addImm(29, 31, 0);
  // The libSystem entry point owns every callee-saved register, and the
  // generated body is free to use x19..x28 as scratch. Save the whole bank,
  // not only the globals base, or a complex program returns to libc with a
  // clobbered register and faults while the process exits.
  e.stpPre(19, 20, 31, -2);
  e.stpPre(21, 22, 31, -2);
  e.stpPre(23, 24, 31, -2);
  e.stpPre(25, 26, 31, -2);
  e.stpPre(27, 28, 31, -2);
  // `main(argc, argv)` from libc. The bank above is saved, so x19/x20 can carry
  // the pair until the globals table and its builtins are seeded.
  e.movReg(19, 0);
  e.movReg(20, 1);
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
    if (globals.doubleBitsSlot >= 0) ++closures;
    if (globals.bitsDoubleSlot >= 0) ++closures;
    if (globals.floatBitsSlot >= 0) ++closures;
    if (globals.bitsFloatSlot >= 0) ++closures;
    if (globals.cstringSlot >= 0) ++closures;
    if (globals.bufferSlot >= 0) ++closures;
    if (globals.bufferPtrAtSlot >= 0) ++closures;
    if (globals.cstrSlot >= 0) ++closures;
    if (globals.cstrSourceSlot >= 0) ++closures;
    if (globals.byteLenSlot >= 0) ++closures;
    if (globals.loadByteSlot >= 0) ++closures;
    if (globals.storeByteSlot >= 0) ++closures;
    if (globals.intToPtrSlot >= 0) ++closures;
    if (globals.ptrToIntSlot >= 0) ++closures;
    if (globals.freeSlot >= 0) ++closures;
    if (globals.arenaMarkSlot >= 0) ++closures;
    if (globals.arenaReleaseSlot >= 0) ++closures;
    if (globals.setClassSlot >= 0) ++closures;
    if (globals.chrSlot >= 0) ++closures;
    if (globals.rangeSlot >= 0) ++closures;
    if (globals.rangeFnSlot >= 0) ++closures;
    if (globals.errorSlot >= 0) ++closures;
    if (globals.isErrorSlot >= 0) ++closures;
    if (globals.dollarIsErrorSlot >= 0) ++closures;
    if (globals.nonNullSlot >= 0) ++closures;
    if (globals.assertSlot >= 0) ++closures;
    if (globals.assertEqSlot >= 0) ++closures;
    if (globals.panicSlot >= 0) ++closures;
    if (globals.reprSlot >= 0) ++closures;
    if (globals.argsSlot >= 0) ++closures;
    if (globals.timeSlot >= 0) ++closures;
    if (globals.platformSlot >= 0) ++closures;
    if (globals.archSlot >= 0) ++closures;
    if (globals.memSizeSlot >= 0) ++closures;
    if (globals.clockSlot >= 0) ++closures;
    if (globals.exitSlot >= 0) ++closures;
    if (globals.writeSlot >= 0) ++closures;
    if (globals.eprintSlot >= 0) ++closures;
    if (globals.randomSlot >= 0) ++closures;
    if (globals.seedSlot >= 0) ++closures;
    if (globals.randomBytesSlot >= 0) ++closures;
    if (globals.cErrnoSlot >= 0) ++closures;
    if (globals.cSetErrnoSlot >= 0) ++closures;

    if (globals.intSlot >= 0) ++closures;
    if (globals.floatSlot >= 0) ++closures;
    if (globals.boolSlot >= 0) ++closures;
    for (int slot : globals.mathSlots) {
      if (slot >= 0) ++closures;
    }
    if (globals.powSlot >= 0) ++closures;
    if (globals.doubleSlot >= 0) ++closures;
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
    // `clock()` answers elapsed time, so the reading it subtracts is taken here,
    // before the chunk runs -- the VM's `steady_clock` origin is the process's.
    if (globals.clockOriginSlot >= 0) {
      e.bl(rt.monotonic);
      e.fmovFromFp(9, 0);
      e.strUoff(9, kGlobalsBase,
                static_cast<std::uint32_t>(kSlotSize * globals.clockOriginSlot + kSlotPayload));
    }
    int closureIndex = 0;
    const auto seed = [&](int slot, Encoder::Label body) {
      addConstant(e, 9, kGlobalsBase, globalsBytes + 32 * static_cast<std::uint32_t>(closureIndex));
      e.adrLong(10, body);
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
    if (globals.doubleBitsSlot >= 0) seed(globals.doubleBitsSlot, rt.doubleBitsBody);
    if (globals.bitsDoubleSlot >= 0) seed(globals.bitsDoubleSlot, rt.bitsDoubleBody);
    if (globals.floatBitsSlot >= 0) seed(globals.floatBitsSlot, rt.floatBitsBody);
    if (globals.bitsFloatSlot >= 0) seed(globals.bitsFloatSlot, rt.bitsFloatBody);
    if (globals.cstringSlot >= 0) seed(globals.cstringSlot, rt.cstringBody);
    if (globals.bufferSlot >= 0) seed(globals.bufferSlot, rt.bufferBody);
    if (globals.bufferPtrAtSlot >= 0) seed(globals.bufferPtrAtSlot, rt.bufferPtrAtBody);
    if (globals.cstrSlot >= 0) seed(globals.cstrSlot, rt.cstrBody);
    if (globals.cstrSourceSlot >= 0) seed(globals.cstrSourceSlot, rt.cstrSourceBody);
    if (globals.byteLenSlot >= 0) seed(globals.byteLenSlot, rt.byteLenBody);
    if (globals.loadByteSlot >= 0) seed(globals.loadByteSlot, rt.loadByteBody);
    if (globals.storeByteSlot >= 0) seed(globals.storeByteSlot, rt.storeByteBody);
    if (globals.intToPtrSlot >= 0) seed(globals.intToPtrSlot, rt.intToPtrBody);
    if (globals.ptrToIntSlot >= 0) seed(globals.ptrToIntSlot, rt.ptrToIntBody);
    if (globals.freeSlot >= 0) seed(globals.freeSlot, rt.freeBody);
    if (globals.arenaMarkSlot >= 0) seed(globals.arenaMarkSlot, rt.arenaMarkBody);
    if (globals.arenaReleaseSlot >= 0) seed(globals.arenaReleaseSlot, rt.arenaReleaseBody);
    if (globals.setClassSlot >= 0) seed(globals.setClassSlot, rt.setClassBody);
    if (globals.chrSlot >= 0) seed(globals.chrSlot, rt.chrBody);
    if (globals.rangeSlot >= 0) seed(globals.rangeSlot, rt.rangeBody);
    if (globals.rangeFnSlot >= 0) seed(globals.rangeFnSlot, rt.rangeFnBody);
    if (globals.errorSlot >= 0) seed(globals.errorSlot, rt.errorBody);
    if (globals.isErrorSlot >= 0) seed(globals.isErrorSlot, rt.isErrorBody);
    if (globals.dollarIsErrorSlot >= 0) seed(globals.dollarIsErrorSlot, rt.isErrorBody);
    if (globals.nonNullSlot >= 0) seed(globals.nonNullSlot, rt.nonNullBody);
    if (globals.assertSlot >= 0) seed(globals.assertSlot, rt.assertBody);
    if (globals.assertEqSlot >= 0) seed(globals.assertEqSlot, rt.assertEqBody);
    if (globals.pcallSlot >= 0) seed(globals.pcallSlot, rt.pcallBody);
    if (globals.panicSlot >= 0) seed(globals.panicSlot, rt.panicBody);
    if (globals.reprSlot >= 0) seed(globals.reprSlot, rt.reprBody);
    if (globals.argsSlot >= 0) seed(globals.argsSlot, rt.argsBody);
    if (globals.timeSlot >= 0) seed(globals.timeSlot, rt.timeBody);
    if (globals.platformSlot >= 0) seed(globals.platformSlot, rt.platformBody);
    if (globals.archSlot >= 0) seed(globals.archSlot, rt.archBody);
    if (globals.memSizeSlot >= 0) seed(globals.memSizeSlot, rt.memSizeBody);
    if (globals.clockSlot >= 0) seed(globals.clockSlot, rt.clockBody);
    if (globals.inputSlot >= 0) seed(globals.inputSlot, rt.inputBody);
    if (globals.exitSlot >= 0) seed(globals.exitSlot, rt.exitBody);
    if (globals.writeSlot >= 0) seed(globals.writeSlot, rt.writeBody);
    if (globals.eprintSlot >= 0) seed(globals.eprintSlot, rt.eprintBody);
    if (globals.randomSlot >= 0) seed(globals.randomSlot, rt.randomBody);
    if (globals.seedSlot >= 0) seed(globals.seedSlot, rt.seedBody);
    if (globals.randomBytesSlot >= 0) seed(globals.randomBytesSlot, rt.randomBytesBody);
    if (globals.cErrnoSlot >= 0) seed(globals.cErrnoSlot, rt.cErrnoBody);
    if (globals.cSetErrnoSlot >= 0) seed(globals.cSetErrnoSlot, rt.cSetErrnoBody);

    if (globals.intSlot >= 0) seed(globals.intSlot, rt.intBody);
    if (globals.floatSlot >= 0) seed(globals.floatSlot, rt.floatBody);
    if (globals.boolSlot >= 0) seed(globals.boolSlot, rt.boolBody);
    for (std::size_t i = 0; i < kMathNameCount; ++i) {
      if (globals.mathSlots[i] >= 0) seed(globals.mathSlots[i], rt.math[i].body);
    }
    if (globals.powSlot >= 0) seed(globals.powSlot, rt.powBody);
    if (globals.doubleSlot >= 0) seed(globals.doubleSlot, rt.doubleBody);
    for (const ExternThunk& thunk : globals.externs) seed(thunk.globalSlot, thunk.body);
  }
  if (globals.argsSlot >= 0) {
    e.strUoff(19, kGlobalsBase,
              static_cast<std::uint32_t>(kSlotSize * globals.argsArgcSlot + kSlotPayload));
    e.strUoff(20, kGlobalsBase,
              static_cast<std::uint32_t>(kSlotSize * globals.argsArgvSlot + kSlotPayload));
  }
  e.bl(program);
  e.movz(0, 0);
  if (globalsFrame != 0) adjustStack(e, globalsFrame, true);
  e.ldpPost(27, 28, 31, 2);
  e.ldpPost(25, 26, 31, 2);
  e.ldpPost(23, 24, 31, 2);
  e.ldpPost(21, 22, 31, 2);
  e.ldpPost(19, 20, 31, 2);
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

Arm64Image lowerArm64Program(const Bytecode& proto, const DebugSource& debug,
                             const std::string& platform) {
  // A caller that names no target (a unit test building an image for the
  // machine it runs on) gets the host's C library, not the fallback: `int(text)`
  // reads errno after `strtoll`, and macOS spells that accessor `__error` where
  // glibc says `__errno_location`. Naming the wrong one leaves the image with
  // an undefined libSystem symbol, and dyld refuses to start it.
  const std::string& targetPlatform =
      platform.empty() || platform == "unknown" ? std::string(hostPlatformName()) : platform;
  // A library build wraps each `export fn` in a C entry point, which the arm64
  // emitter does not write yet. Rejecting it here is what keeps `--emit-object`
  // from handing C an object whose only entry point is `main`.
  if (!proto.exportedFns.empty()) {
    throw LoweringError("arm64: export fn '" + proto.exportedFns.front().name +
                        "' has no C entry point yet");
  }
  GlobalPlan globals = collectGlobals(proto);
  // The position slots sit after every user global. The table is zeroed and
  // `oskel_fail` reads the payload, so neither needs a seed.
  if (!debug.path.empty()) {
    globals.sourceLineSlot = globals.count++;
    globals.sourceColSlot = globals.count++;
    globals.traceTopSlot = globals.count++;
    globals.traceRingSlot = globals.count++;
    globals.traceFramesSlot = globals.count;
    globals.count += kTraceFrameCount * 2;  // 32 bytes per record, 16 per slot
  }
  // `pcall`'s handler record lives in a hidden global so the error sink can
  // find the innermost handler from a plain call. The slot exists only when the
  // program reads `pcall`, so every other image keeps its bytes.
  int pcallRecordSlot = -1;
  if (globals.pcallSlot >= 0) pcallRecordSlot = globals.count++;
  // `args()` reads the `(argc, argv)` `main` received. The two hidden globals
  // exist only for a program that reads the name, so every other image keeps
  // its table and its bytes.
  if (globals.argsSlot >= 0) {
    globals.argsArgcSlot = globals.count++;
    globals.argsArgvSlot = globals.count++;
  }
  // `clock()`'s origin: one hidden slot, reserved only when the program reads
  // the name, so every other image keeps its table and its bytes.
  if (globals.clockSlot >= 0) globals.clockOriginSlot = globals.count++;
  // `random()`/`seed()`'s state pointer: one hidden slot, reserved only when the
  // program reads one of the two names, so every other image keeps its table.
  if (globals.randomSlot >= 0 || globals.seedSlot >= 0) {
    globals.randomStateSlot = globals.count++;
  }
  if (globals.count > kMaxFileRegisters + 1) {
    throw LoweringError("arm64: too many globals for the table");
  }

  Encoder e;
  Runtime rt;
  rt.errnoAccessor = targetPlatform == "macos" ? "__error" : "__errno_location";
  // CLOCK_MONOTONIC: a different number in each C library, the same clock.
  rt.clockId = targetPlatform == "macos" ? 6 : 1;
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
  rt.powOp = e.newLabel();
  rt.band = e.newLabel();
  rt.bor = e.newLabel();
  rt.bxor = e.newLabel();
  rt.shl = e.newLabel();
  rt.shr = e.newLabel();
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
  rt.rangeBody = e.newLabel();
  rt.rangeFnBody = e.newLabel();
  rt.rangeStr = e.newLabel();
  rt.errorBody = e.newLabel();
  rt.isErrorBody = e.newLabel();
  rt.nonNullBody = e.newLabel();
  rt.assertBody = e.newLabel();
  rt.assertEqBody = e.newLabel();
  rt.pcallBody = e.newLabel();
  rt.panicBody = e.newLabel();
  rt.reprBody = e.newLabel();
  rt.argsBody = e.newLabel();
  rt.argsFrom = e.newLabel();
  rt.timeBody = e.newLabel();
  rt.platformBody = e.newLabel();
  rt.archBody = e.newLabel();
  rt.memSizeBody = e.newLabel();
  rt.clockBody = e.newLabel();
  rt.monotonic = e.newLabel();
  rt.inputBody = e.newLabel();
  rt.readLine = e.newLabel();
  rt.exitBody = e.newLabel();
  rt.writeBody = e.newLabel();
  rt.eprintBody = e.newLabel();
  rt.randomState = e.newLabel();
  rt.randomNext = e.newLabel();
  rt.randomTwist = e.newLabel();
  rt.randomSeedFn = e.newLabel();
  rt.randomBody = e.newLabel();
  rt.seedBody = e.newLabel();
  rt.randomBytesBody = e.newLabel();
  rt.cErrnoBody = e.newLabel();
  rt.cSetErrnoBody = e.newLabel();
  rt.doubleBitsBody = e.newLabel();
  rt.bitsDoubleBody = e.newLabel();
  rt.floatBitsBody = e.newLabel();
  rt.bitsFloatBody = e.newLabel();
  rt.cstringBody = e.newLabel();
  rt.bufferBody = e.newLabel();
  rt.bufferPtrAtBody = e.newLabel();
  rt.cstrBody = e.newLabel();
  rt.cstrSourceBody = e.newLabel();
  rt.byteLenBody = e.newLabel();
  rt.loadByteBody = e.newLabel();
  rt.storeByteBody = e.newLabel();
  rt.intToPtrBody = e.newLabel();
  rt.ptrToIntBody = e.newLabel();
  rt.freeBody = e.newLabel();
  rt.arenaMarkBody = e.newLabel();
  rt.arenaReleaseBody = e.newLabel();
  rt.setClassBody = e.newLabel();
  rt.bindMethod = e.newLabel();

  rt.intBody = e.newLabel();
  rt.floatBody = e.newLabel();
  rt.boolBody = e.newLabel();
  for (const char* name : kMathNames) {
    MathBuiltin entry;
    entry.name = name;
    entry.shape = mathShapeOf(name);
    entry.body = e.newLabel();
    rt.math.push_back(entry);
  }
  rt.math[static_cast<std::size_t>(MathShape::Log)].host = "log";
  rt.math[static_cast<std::size_t>(MathShape::Exp)].host = "exp";
  rt.math[static_cast<std::size_t>(MathShape::Sin)].host = "sin";
  rt.math[static_cast<std::size_t>(MathShape::Cos)].host = "cos";
  rt.math[static_cast<std::size_t>(MathShape::Tan)].host = "tan";
  rt.powBody = e.newLabel();
  rt.doubleBody = e.newLabel();
  rt.typeNameOf = e.newLabel();

  std::vector<Blob> blobs;
  rt.notCallable =
      addStringMessage(e, blobs, std::string(native::messages::kCannotCallAValueOfType) + " '");
  rt.badArith = addMessage(e, blobs, "arm64: unsupported operand types");
  rt.opFailPrefix = addStringMessage(e, blobs, "unsupported operand types for '");
  rt.opFailMid = addStringMessage(e, blobs, "': '");
  rt.opFailAnd = addStringMessage(e, blobs, "' and '");
  rt.opFailQuote = addStringMessage(e, blobs, "'");
  rt.cmpFailPrefix = addStringMessage(e, blobs, "cannot compare '");
  rt.cmpFailMid = addStringMessage(e, blobs, "' with '");
  rt.shiftRange = addMessage(e, blobs, native::messages::kShiftCountMustBeBetween0And63);
  rt.symPlus = addStringMessage(e, blobs, "+");
  rt.symMinus = addStringMessage(e, blobs, "-");
  rt.symStar = addStringMessage(e, blobs, "*");
  rt.symSlash = addStringMessage(e, blobs, "/");
  rt.symPercent = addStringMessage(e, blobs, "%");
  rt.symStarStar = addStringMessage(e, blobs, "**");
  rt.symAmp = addStringMessage(e, blobs, "&");
  rt.symPipe = addStringMessage(e, blobs, "|");
  rt.symCaret = addStringMessage(e, blobs, "^");
  rt.symShl = addStringMessage(e, blobs, "<<");
  rt.symShr = addStringMessage(e, blobs, ">>");
  rt.symLt = addStringMessage(e, blobs, "<");
  rt.symLte = addStringMessage(e, blobs, "<=");
  rt.symGt = addStringMessage(e, blobs, ">");
  rt.symGte = addStringMessage(e, blobs, ">=");
  rt.divZero = addMessage(e, blobs, native::messages::kDivisionByZero);
  rt.undefinedVar = addMessage(e, blobs, "arm64: undefined variable");
  rt.printBad = addMessage(e, blobs, "arm64: print cannot render this value yet");
  rt.toStrBad = addMessage(e, blobs, "arm64: str cannot convert this value yet");
  rt.sliceNotSliceable = addMessage(e, blobs, "arm64: cannot slice this value");
  rt.sliceStartInt = addMessage(e, blobs, "slice start must be an integer");
  rt.sliceEndInt = addMessage(e, blobs, "slice end must be an integer");
  rt.sliceStepInt = addMessage(e, blobs, "slice step must be an integer");
  rt.sliceStepZero = addMessage(e, blobs, "slice step must not be zero");
  rt.sliceArity = addMessage(e, blobs, "slice expects 4 arguments");
  // The three fragments travel through `concat` as values, so they are
  // AotString blobs; the two whole sentences go straight to `fail`.
  rt.badInPrefix = addStringMessage(e, blobs, "operator 'in' is not supported for '");
  rt.badInMid = addStringMessage(e, blobs, "' and '");
  rt.badInTail = addStringMessage(e, blobs, "'");
  rt.strMembershipOperand = addMessage(e, blobs, "string membership requires a string operand");
  rt.rangeIntType = addMessage(e, blobs, "range membership requires an integer");
  rt.unaryTypePrefix = addStringMessage(e, blobs, "unsupported unary operator for type '");
  rt.insertRangePrefix = addStringMessage(e, blobs, "insert() index out of range (length ");
  rt.removeAtRangePrefix = addStringMessage(e, blobs, "removeAt() index out of range (length ");
  rt.closeParen = addStringMessage(e, blobs, ")");
  rt.rangeTooLarge = addMessage(e, blobs, "range is too large to convert to an array");
  rt.concatExpectsArray = addMessage(e, blobs, "concat() expects an array");
  rt.mergeExpectsMap = addMessage(e, blobs, "merge() expects a map");
  rt.reduceEmpty = addMessage(e, blobs, "reduce() of an empty array needs an initial value");
  rt.sumExpectsNumbers = addMessage(e, blobs, native::messages::kSumExpectsAnArrayOfNumbers);
  rt.sortComparatorBool = addMessage(e, blobs, native::messages::kSortComparatorMustReturnABool);
  rt.indexFail = addStringMessage(e, blobs, "cannot index a value of type '");
  rt.assignIndexFail = addStringMessage(e, blobs, "cannot assign to an index of a value of type '");
  rt.setFieldFail = addStringMessage(e, blobs, "cannot set a field on a value of type '");
  rt.iterateFail = addStringMessage(e, blobs, "cannot iterate over a value of type '");
  rt.typeOpen = addStringMessage(e, blobs, "type '");
  rt.hasNoMember = addStringMessage(e, blobs, "' has no member '");
  rt.quoteClose = addStringMessage(e, blobs, "'");
  rt.arrayIndexOpen = addStringMessage(e, blobs, "array index ");
  rt.stringIndexOpen = addStringMessage(e, blobs, "string index ");
  rt.outOfRangeMid = addStringMessage(e, blobs, " out of range (length ");
  rt.lenMember = addMessage(e, blobs, "length");
  rt.indexTypeFail = addMessage(e, blobs, "array index must be an integer");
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
  // The bit casts' messages are interned only for the names the program reads.
  if (globals.doubleBitsSlot >= 0) {
    rt.doubleBitsArity = addMessage(e, blobs, "doubleBits() expects 1 argument");
    rt.doubleBitsTypePrefix =
        addStringMessage(e, blobs, "doubleBits() expects a float or double argument, got '");
  }
  if (globals.bitsDoubleSlot >= 0) {
    rt.bitsDoubleArity = addMessage(e, blobs, "bitsDouble() expects 1 argument");
    rt.bitsDoubleTypePrefix =
        addStringMessage(e, blobs, "bitsDouble() expects an integer argument, got '");
  }
  if (globals.floatBitsSlot >= 0) {
    rt.floatBitsArity = addMessage(e, blobs, "floatBits() expects 1 argument");
    rt.floatBitsTypePrefix =
        addStringMessage(e, blobs, "floatBits() expects a float or double argument, got '");
  }
  if (globals.bitsFloatSlot >= 0) {
    rt.bitsFloatArity = addMessage(e, blobs, "bitsFloat() expects 1 argument");
    rt.bitsFloatTypePrefix =
        addStringMessage(e, blobs, "bitsFloat() expects an integer argument, got '");
  }
  // The pointer builtins: one arity sentence and one `, got '<type>'` prefix
  // per builtin, the sentences they share, and the bounds messages whose index
  // travels at run time. The text comes from `native/messages.h`, so an engine
  // never types a second copy of it.
  const auto typePrefix = [&](const char* sentence) {
    return addStringMessage(e, blobs, std::string(sentence) + ", got '");
  };
  if (globals.cstringSlot >= 0) {
    rt.cstringArity = addMessage(e, blobs, native::messages::kCstringExpects1Argument);
    rt.cstringTypePrefix = typePrefix(native::messages::kCstringExpectsAStringArgument);
  }
  if (globals.bufferSlot >= 0) {
    rt.bufferArity = addMessage(e, blobs, native::messages::kBufferExpects1Argument);
    rt.bufferSizePrefix = typePrefix(native::messages::kBufferExpectsAnIntegerSize);
    rt.bufferNegative = addMessage(e, blobs, native::messages::kBufferSizeMustNotBeNegative);
  }
  if (globals.bufferPtrAtSlot >= 0) {
    rt.bufferPtrAtArity = addMessage(e, blobs, native::messages::kBufferPtrAtExpects2Arguments);
    rt.bufferPtrAtValuePrefix = typePrefix(native::messages::kBufferPtrAtExpectsAPointerValue);
    rt.bufferPtrAtOffsetPrefix = typePrefix(native::messages::kBufferPtrAtExpectsAnIntegerOffset);
    rt.bufferPtrAtNeedsBuffer = addMessage(e, blobs, native::messages::kBufferPtrAtNeedsABuffer);
    rt.bufferPtrAtRange = addMessage(e, blobs, native::messages::kBufferPtrAtOffsetIsOutOfRange);
    rt.bufferPtrAtFreed =
        addMessage(e, blobs, native::messages::kBufferPtrAtUsedAPointerAfterItWasFreed);
  }
  if (globals.cstrSlot >= 0) {
    rt.cstrArity = addMessage(e, blobs, native::messages::kCstrExpects1Argument);
    rt.cstrTypePrefix = typePrefix(native::messages::kCstrExpectsAPointerArgument);
    rt.cstrFreed = addMessage(e, blobs, native::messages::kCstrUsedAPointerAfterItWasFreed);
  }
  if (globals.cstrSourceSlot >= 0) {
    rt.cstrSourceArity = addMessage(e, blobs, native::messages::kCstrSourceExpects1Argument);
    rt.cstrSourceTypePrefix = typePrefix(native::messages::kCstrSourceExpectsACstring);
    rt.cstrSourceFreed =
        addMessage(e, blobs, native::messages::kCstrSourceUsedAPointerAfterItWasFreed);
  }
  if (globals.byteLenSlot >= 0) {
    rt.byteLenArity = addMessage(e, blobs, native::messages::kByteLenExpects1Argument);
    rt.byteLenTypePrefix = typePrefix(native::messages::kByteLenExpectsAPointerArgument);
    rt.byteLenFreed = addMessage(e, blobs, native::messages::kByteLenUsedAPointerAfterItWasFreed);
  }
  if (globals.loadByteSlot >= 0) {
    rt.loadByteArity = addMessage(e, blobs, native::messages::kLoadByteExpects2Arguments);
    rt.loadByteValuePrefix = typePrefix(native::messages::kLoadByteExpectsAPointerValue);
    rt.loadByteIndexPrefix = typePrefix(native::messages::kLoadByteExpectsAnIntegerIndex);
    rt.loadByteNeedsBuffer = addMessage(e, blobs, native::messages::kLoadByteNeedsACstringOrBuffer);
    rt.loadByteIndexFragment = addStringMessage(e, blobs, native::messages::kLoadByteIndexFragment);
    rt.loadByteRangeSuffix = addStringMessage(e, blobs, native::messages::kIsOutOfRangeFragment);
    rt.loadByteFreed = addMessage(e, blobs, native::messages::kLoadByteUsedAPointerAfterItWasFreed);
  }
  if (globals.storeByteSlot >= 0) {
    rt.storeByteArity = addMessage(e, blobs, native::messages::kStoreByteExpects3Arguments);
    rt.storeByteValuePrefix = typePrefix(native::messages::kStoreByteExpectsAPointerValue);
    rt.storeByteIndexPrefix = typePrefix(native::messages::kStoreByteExpectsAnIntegerIndex);
    rt.storeByteBytePrefix = typePrefix(native::messages::kStoreByteExpectsAnIntegerByte);
    rt.storeByteNeedsBuffer =
        addMessage(e, blobs, native::messages::kStoreByteNeedsABufferACstringIsReadOnly);
    rt.storeByteIndexFragment =
        addStringMessage(e, blobs, native::messages::kStoreByteIndexFragment);
    rt.storeByteRangeSuffix = addStringMessage(e, blobs, native::messages::kIsOutOfRangeFragment);
    rt.storeByteByteRange = addMessage(e, blobs, native::messages::kStoreByteByteMustBeIn0255);
    rt.storeByteFreed =
        addMessage(e, blobs, native::messages::kStoreByteUsedAPointerAfterItWasFreed);
  }
  if (globals.intToPtrSlot >= 0) {
    rt.intToPtrArity = addMessage(e, blobs, native::messages::kIntToPtrExpects1Argument);
    rt.intToPtrPrefix = typePrefix(native::messages::kIntToPtrExpectsAnIntegerToken);
  }
  if (globals.ptrToIntSlot >= 0) {
    rt.ptrToIntArity = addMessage(e, blobs, native::messages::kPtrToIntExpects1Argument);
    rt.ptrToIntPrefix = typePrefix(native::messages::kPtrToIntExpectsAPointerArgument);
    rt.ptrToIntFreed = addMessage(e, blobs, native::messages::kPtrToIntUsedAPointerAfterItWasFreed);
  }
  if (globals.arenaMarkSlot >= 0)
    rt.arenaMarkArity = addMessage(e, blobs, native::messages::kArenaMarkExpects0Arguments);
  if (globals.arenaReleaseSlot >= 0) {
    rt.arenaReleaseArity = addMessage(e, blobs, native::messages::kArenaReleaseExpects1Argument);
    rt.arenaReleaseType = typePrefix(native::messages::kArenaReleaseExpectsAnIntegerArgument);
  }
  if (globals.setClassSlot >= 0) {
    rt.setClassArity = addMessage(e, blobs, native::messages::kSetClassExpects3Arguments);
    rt.setClassMapPrefix = typePrefix(native::messages::kSetClassExpectsAMapInstance);
    rt.setClassNamePrefix = typePrefix(native::messages::kSetClassExpectsAClassNameString);
    rt.setClassMethodsPrefix = typePrefix(native::messages::kSetClassExpectsAMethodMap);
    rt.classFieldOpen = addStringMessage(e, blobs, "class '");
    rt.hasNoField = addStringMessage(e, blobs, native::messages::kHasNoField);
  }
  if (globals.freeSlot >= 0) {
    rt.freeArity = addMessage(e, blobs, native::messages::kFreeExpects1Argument);
    rt.freeTypePrefix = typePrefix(native::messages::kFreeExpectsAPointer);
    rt.freeFreed = addMessage(e, blobs, native::messages::kFreeUsedAPointerAfterItWasFreed);
  }
  rt.lenBadTypePrefix = addStringMessage(e, blobs, "len() is not defined for values of type '");
  rt.ordTypePrefix = addStringMessage(e, blobs, "ord() expects a string argument, got '");
  rt.chrTypePrefix = addStringMessage(e, blobs, "chr() expects an integer argument, got '");
  rt.typeTail = addStringMessage(e, blobs, "'");
  // `std.math`'s messages are interned only for the names the program reads, so
  // an image without them keeps its blobs (and its bytes) as before.
  for (std::size_t i = 0; i < kMathNameCount; ++i) {
    if (globals.mathSlots[i] < 0) continue;
    MathBuiltin& entry = rt.math[i];
    entry.arity = addMessage(e, blobs, std::string(entry.name) + "() expects 1 argument");
    entry.typePrefix =
        addStringMessage(e, blobs, std::string(entry.name) + "() expects a number argument, got '");
  }
  if (globals.powSlot >= 0) {
    rt.powArity = addMessage(e, blobs, "pow() expects 2 arguments");
    rt.powTypePrefix = addStringMessage(e, blobs, "pow() expects a number argument, got '");
  }
  if (globals.doubleSlot >= 0) {
    rt.doubleArity = addMessage(e, blobs, "double() expects 1 argument");
    rt.doubleTypePrefix = addStringMessage(e, blobs, native::messages::kCannotConvert);
    rt.doubleTail = addStringMessage(e, blobs, "' to double");
    rt.doubleNonFiniteTail = addStringMessage(
        e, blobs, std::string("' to double") + native::messages::kUseInfInfOrNanFragment);
    rt.doubleEmpty = addMessage(e, blobs, "cannot convert an empty string to double");
    rt.infText = addString(e, blobs, "inf");
    rt.infinityText = addString(e, blobs, "infinity");
    rt.nanText = addString(e, blobs, "nan");
  }
  if (globals.panicSlot >= 0) {
    rt.panicArity = addMessage(e, blobs, "panic() expects between 0 and 1 arguments");
    rt.panicWord = addMessage(e, blobs, "panic");
  }
  if (globals.mathSlots[static_cast<std::size_t>(MathShape::Sqrt)] >= 0)
    rt.sqrtNegative = addMessage(e, blobs, native::messages::kSqrtOfANegativeNumber);
  if (globals.mathSlots[static_cast<std::size_t>(MathShape::Log)] >= 0)
    rt.logNonPositive = addMessage(e, blobs, native::messages::kLogOfANonPositiveNumber);
  rt.ordSingleChar = addMessage(e, blobs, native::messages::kOrdExpectsASingleCharacter);
  rt.chrOutOfRange = addMessage(e, blobs, native::messages::kChrCodePointOutOfRange);
  rt.chrSurrogate = addMessage(e, blobs, native::messages::kChrCodePointIsASurrogate);
  rt.rangeArity = addMessage(e, blobs, "$range() expects 3 arguments");
  rt.rangeBounds = addMessage(e, blobs, native::messages::kRangeBoundsMustBeIntegers);
  rt.rangeFnArity = addMessage(e, blobs, "range() expects between 1 and 2 arguments");
  rt.rangeFnStart = addStringMessage(e, blobs, "range() expects an integer start, got '");
  rt.rangeFnEnd = addStringMessage(e, blobs, "range() expects an integer end, got '");
  rt.oomText = addMessage(e, blobs, "out of memory");
  rt.errorArity = addMessage(e, blobs, "error() expects between 1 and 2 arguments");
  rt.errorCodeType = addStringMessage(
      e, blobs, std::string(native::messages::kErrorExpectsAnIntegerCode) + ", got '");
  rt.isErrorArity = addMessage(e, blobs, "isError() expects 1 argument");
  rt.nonNullArity = addMessage(e, blobs, "$nonNull() expects 1 argument");
  rt.nonNullFailed = addMessage(e, blobs, native::messages::kUnexpectedNilNonNullAssertionFailed);
  rt.assertArity = addMessage(e, blobs, "assert() expects between 1 and 2 arguments");
  rt.assertFailed = addMessage(e, blobs, native::messages::kAssertionFailed);
  rt.reprArity = addMessage(e, blobs, "repr() expects 1 argument");
  const Encoder::Label rangeDots = addString(e, blobs, "..");
  const Encoder::Label rangeEquals = addString(e, blobs, "=");

  rt.intArity = addMessage(e, blobs, "int() expects 1 argument");
  rt.floatArity = addMessage(e, blobs, "float() expects 1 argument");
  rt.boolArity = addMessage(e, blobs, "bool() expects 1 argument");
  rt.cannotConvertPrefix = addStringMessage(e, blobs, native::messages::kCannotConvert);
  rt.toIntTail = addStringMessage(e, blobs, "' to int");
  rt.toFloatTail = addStringMessage(e, blobs, "' to float");
  rt.toFloatRangeTail = addStringMessage(e, blobs, "' to float (out of range)");
  rt.toFloatSpellingTail = addStringMessage(
      e, blobs, std::string("' to float") + native::messages::kUseInfInfOrNanFragment);
  rt.emptyToInt = addMessage(e, blobs, native::messages::kCannotConvertAnEmptyStringToInt);
  rt.emptyToFloat = addMessage(e, blobs, "cannot convert an empty string to float");
  rt.nonFiniteToInt = addMessage(e, blobs, native::messages::kCannotConvertANonFiniteFloatToInt);
  rt.intOutOfRange = addMessage(e, blobs, native::messages::kFloatIsOutOfTheIntegerRange);
  // The parse pair scans a numeric prefix and hands it to `strtoll`/`strtod`,
  // so its bodies and their sentences exist only for a program that names them.
  const bool usesParseIntAt = chunkMentions(proto, "parseIntAt");
  const bool usesParseDoubleAt = chunkMentions(proto, "parseDoubleAt");
  rt.padEndLarge = addMessage(e, blobs, "padEnd() result is too large");
  if (usesParseIntAt) {
    rt.parseIntAtOutOfRange = addMessage(e, blobs, native::messages::kParseIntAtOffsetOutOfRange);
    rt.parseIntAtNoDigits = addMessage(e, blobs, native::messages::kParseIntAtNoDigitsAtOffset);
    rt.parseIntAtCannotConvert =
        addMessage(e, blobs, native::messages::kCannotConvertThisStringToInt);
  }
  if (usesParseDoubleAt) {
    rt.parseDoubleAtOutOfRange =
        addMessage(e, blobs, native::messages::kParseDoubleAtOffsetOutOfRange);
    rt.parseDoubleAtNoNumber =
        addMessage(e, blobs, native::messages::kParseDoubleAtNoNumberAtOffset);
    rt.parseDoubleAtCannotConvert =
        addMessage(e, blobs, native::messages::kCannotConvertThisStringToDouble);
  }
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
  rt.mapHas = e.newLabel();
  rt.mapClone = e.newLabel();
  rt.mapSet = e.newLabel();
  rt.mapKey = e.newLabel();
  rt.mapKeyTyped = e.newLabel();
  rt.contains = e.newLabel();
  rt.arrayPush = e.newLabel();
  rt.arrayPop = e.newLabel();
  rt.arrayShift = e.newLabel();
  rt.arrayUnshift = e.newLabel();
  rt.arrayInsert = e.newLabel();
  rt.arrayRemoveAt = e.newLabel();
  rt.arrayClear = e.newLabel();
  rt.arrayIndexOf = e.newLabel();
  rt.arrayJoin = e.newLabel();
  rt.arraySlice = e.newLabel();
  rt.arrayClone = e.newLabel();
  rt.arrayReversed = e.newLabel();
  rt.arrayReverse = e.newLabel();
  rt.arrayConcat = e.newLabel();
  rt.deepEqual = e.newLabel();
  rt.arrayEqual = e.newLabel();
  rt.mapEqual = e.newLabel();
  rt.arrayMap = e.newLabel();
  rt.arrayFilter = e.newLabel();
  rt.arrayEach = e.newLabel();
  rt.arrayFind = e.newLabel();
  rt.arrayAnyAll = e.newLabel();
  rt.arrayReduce = e.newLabel();
  rt.arraySum = e.newLabel();
  rt.arraySort = e.newLabel();
  rt.arraySorted = e.newLabel();
  rt.mapDelete = e.newLabel();
  rt.mapKeys = e.newLabel();
  rt.mapValues = e.newLabel();
  rt.mapEntries = e.newLabel();
  rt.mapClear = e.newLabel();
  rt.mapMerge = e.newLabel();
  rt.rangeToArray = e.newLabel();
  rt.strEq = e.newLabel();
  rt.concat = e.newLabel();
  rt.sbNew = e.newLabel();
  rt.sbAppend = e.newLabel();
  rt.sbFinish = e.newLabel();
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
  rt.strByteAt = e.newLabel();
  rt.strByteIndexOf = e.newLabel();
  rt.strByteSlice = e.newLabel();
  rt.strParseIntAt = e.newLabel();
  rt.strParseDoubleAt = e.newLabel();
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
  if (!globals.externs.empty() || globals.cstrSourceSlot >= 0) {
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

  rt.pcallSlot = pcallRecordSlot;
  if (!debug.path.empty()) {
    rt.sourceLineSlot = globals.sourceLineSlot;
    rt.sourceColSlot = globals.sourceColSlot;
    rt.traceTopSlot = globals.traceTopSlot;
    rt.traceRingSlot = globals.traceRingSlot;
    rt.traceFramesSlot = globals.traceFramesSlot;
    rt.traceHeader = addMessage(e, blobs, "stack trace:\n");
    rt.traceAt = addMessage(e, blobs, "  at ");
    rt.traceOpen = addMessage(e, blobs, " (");
    rt.traceClose = addMessage(e, blobs, ")\n");
    rt.traceMoreOpen = addMessage(e, blobs, "  ... ");
    rt.traceMoreClose = addMessage(e, blobs, " more ...\n");
    rt.textOskelPrefix = addMessage(e, blobs, "oskel: ");
    rt.textColon = addMessage(e, blobs, ":");
    rt.textPositionTail = addMessage(e, blobs, ": ");
    rt.textNewline = addMessage(e, blobs, "\n");
    rt.textPath = addMessage(e, blobs, debug.path);
  }

  const std::size_t writeCall = emitWrite(e, rt.write);
  const std::size_t exitCall = emitExit(e, rt.exit);
  emitFail(e, rt);
  const Message got = addMessage(e, blobs, ", got ");
  // A `pcall` handler observes the sentence as a value, so the fragment needs an
  // `AotString` form too -- interned only for a program that can catch.
  const Message gotString =
      rt.pcallSlot >= 0 ? addStringMessage(e, blobs, ", got ") : Message{};
  emitArityFail(e, rt, got, gotString);
  emitNumericBinary(e, rt.add, rt, rt.symPlus, addOp, [](Encoder& e) { e.fadd(0, 0, 1); });
  emitNumericBinary(e, rt.sub, rt, rt.symMinus, subOp, [](Encoder& e) { e.fsub(0, 0, 1); });
  emitNumericBinary(e, rt.mul, rt, rt.symStar, mulOp, [](Encoder& e) { e.fmul(0, 0, 1); });
  emitDiv(e, rt, rt.symSlash);
  const std::size_t fmodCall = emitMod(e, rt, rt.symPercent);
  if (usesPowerOperator(proto)) rt.powOpCall = emitPow(e, rt);
  emitIntBinary(e, rt.band, rt, rt.symAmp, [](Encoder& e) { e.andReg(1, 1, 3); });
  emitIntBinary(e, rt.bor, rt, rt.symPipe, [](Encoder& e) { e.orrReg(1, 1, 3); });
  emitIntBinary(e, rt.bxor, rt, rt.symCaret, [](Encoder& e) { e.eorReg(1, 1, 3); });
  emitShift(e, rt.shl, rt, rt.symShl, [](Encoder& e) { e.lslv(1, 1, 3); });
  emitShift(e, rt.shr, rt, rt.symShr, [](Encoder& e) { e.asrv(1, 1, 3); });
  emitEquality(e, rt.eq, rt, Encoder::Eq, 1);
  emitEquality(e, rt.neq, rt, Encoder::Ne, 0);
  emitCompare(e, rt.lt, rt, Encoder::Lt);
  emitCompare(e, rt.lte, rt, Encoder::Le);
  emitCompare(e, rt.gt, rt, Encoder::Gt);
  emitCompare(e, rt.gte, rt, Encoder::Ge);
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
  emitMapHas(e, rt.mapHas, rt.strEq);
  emitMapClone(e, rt.mapClone, rt);
  emitMapSet(e, rt.mapSet, rt.strEq, rt.mapGrow);
  const Encoder::Label mapKeyEscape = addString(e, blobs, "\x01s");
  emitMapKeyLiteral(e, rt, rt.mapKey, mapKeyEscape);
  rt.keyTypedNil = addStringMessage(e, blobs,
                                    std::string("\x01"
                                                "n"));
  rt.keyTypedFalse = addStringMessage(e, blobs,
                                      std::string("\x01"
                                                  "b0"));
  rt.keyTypedTrue = addStringMessage(e, blobs,
                                     std::string("\x01"
                                                 "b1"));
  rt.keyTypedInt = addStringMessage(e, blobs,
                                    std::string("\x01"
                                                "i"));
  rt.keyTypedFloat = addStringMessage(e, blobs,
                                      std::string("\x01"
                                                  "f"));
  rt.keyTypedDouble = addStringMessage(e, blobs,
                                       std::string("\x01"
                                                   "d"));
  rt.keyTypedOther = addStringMessage(e, blobs,
                                      std::string("\x01"
                                                  "o"));
  rt.keyTypedColon = addStringMessage(e, blobs, std::string(":"));
  emitMapKeyTyped(e, rt, rt.mapKeyTyped, mapKeyEscape);
  emitContains(e, rt.contains, rt);
  emitArrayPush(e, rt.arrayPush, rt);
  emitArrayPop(e, rt.arrayPop);
  emitArrayShift(e, rt.arrayShift);
  emitArrayUnshift(e, rt.arrayUnshift, rt);
  emitArrayInsert(e, rt.arrayInsert, rt);
  emitArrayRemoveAt(e, rt.arrayRemoveAt, rt);
  emitArrayClear(e, rt.arrayClear);
  emitArrayIndexOf(e, rt.arrayIndexOf, rt);
  emitArrayJoin(e, rt.arrayJoin, rt);
  emitArraySlice(e, rt.arraySlice, rt);
  emitArrayClone(e, rt.arrayClone, rt);
  emitArrayReversed(e, rt.arrayReversed, rt);
  emitArrayReverse(e, rt.arrayReverse);
  emitArrayConcat(e, rt.arrayConcat, rt);
  emitDeepEqual(e, rt.deepEqual, rt);
  emitArrayEqual(e, rt.arrayEqual, rt);
  emitMapEqual(e, rt.mapEqual, rt);
  emitArrayMap(e, rt.arrayMap, rt);
  emitArraySum(e, rt.arraySum, rt);
  emitArraySort(e, rt.arraySort, rt, 0, rt.sortComparatorBool);
  emitArraySort(e, rt.arraySorted, rt, 1, rt.sortComparatorBool);
  emitArrayFilter(e, rt.arrayFilter, rt);
  emitArrayEach(e, rt.arrayEach, rt);
  emitArrayFind(e, rt.arrayFind, rt);
  emitArrayAnyAll(e, rt.arrayAnyAll, rt);
  emitArrayReduce(e, rt.arrayReduce, rt, rt.reduceEmpty);
  emitMapDelete(e, rt.mapDelete, rt);
  emitMapProject(e, rt.mapKeys, rt, 0);
  emitMapProject(e, rt.mapValues, rt, 1);
  emitMapProject(e, rt.mapEntries, rt, 2);
  emitMapClear(e, rt.mapClear);
  emitMapMerge(e, rt.mapMerge, rt);
  emitRangeToArray(e, rt.rangeToArray, rt, rt.rangeTooLarge);
  const std::size_t concatMalloc = emitConcat(e, rt.concat);
  const BuilderCalls sbNewCalls = emitSbNew(e, rt.sbNew);
  const BuilderCalls sbAppendCalls = emitSbAppend(e, rt.sbAppend);
  const BuilderCalls sbFinishCalls = emitSbFinish(e, rt.sbFinish);
  emitUtf8Length(e, rt.utf8Length);
  const std::size_t stringIndexMalloc = emitStringIndex(e, rt.stringIndex, rt, rt.utf8Length);
  const std::size_t stringStepMalloc = emitStringStep(e, rt.stringStep);
  emitStringCompare(e, rt.stringCompare);
  rt.repeatNegative = addMessage(e, blobs, "repeat count cannot be negative");
  rt.repeatLarge = addMessage(e, blobs, "repeat result is too large");
  emitStrFindFrom(e, rt.strFindFrom);
  emitStrFind(e, rt.strFind, rt.strFindFrom);
  emitStringContains(e, rt, rt.strContains);
  emitStringAffix(e, rt.strStartsWith, false);
  emitStringAffix(e, rt.strEndsWith, true);
  emitStringIndexOf(e, rt, rt.strIndexOf);
  rt.byteAtIndexOutOfRange =
      addMessage(e, blobs, std::string(native::messages::kByteAtIndexOutOfRange));
  emitStringByteAt(e, rt, rt.strByteAt);
  rt.byteIndexOfByteInRange =
      addMessage(e, blobs, std::string(native::messages::kByteIndexOfByteMustBeIn0255));
  emitStringByteIndexOf(e, rt, rt.strByteIndexOf);
  emitStringByteSlice(e, rt, rt.strByteSlice);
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
  reprTexts.mapNamedOpen = addString(e, blobs, " { ");
  reprTexts.mapNamedEmpty = addString(e, blobs, " {}");
  reprTexts.mapNamedClose = addString(e, blobs, " }");
  reprTexts.separator = addString(e, blobs, ", ");
  reprTexts.colon = addString(e, blobs, ": ");
  reprTexts.ellipsis = addString(e, blobs, "...");
  reprTexts.ptr = addString(e, blobs, "<ptr>");
  reprTexts.trueText = addString(e, blobs, "true");
  reprTexts.falseText = addString(e, blobs, "false");
  reprTexts.nilText = addString(e, blobs, "nil");
  reprTexts.fnText = addString(e, blobs, "<fn>");
  reprTexts.errorOpen = addString(e, blobs, "error(");
  reprTexts.errorClose = addString(e, blobs, ")");
  const Encoder::Label hexDigits = addString(e, blobs, "0123456789abcdef");
  const std::size_t strFromBufMalloc = emitStrFromBuf(e, rt.strFromBuf);
  std::size_t timeCall = 0;
  std::size_t cErrnoCall = 0;
  std::size_t cSetErrnoCall = 0;
  if (globals.argsSlot >= 0) {
    rt.argsArity = addMessage(e, blobs, "args() expects 0 arguments");
    emitArgsFrom(e, rt);
    emitArgsBuiltin(e, rt, globals.argsArgcSlot, globals.argsArgvSlot);
  }
  if (globals.timeSlot >= 0) {
    rt.timeArity = addMessage(e, blobs, "time() expects 0 arguments");
    timeCall = emitTimeBuiltin(e, rt);
  }
  if (globals.platformSlot >= 0) {
    rt.platformText = addString(e, blobs, platform);
    rt.platformArity = addMessage(e, blobs, "platform() expects 0 arguments");
    emitPlatformBuiltin(e, rt);
  }
  // `arch`, `memSize`, `clock`, `exit`, `write` and `eprint`: the rest of the
  // `Core` catalogue a hosted image can answer, one body each and only for a
  // program that reads the name.
  MemSizeCalls memSizeCalls;
  std::size_t clockCall = 0;
  std::size_t exitBuiltinCall = 0;
  std::size_t readLineCall = 0;
  RandomCalls randomCalls;
  if (globals.archSlot >= 0) {
    rt.archText = addString(e, blobs, archName(Arch::Aarch64));
    rt.archArity = addMessage(e, blobs, "arch() expects 0 arguments");
    emitArchBuiltin(e, rt);
  }
  if (globals.memSizeSlot >= 0) {
    rt.memSizeArity = addMessage(e, blobs, native::messages::kMemSizeExpects0Arguments);
    if (targetPlatform == "macos")
      rt.memSizeName = addMessage(e, blobs, std::string("hw.memsize\0", 10));
    memSizeCalls = emitMemSizeBuiltin(e, rt, targetPlatform == "macos");
  }
  if (globals.clockSlot >= 0) {
    rt.clockArity = addMessage(e, blobs, "clock() expects 0 arguments");
    clockCall = emitMonotonic(e, rt);
    emitClockBuiltin(e, rt, globals.clockOriginSlot);
  }
  if (globals.exitSlot >= 0) {
    rt.exitArity = addMessage(e, blobs, "exit() expects between 0 and 1 arguments");
    rt.exitType = addStringMessage(e, blobs, "exit() expects an integer argument, got '");
    exitBuiltinCall = emitExitBuiltin(e, rt);
  }
  if (globals.writeSlot >= 0) {
    emitWriteBuiltin(e, rt, rt.writeBody, 1, space, newline, false);
  }
  if (globals.eprintSlot >= 0) {
    emitWriteBuiltin(e, rt, rt.eprintBody, 2, space, newline, true);
  }
  if (globals.randomSlot >= 0 || globals.seedSlot >= 0) {
    rt.randomStateSlot = globals.randomStateSlot;
    rt.randomArity = addMessage(e, blobs, "random() expects between 0 and 2 arguments");
    rt.randomType = addStringMessage(e, blobs, "random() expects an integer argument, got '");
    rt.randomHigh = addMessage(e, blobs, native::messages::kRandomBoundMustBePositive);
    rt.randomBounds = addMessage(
        e, blobs, native::messages::kRandomNeedsAnUpperBoundGreaterThanTheLowerBound);
    rt.randomOom = addMessage(e, blobs, native::messages::kOutOfMemory);
    rt.seedArity = addMessage(e, blobs, "seed() expects 1 argument");
    rt.seedType = addStringMessage(e, blobs, "seed() expects an integer argument, got '");
    emitRandomSeedBody(e, rt);
    emitRandomTwistBody(e, rt);
    emitRandomNextBody(e, rt);
    randomCalls = emitRandomStateBody(e, rt);
    emitRandomBuiltin(e, rt);
    emitSeedBuiltin(e, rt);
  }
  // `randomBytes(n)` (`std.crypto`): the platform CSPRNG, one body and two
  // externals, emitted only for a program that reads the name.
  RandomBytesCalls randomBytesCalls;
  if (globals.randomBytesSlot >= 0) {
    rt.randomBytesArity = addMessage(e, blobs, native::messages::kRandomBytesExpects1Argument);
    rt.randomBytesType =
        addStringMessage(e, blobs, "randomBytes() expects an integer count, got '");
    rt.randomBytesNegative =
        addMessage(e, blobs, native::messages::kRandomBytesNeedsANonNegativeCount);
    rt.randomBytesCap = addMessage(e, blobs,
                                   std::string(native::messages::kRandomBytesCannotReturnMoreThan) +
                                       " " + std::to_string(native::kMaxRandomBytes) + " bytes");
    rt.randomBytesEntropy =
        addMessage(e, blobs, native::messages::kRandomBytesNeedsAnEntropySource);
    randomBytesCalls = emitRandomBytesBuiltin(e, rt, targetPlatform == "macos");
  }
  if (globals.inputSlot >= 0) {
    rt.inputArity = addMessage(e, blobs, "input() expects between 0 and 1 arguments");
    readLineCall = emitReadLine(e, rt);
    emitInputBuiltin(e, rt);
  }
  if (globals.cErrnoSlot >= 0) {
    rt.cErrnoArity = addMessage(e, blobs, "cErrno() expects 0 arguments");
    cErrnoCall = emitCErrnoBuiltin(e, rt);
  }
  if (globals.cSetErrnoSlot >= 0) {
    rt.cSetErrnoArity = addMessage(e, blobs, "cSetErrno() expects 1 argument");
    rt.cSetErrnoType = addStringMessage(e, blobs, "cSetErrno() expects an integer argument, got '");
    cSetErrnoCall = emitCSetErrnoBuiltin(e, rt);
  }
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
  bool usesMath = globals.powSlot >= 0 || globals.doubleSlot >= 0;
  for (int slot : globals.mathSlots) {
    if (slot >= 0) usesMath = true;
  }
  // The type-name table also backs every string method's argument tail, so a
  // program that calls one of them emits it even without `type()`. A key/value
  // loop over a non-map names the type too.
  const bool usesKeyValueIter = hasKeyValueIteration(proto);
  if (usesKeyValueIter) {
    rt.keyValuePrefix =
        addStringMessage(e, blobs, "key/value iteration ('for k, v in ...') requires a map, got '");
  }
  // `type()` and every runtime failure that quotes a type name read this
  // table, and `rt.call` -- emitted into every image -- quotes one too, so
  // the table is unconditional.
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

  if (usesCoreBuiltins) {
    emitTypeBuiltin(e, rt, rt.typeBody, rt.typeArity);
    emitLenBuiltin(e, rt, rt.lenBody, rt.lenArity);
    emitOrdBuiltin(e, rt, rt.ordBody, rt.ordArity, rt.ordSingleChar);
    chrMalloc = emitChrBuiltin(e, rt, rt.chrBody, rt.chrArity, rt.chrOutOfRange, rt.chrSurrogate);
  }
  if (globals.doubleBitsSlot >= 0)
    emitBitCastBuiltin(e, rt, rt.doubleBitsBody, BitCastKind::DoubleBits, rt.doubleBitsArity,
                       rt.doubleBitsTypePrefix);
  if (globals.bitsDoubleSlot >= 0)
    emitBitCastBuiltin(e, rt, rt.bitsDoubleBody, BitCastKind::BitsDouble, rt.bitsDoubleArity,
                       rt.bitsDoubleTypePrefix);
  if (globals.floatBitsSlot >= 0)
    emitBitCastBuiltin(e, rt, rt.floatBitsBody, BitCastKind::FloatBits, rt.floatBitsArity,
                       rt.floatBitsTypePrefix);
  if (globals.bitsFloatSlot >= 0)
    emitBitCastBuiltin(e, rt, rt.bitsFloatBody, BitCastKind::BitsFloat, rt.bitsFloatArity,
                       rt.bitsFloatTypePrefix);
  std::vector<std::size_t> ptrMallocs;
  if (globals.cstringSlot >= 0)
    ptrMallocs.push_back(
        emitCstringBuiltin(e, rt, rt.cstringBody, rt.cstringArity, rt.cstringTypePrefix));
  if (globals.bufferSlot >= 0)
    ptrMallocs.push_back(emitBufferBuiltin(e, rt, rt.bufferBody, rt.bufferArity,
                                           rt.bufferSizePrefix, rt.bufferNegative));
  if (globals.bufferPtrAtSlot >= 0)
    ptrMallocs.push_back(emitBufferPtrAtBuiltin(
        e, rt, rt.bufferPtrAtBody, rt.bufferPtrAtArity, rt.bufferPtrAtValuePrefix,
        rt.bufferPtrAtOffsetPrefix, rt.bufferPtrAtNeedsBuffer, rt.bufferPtrAtRange,
        rt.bufferPtrAtFreed));
  if (globals.cstrSlot >= 0)
    emitCstrBuiltin(e, rt, rt.cstrBody, rt.cstrArity, rt.cstrTypePrefix, rt.cstrFreed);
  if (globals.cstrSourceSlot >= 0)
    emitCstrSourceBuiltin(e, rt, rt.cstrSourceBody, rt.cstrSourceArity, rt.cstrSourceTypePrefix,
                          rt.cstrSourceFreed);
  if (globals.byteLenSlot >= 0)
    emitByteLenBuiltin(e, rt, rt.byteLenBody, rt.byteLenArity, rt.byteLenTypePrefix,
                       rt.byteLenFreed);
  if (globals.loadByteSlot >= 0)
    emitLoadByteBuiltin(e, rt, rt.loadByteBody, rt.loadByteArity, rt.loadByteValuePrefix,
                        rt.loadByteIndexPrefix, rt.loadByteNeedsBuffer, rt.loadByteIndexFragment,
                        rt.loadByteRangeSuffix, rt.loadByteFreed);
  if (globals.storeByteSlot >= 0)
    emitStoreByteBuiltin(e, rt, rt.storeByteBody, rt.storeByteArity, rt.storeByteValuePrefix,
                         rt.storeByteIndexPrefix, rt.storeByteBytePrefix, rt.storeByteNeedsBuffer,
                         rt.storeByteIndexFragment, rt.storeByteRangeSuffix, rt.storeByteByteRange,
                         rt.storeByteFreed);
  if (globals.intToPtrSlot >= 0)
    ptrMallocs.push_back(
        emitIntToPtrBuiltin(e, rt, rt.intToPtrBody, rt.intToPtrArity, rt.intToPtrPrefix));
  if (globals.ptrToIntSlot >= 0)
    emitPtrToIntBuiltin(e, rt, rt.ptrToIntBody, rt.ptrToIntArity, rt.ptrToIntPrefix,
                        rt.ptrToIntFreed);
  if (globals.freeSlot >= 0)
    emitFreeBuiltin(e, rt, rt.freeBody, rt.freeArity, rt.freeTypePrefix, rt.freeFreed);
  if (globals.arenaMarkSlot >= 0) emitArenaMarkBuiltin(e, rt, rt.arenaMarkBody, rt.arenaMarkArity);
  if (globals.arenaReleaseSlot >= 0)
    emitArenaReleaseBuiltin(e, rt, rt.arenaReleaseBody, rt.arenaReleaseArity, rt.arenaReleaseType);
  std::vector<ExternalRef> convertExternals;
  if (globals.boolSlot >= 0) emitBoolBuiltin(e, rt, rt.boolBody, rt.boolArity);
  if (globals.isErrorSlot >= 0 || globals.dollarIsErrorSlot >= 0)
    emitIsErrorBuiltin(e, rt, rt.isErrorBody, rt.isErrorArity);
  if (globals.intSlot >= 0) emitIntBuiltin(e, rt, rt.intBody, rt.intArity, convertExternals);
  if (globals.floatSlot >= 0)
    emitFloatBuiltin(e, rt, rt.floatBody, rt.floatArity, convertExternals);
  if (usesParseIntAt) emitStringParseIntAt(e, rt, rt.strParseIntAt, convertExternals);
  if (usesParseDoubleAt) emitStringParseDoubleAt(e, rt, rt.strParseDoubleAt, convertExternals);
  if (usesMath) {
    for (std::size_t i = 0; i < kMathNameCount; ++i) {
      if (globals.mathSlots[i] < 0) continue;
      emitMathBuiltin(e, rt, rt.math[i]);
    }
    if (globals.powSlot >= 0) rt.powCall = emitMathPow(e, rt);
    if (globals.doubleSlot >= 0) rt.parseCall = emitDoubleBuiltin(e, rt);
  }
  if (globals.panicSlot >= 0) emitPanicBuiltin(e, rt);

  // Ranges: the two constructors are emitted only for a program that reads one,
  // while the renderer is always present because `print`/`str`/`repr` dispatch
  // to it (a program with no range never reaches the branch).
  std::size_t rangeMalloc = 0;
  std::size_t rangeFnMalloc = 0;
  if (globals.rangeSlot >= 0) {
    rangeMalloc = emitRangeBuiltin(e, rt, rt.rangeBody, rt.rangeArity, rt.rangeBounds, rt.oomText);
  }
  if (globals.rangeFnSlot >= 0) {
    rangeFnMalloc = emitRangeFnBuiltin(e, rt, rt.rangeFnBody, rt.rangeFnArity, rt.rangeFnStart,
                                       rt.rangeFnEnd, rt.oomText);
  }
  emitRangeStr(e, rt, rt.rangeStr, rangeDots, rangeEquals);

  // The error surface: `error`, `isError`/`$isError`, `$nonNull`, `assert` and
  // `panic`. Each body is emitted only for a program that reads the name, so an
  // image without one keeps its imports and its bytes.
  std::size_t errorMalloc = 0;
  if (globals.errorSlot >= 0) {
    errorMalloc =
        emitErrorBuiltin(e, rt, rt.errorBody, rt.errorArity, rt.errorCodeType, rt.oomText);
  }
  if (globals.nonNullSlot >= 0) {
    emitNonNullBuiltin(e, rt, rt.nonNullBody, rt.nonNullArity, rt.nonNullFailed);
  }
  if (globals.assertSlot >= 0) {
    emitAssertBuiltin(e, rt, rt.assertBody, rt.assertArity, rt.assertFailed);
  }
  if (globals.assertEqSlot >= 0) {
    rt.assertEqArity = addMessage(e, blobs, "assertEq() expects between 2 and 3 arguments");
    rt.assertEqExpected = addString(e, blobs, ": expected ");
    rt.assertEqGot = addString(e, blobs, ", got ");
    rt.assertionFailed = addString(e, blobs, native::messages::kAssertionFailed);
    emitAssertEqBuiltin(e, rt);
  }
  if (globals.reprSlot >= 0) {
    emitReprBuiltin(e, rt, rt.reprBody, rt.reprArity);
  }
  // `pcall` and its record: the body is emitted only for a program that reads
  // the name, and its blobs and hidden slot exist only then, so every other
  // image keeps its imports and its bytes.
  PcallMallocs pcallMallocs;
  bool hasPcall = false;
  if (globals.pcallSlot >= 0) {
    hasPcall = true;
    rt.pcallArity =
        addMessage(e, blobs, native::messages::kPcallExpectsAFunctionAsItsFirstArgument);
    const Encoder::Label okKey = addString(e, blobs, "ok");
    const Encoder::Label valueKey = addString(e, blobs, "value");
    const Encoder::Label errorKey = addString(e, blobs, "error");
    pcallMallocs =
        emitPcallBuiltin(e, rt, rt.pcallBody, rt.pcallArity, rt.oomText, okKey, valueKey, errorKey);
  }

  // The class surface: the `$setClass` the desugaring calls and the binder that
  // turns a stored method into one that knows its receiver.
  if (globals.setClassSlot >= 0) {
    emitSetClassBuiltin(e, rt, rt.setClassBody, rt.setClassArity, rt.setClassMapPrefix,
                        rt.setClassNamePrefix, rt.setClassMethodsPrefix);
  }
  if (globals.setClassSlot >= 0) emitBindMethod(e, rt);

  const Encoder::Label program = e.newLabel();
  e.bind(program);
  Plan plan;
  plan.rt = &rt;
  plan.globals = &globals.slot;
  plan.sourceLineSlot = globals.sourceLineSlot;
  plan.sourceColSlot = globals.sourceColSlot;
  plan.blobs = &blobs;
  std::vector<Arm64Function> functions;
  plan.functions = &functions;
  lowerProto(e, proto, plan, true, nullptr);
  // The bodies of the methods this program reads as values: every label was
  // created at its read site, and a program that reads none has none.
  for (const auto& body : rt.methodValueBodies) {
    emitMethodValueBody(e, rt, plan, body.first, body.second);
  }

  const std::size_t mainOffset = e.offset();
  emitMain(e, globals, program, rt);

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
      ExternalRef{sbNewCalls.newHeader, "malloc", true, RelocKind::Branch26},
      ExternalRef{sbNewCalls.newData, "malloc", true, RelocKind::Branch26},
      ExternalRef{sbAppendCalls.appendMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{sbAppendCalls.appendFree, "free", true, RelocKind::Branch26},
      ExternalRef{sbFinishCalls.finishMalloc, "malloc", true, RelocKind::Branch26},
      ExternalRef{sbFinishCalls.finishFreeData, "free", true, RelocKind::Branch26},
      ExternalRef{sbFinishCalls.finishFreeBuilder, "free", true, RelocKind::Branch26},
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
  if (randomCalls.stateMalloc != 0) {
    externals.push_back(
        ExternalRef{randomCalls.stateMalloc, "malloc", true, RelocKind::Branch26});
  }
  if (hasPcall) {
    externals.push_back(ExternalRef{pcallMallocs.record, "malloc", true, RelocKind::Branch26});
    externals.push_back(ExternalRef{pcallMallocs.message, "malloc", true, RelocKind::Branch26});
    externals.push_back(ExternalRef{pcallMallocs.error, "malloc", true, RelocKind::Branch26});
    externals.push_back(ExternalRef{pcallMallocs.release, "free", true, RelocKind::Branch26});
    externals.push_back(ExternalRef{pcallMallocs.releaseResume, "free", true, RelocKind::Branch26});
  }
  if (globals.timeSlot >= 0)
    externals.push_back(ExternalRef{timeCall, "time", true, RelocKind::Branch26});
  // The six hosted builtins reach the C library: the memory size from
  // `sysctlbyname` or `sysconf`, elapsed time from `clock_gettime`, and `exit`
  // from the one the runtime already imports -- a second call site needs its own
  // relocation, so the offset is recorded separately.
  if (globals.memSizeSlot >= 0) {
    if (memSizeCalls.first != 0) {
      externals.push_back(ExternalRef{memSizeCalls.first,
                                      targetPlatform == "macos" ? "sysctlbyname" : "sysconf", true,
                                      RelocKind::Branch26});
    }
    if (memSizeCalls.second != 0) {
      externals.push_back(ExternalRef{memSizeCalls.second, "sysconf", true, RelocKind::Branch26});
    }
  }
  if (globals.clockSlot >= 0)
    externals.push_back(ExternalRef{clockCall, "clock_gettime", true, RelocKind::Branch26});
  if (globals.randomBytesSlot >= 0) {
    if (randomBytesCalls.malloc != 0)
      externals.push_back(
          ExternalRef{randomBytesCalls.malloc, "malloc", true, RelocKind::Branch26});
    if (randomBytesCalls.entropy != 0) {
      externals.push_back(ExternalRef{randomBytesCalls.entropy,
                                      targetPlatform == "macos" ? "arc4random_buf" : "getrandom",
                                      true, RelocKind::Branch26});
    }
  }
  if (globals.inputSlot >= 0)
    externals.push_back(ExternalRef{readLineCall, "read", true, RelocKind::Branch26});
  if (globals.exitSlot >= 0)
    externals.push_back(ExternalRef{exitBuiltinCall, "exit", true, RelocKind::Branch26});
  if (globals.cErrnoSlot >= 0)
    externals.push_back(ExternalRef{cErrnoCall, rt.errnoAccessor, true, RelocKind::Branch26});
  if (globals.cSetErrnoSlot >= 0)
    externals.push_back(ExternalRef{cSetErrnoCall, rt.errnoAccessor, true, RelocKind::Branch26});
  if (usesUpper) externals.push_back(ExternalRef{upperMalloc, "malloc", true, RelocKind::Branch26});
  if (usesLower) externals.push_back(ExternalRef{lowerMalloc, "malloc", true, RelocKind::Branch26});
  if (usesCoreBuiltins)
    externals.push_back(ExternalRef{chrMalloc, "malloc", true, RelocKind::Branch26});
  for (std::size_t call : ptrMallocs)
    externals.push_back(ExternalRef{call, "malloc", true, RelocKind::Branch26});
  if (globals.rangeSlot >= 0)
    externals.push_back(ExternalRef{rangeMalloc, "malloc", true, RelocKind::Branch26});
  if (globals.rangeFnSlot >= 0)
    externals.push_back(ExternalRef{rangeFnMalloc, "malloc", true, RelocKind::Branch26});
  if (globals.errorSlot >= 0)
    externals.push_back(ExternalRef{errorMalloc, "malloc", true, RelocKind::Branch26});

  externals.insert(externals.end(), convertExternals.begin(), convertExternals.end());
  if (usesMath) {
    for (const MathBuiltin& entry : rt.math) {
      if (entry.host != nullptr && entry.call != 0)
        externals.push_back(ExternalRef{entry.call, entry.host, true, RelocKind::Branch26});
    }
    if (globals.powSlot >= 0)
      externals.push_back(ExternalRef{rt.powCall, "pow", true, RelocKind::Branch26});
    if (globals.doubleSlot >= 0)
      externals.push_back(ExternalRef{rt.parseCall, "strtod", true, RelocKind::Branch26});
  }
  // `**` calls `pow` too, and it is lowered even when the program never reads
  // the `pow` builtin.
  if (rt.powOpCall != 0)
    externals.push_back(ExternalRef{rt.powOpCall, "pow", true, RelocKind::Branch26});
  externals.insert(externals.end(), externThunkRefs.begin(), externThunkRefs.end());
  image.externals = std::move(externals);
  return image;
}

}  // namespace arm64
