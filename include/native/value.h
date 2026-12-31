#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

// Boxed value of the freestanding AOT runtime (PHASE 7c.1).
//
// The development engine stores a `Value` as a reference-counted, 16-byte
// tagged union that can own heap objects and take part in a cycle collector
// (see `value.h`). None of that can live in a generated binary: there is no
// libc, no `malloc` and no unwinder, and the runtime is a region, not a heap
// (see `native/arena.h`). The AOT runtime therefore has its *own* value type
// that shares the *semantics* of `ops.h` -- what `+` does, what is truthy, how
// two values compare -- but not one line of code with the hosted one.
//
// `AotValue` is two 64-bit words: a tag and a payload. Sixteen bytes is not an
// accident -- it is the smallest size the System V AMD64 ABI passes and returns
// in two registers (rdi:rsi as arguments, rax:rdx as a result), so a register
// file of `AotValue`s costs exactly two loads or stores per value and every
// runtime helper takes and returns a value without touching memory. The layout
// is fixed here, next to the tags, because it is nearly impossible to change
// once machine code depends on it (DEVELOPMENT.md points at LuaJIT's NaN-boxing for
// the same reason).

/**
 * Value tags. The names and the ordering mirror the hosted `VType` where a
 * kind exists in both worlds, so the two engines agree on what a value *is*.
 * `Float` and `Double` carry the IEEE-754 binary64 bit pattern of the value in
 * their payload; a `Float` stores a double that holds exactly a binary32 value
 * (the hosted engine widens binary32 to binary64 the same way), so rounding it
 * back to binary32 is lossless. `Str`'s payload is the address of an
 * `AotString` (see below): a string is a pointer, not a value, so `AotValue`
 * stays 16 bytes.
 */
enum class AotTag : std::uint64_t {
  Nil = 0,
  Bool = 1,
  Int = 2,
  Float = 3,   // payload is the IEEE-754 binary64 bit pattern of a binary32 value
  Double = 4,  // payload is the IEEE-754 binary64 bit pattern
  Str = 5,     // payload is the address of an `AotString`
  Func = 6,    // payload is the address of an `AotClosure`
  Array = 7,   // payload is the address of an `AotArray`
  Map = 8,     // payload is the address of an `AotMap`
  Range = 9,   // payload is the address of an `AotRange`
  Error = 10,  // payload is the address of an `AotError`
  Ptr = 11,    // payload is the address of an `AotPtr`
  // A global slot nobody has assigned yet. It is distinct from `Nil` because
  // `nil` is a value a program can assign (`var g = nil`), so a cleared slot
  // cannot use `Nil` to mean "unset" without making the two indistinguishable.
  // `oskel_init_globals` seeds every slot with this tag and `GETGLOBAL` fails
  // on it with the hosted engine's "undefined variable '<name>'" (exit 70).
  Unset = 12,
  // A method body stored in a shared class method table (DEVELOPMENT.md PHASE
  // 6.8). It is a `Func` value in every respect except that its receiver is not
  // captured: a `bound_call` hands it the receiver as one trailing argument.
  // The tag never reaches the program -- a shared table is only ever read by
  // the fused `obj.name(...)` call -- but it is a distinct tag so `bound_call`
  // can tell the two apart without aligning code addresses.
  Unbound = 13,
};

/**
 * On-image layout of a string: an 8-byte length followed by the bytes. The
 * bytes are not NUL-terminated -- a Oskel string can hold an embedded NUL -- so
 * every string helper carries the length explicitly, exactly like `std::string`
 * and unlike C. A `Str` payload points at the length word, so a helper reads
 * the length from `[ptr]` and the first byte from `[ptr + 8]`.
 *
 * The layout is fixed here for the same reason as `AotValue`: once machine
 * code walks strings with `movzx`, the offsets are part of the ABI.
 */
struct AotString {
  std::uint64_t length;
  // The bytes follow immediately; this struct only names the header.
};

constexpr std::size_t kAotStringHeaderSize = sizeof(std::uint64_t);

/**
 * On-image layout of a closure (PHASE 7c.2c.1): the code address of the
 * function's entry, the number of arguments it expects, then the captured
 * cells. A `Func` value's payload points at `code`. From 7c.2c.2 a proto with
 * upvalues captures its defining frame's cells: `upvalueCount` says how many
 * pointers follow the header, each pointing at a 16-byte `AotValue` cell
 * shared with the defining frame (so a write through the closure is visible
 * to the frame and to every other closure that captured the same cell).
 *
 * A bytecode function's machine-code entry follows the *lowering's own*
 * convention, not the C ABI: `AotValue entry(AotValue* args, long argc,
 * AotClosure* self)`. `args` points at the caller's argument window (the
 * caller's R[a+1 .. a+argc]); the callee copies the arguments into its own
 * register file, so the caller's window is never aliased. `self` is the
 * closure being entered, so `GETUPVAL`/`SETUPVAL` and a nested `CLOSURE` read
 * the captured cells through it. This differs from a runtime helper (which
 * takes two `AotValue`s in rdi:rsi/rdx:rcx) on purpose: a function has a
 * variable argument count, which does not fit the two-register value ABI.
 *
 * `display` points at a static `AotString` holding the text `repr`/`str` render
 * for the value (`"<fn add>"`, `"<native fn array.map>"`, ...), or 0 when the
 * closure was built by a path that has no name to show; a null `display` falls
 * back to the literal `<fn>`. The text lives in the image, so the closure
 * carries one word, never a copy, and the render is a plain append of it.
 */
struct AotClosure {
  std::uint64_t code;          // address of the function's machine code
  std::uint64_t arity;         // number of declared parameters
  std::uint64_t upvalueCount;  // number of captured cells that follow
  std::uint64_t display;       // address of a static `AotString`, or 0
  // The captured cells (pointers to 16-byte `AotValue` slots) follow.
};

constexpr std::size_t kAotClosureHeaderSize = 4 * sizeof(std::uint64_t);
constexpr std::size_t kAotClosureDisplayOffset = 3 * sizeof(std::uint64_t);

/**
 * On-image layout of an array (PHASE 7c.3): a live length, a capacity and the
 * address of the items block (an array of 16-byte `AotValue`s). Growth copies
 * the items into a fresh, larger block, except when the block is the arena's
 * most recent allocation and the larger one fits the chunk: then
 * `oskel_block_ensure` extends it where it stands and only the capacity and the
 * block's size word change (PHASE 14.19), so the old block is not abandoned. An
 * `Array` payload points at the header, so a helper reads the length from
 * `[ptr]` and the first item from `[items]`.
 */
struct AotArray {
  std::uint64_t length;
  std::uint64_t capacity;
  std::uint64_t items;  // address of the items block
};

constexpr std::size_t kAotArrayHeaderSize = 3 * sizeof(std::uint64_t);

/**
 * The kind bit of an array's `capacity` (PHASE 14.20). An array whose items are
 * all `int`s keeps them as bare 64-bit payloads -- the tag is implied -- so its
 * block is `capacity * 8` bytes instead of `capacity * 16`. `benchmarks/arrays`
 * carries 262 144 slots, and that is 2 MiB instead of 4, which is the last
 * memory item the 16-byte value model leaves on the table.
 *
 * The bit lives in `capacity` and not in a fourth header word because the
 * header is what a literal's items ride behind and what `.oskc` describes, so
 * growing it would move every address the emitters bake in; a capacity is a
 * positive count and its top bit is free.
 *
 * Promotion is monotone and needs no scan. A store of an `int` into an array
 * that is empty or already `int` makes it (or keeps it) `int`; a store of
 * anything else into an `int` array converts the block back to 16-byte slots
 * (`oskel_array_degeneralize`) and leaves the array generic for good. Every
 * helper that does not know the kind calls that converter first, so the two
 * representations never meet: `oskel_table_get`, `oskel_table_set`, `push`,
 * `pop` and the `for-in` step are the only paths that read a bare payload.
 * A generic array is never promoted once it holds an item, because a block that
 * flips back and forth on the type of the next store costs more than it saves.
 */
constexpr std::uint64_t kAotArrayIntFlag = std::uint64_t{1} << 63;

/**
 * The `int32` refinement of that kind (bit 62): the same specialized array with
 * 4-byte slots. It is only meaningful together with `kAotArrayIntFlag`, and the
 * ladder is monotone -- generic becomes `int32` when the first value fits,
 * `int32` becomes `int64` when one does not, and either becomes generic again
 * when a non-`int` arrives. Nothing narrows, so a block never flips back.
 */
constexpr std::uint64_t kAotArrayInt32Flag = std::uint64_t{1} << 62;

/** The count of a capacity word: both kind bits cleared. */
constexpr std::uint64_t kAotArrayCountMask = kAotArrayInt32Flag - 1;

/** The bytes one `int` slot of a specialized array takes. */
constexpr std::size_t kAotArrayIntItemSize = sizeof(std::int64_t);

/** The bytes one slot takes when the array is refined to `int32`. */
constexpr std::size_t kAotArrayInt32ItemSize = sizeof(std::int32_t);

/** The bytes one generic slot takes; pinned to `sizeof(AotValue)` below. */
constexpr std::size_t kAotArrayValueItemSize = 16;

/** The kind a capacity word names. */
enum class AotArrayKind { Generic, Int32, Int64 };

constexpr AotArrayKind aotArrayKindOf(std::uint64_t capacity) {
  if ((capacity & kAotArrayIntFlag) == 0) return AotArrayKind::Generic;
  return (capacity & kAotArrayInt32Flag) != 0 ? AotArrayKind::Int32 : AotArrayKind::Int64;
}

constexpr std::size_t aotArrayItemSizeOf(std::uint64_t capacity) {
  switch (aotArrayKindOf(capacity)) {
    case AotArrayKind::Int32:
      return kAotArrayInt32ItemSize;
    case AotArrayKind::Int64:
      return kAotArrayIntItemSize;
    case AotArrayKind::Generic:
      break;
  }
  return kAotArrayValueItemSize;
}

/**
 * On-image layout of a map (PHASE 7c.3): an insertion-ordered array of entries
 * with string keys, matching the hosted `Map` (which keeps insertion order too),
 * plus a lazy open-addressing hash index over the entry array. The index is
 * built on the first lookup of a map with at least eight entries, so small maps
 * keep the cheap linear scan and the insertion order stays the iteration order.
 * Each entry is a 24-byte record: the key's `AotString` address, then the
 * 16-byte value. `hashCapacity` is zero until the index exists; `hashTable`
 * points at `hashCapacity` signed 64-bit entry indices (-1 means empty).
 */
struct AotMap {
  std::uint64_t length;
  std::uint64_t capacity;
  std::uint64_t entries;      // address of the entries block
  std::uint64_t hashCapacity; // slots in the index, a power of two, or 0
  std::uint64_t hashTable;    // address of the index slots
  /**
   * Class identity (PHASE 12): the class-name `AotString` address, or 0 for a
   * plain map, and the method table (a map from method name to closure), or 0.
   * Methods live outside `entries`, so iteration, `len` and printing see
   * fields only.
   */
  std::uint64_t className;
  std::uint64_t methods;
};

constexpr std::size_t kAotMapHeaderSize = sizeof(AotMap);
constexpr std::size_t kAotMapClassNameOffset = offsetof(AotMap, className);
constexpr std::size_t kAotMapMethodsOffset = offsetof(AotMap, methods);

/**
 * On-image layout of a range (PHASE 7c.4c): two int64 bounds and an inclusive
 * flag. A `Range` payload points at the header. `for-in` walks from `start`
 * towards `end` (ascending when `start <= end`), inclusive or exclusive.
 */
struct AotRange {
  std::int64_t start;
  std::int64_t end;
  std::uint64_t inclusive;
};

constexpr std::size_t kAotRangeHeaderSize = 3 * sizeof(std::uint64_t);

/**
 * On-image layout of an error value (PHASE 7c.5c): the address of the message
 * `AotString` and the integer code (0 by default). An `Error` payload points at
 * the header. The layout mirrors the hosted `ErrorObj` (a message and a code),
 * so `err.message`, `err.code`, `type(err) == "error"` and the rendering agree
 * with the development engine. The message is a pointer, so `AotValue` stays
 * 16 bytes; the code sits right after it.
 */
struct AotError {
  std::uint64_t message;  // address of an `AotString`
  std::int64_t code;
};

constexpr std::size_t kAotErrorHeaderSize = 2 * sizeof(std::uint64_t);

/**
 * The kind of handle a `Ptr` value owns.
 *
 * `Void` is an opaque token (a `void *`), `CString` owns NUL-terminated text
 * and `Buffer` owns a writable byte buffer. The kind decides what `type()`,
 * `str`, `repr` and the byte accessors report.
 */
enum class AotPtrKind : std::uint64_t {
  Void = 0,     // `ptr`: opaque, not dereferenceable
  CString = 1,  // `cstring`: `length` bytes, the last one the NUL
  Buffer = 2,   // owned, writable byte buffer
};

/**
 * On-image layout of a pointer handle (PHASE 7g.2): the kind of handle, the
 * address of the bytes it owns, how many bytes those are, a released flag, and
 * the C allocation a returned `cstring` was copied from. A `Ptr` payload points
 * at the header. The layout mirrors the hosted `PtrObj` so the pointer builtins
 * agree with the development engine: `cstring` owns the text plus a terminating
 * NUL, `buffer` owns `length` zero-initialised bytes, and a `void *` owns
 * nothing -- it is only the opaque token in `data`. `free` sets `released`, so a
 * use afterwards is a reported error rather than a read of freed bytes; the
 * arena never reclaims, exactly like the hosted handle. `source` is 0 for a
 * handle the program built and the original C address for one an extern call
 * returned, which is what `cstrSource` exposes to the allocator the C API names.
 */
struct AotPtr {
  std::uint64_t kind;      // an `AotPtrKind`
  std::uint64_t data;      // the bytes (Void: the opaque integer token)
  std::uint64_t length;    // bytes owned (a cstring counts its NUL)
  std::uint64_t released;  // 1 once `free` ran
  std::uint64_t source;    // the C allocation a returned cstring copied, or 0
};

constexpr std::size_t kAotPtrHeaderSize = 5 * sizeof(std::uint64_t);

/**
 * On-image layout of a string builder (PHASE 7c.4b.2): a growable byte buffer in
 * the arena, used to render a collection or function to an `AotString` for
 * string interpolation (`"${[1, 2]}"`). `length` is the bytes used, `capacity`
 * the bytes allocated and `data` the address of the block. Growth allocates a
 * fresh, larger block and copies the bytes; the arena never frees, so the old
 * block is abandoned. The builder is a helper's private state, never a `Value`.
 */
struct AotStringBuilder {
  std::uint64_t length;
  std::uint64_t capacity;
  std::uint64_t data;  // address of the bytes block
};

constexpr std::size_t kAotSbHeaderSize = 3 * sizeof(std::uint64_t);

/**
 * One boxed runtime value: a 64-bit tag and a 64-bit payload.
 *
 * `tag` is an `AotTag`; `payload` is an integer, the bit pattern of a
 * float/double, or the address of the structure the tag names. Sixteen bytes is
 * the smallest size the System V AMD64 ABI passes and returns in two registers,
 * so a register file of values costs two loads or stores per value and every
 * runtime helper takes and returns one without touching memory.
 */
struct AotValue {
  /** An `AotTag` that says how to read `payload`. */
  std::uint64_t tag;
  /** The value itself: an integer, a bit pattern or a structure address. */
  std::uint64_t payload;
};

// --- The layout as offsets -------------------------------------------------
//
// Every offset and size machine code addresses is derived here, from the
// structs above, so a backend never writes the number itself: the x86-64
// runtime (`native/runtime.cpp`), the x86-64 lowering (`native/lower.cpp`), the
// arm64 lowering (`native/arm64_lower.cpp`) and the WebAssembly backend
// (`native/wasm.cpp`) all read these. A backend that spelled `24` or `40` by
// hand is how the WebAssembly map header silently grew a different shape from
// the x86-64 one (five words instead of seven) while both called themselves
// "shared with native/value.h".
//
// The static_asserts at the end pin the numbers. They are an ABI: a deliberate
// layout change updates them in one place and every backend follows; an
// accidental one fails to compile in every translation unit that includes this
// header, which is both engines and their unit tests.
constexpr std::size_t kAotValueSize = sizeof(AotValue);
constexpr std::size_t kAotValueTagOffset = offsetof(AotValue, tag);
constexpr std::size_t kAotValuePayloadOffset = offsetof(AotValue, payload);

constexpr std::size_t kAotStringLengthOffset = offsetof(AotString, length);
constexpr std::size_t kAotStringDataOffset = kAotStringHeaderSize;

constexpr std::size_t kAotClosureCodeOffset = offsetof(AotClosure, code);
constexpr std::size_t kAotClosureArityOffset = offsetof(AotClosure, arity);
constexpr std::size_t kAotClosureUpvalueCountOffset = offsetof(AotClosure, upvalueCount);

constexpr std::size_t kAotArrayLengthOffset = offsetof(AotArray, length);
constexpr std::size_t kAotArrayCapacityOffset = offsetof(AotArray, capacity);
constexpr std::size_t kAotArrayItemsOffset = offsetof(AotArray, items);

constexpr std::size_t kAotMapLengthOffset = offsetof(AotMap, length);
constexpr std::size_t kAotMapCapacityOffset = offsetof(AotMap, capacity);
constexpr std::size_t kAotMapEntriesOffset = offsetof(AotMap, entries);
constexpr std::size_t kAotMapHashCapacityOffset = offsetof(AotMap, hashCapacity);
constexpr std::size_t kAotMapHashTableOffset = offsetof(AotMap, hashTable);

/**
 * An entry is the canonical key's `AotString` address, the 16-byte value, then
 * the original key as an `AotValue`. The canonical key is what lookup uses; the
 * original key is what iteration, `keys()`/`entries()` and printing expose, so
 * `1` and `"1"` stay distinct and both render as the program wrote them.
 */
constexpr std::size_t kAotMapEntryKeyOffset = 0;
constexpr std::size_t kAotMapEntryValueOffset = sizeof(std::uint64_t);
constexpr std::size_t kAotMapEntryValuePayloadOffset =
    kAotMapEntryValueOffset + sizeof(std::uint64_t);
constexpr std::size_t kAotMapEntryKeyTagOffset = kAotMapEntryValueOffset + sizeof(AotValue);
constexpr std::size_t kAotMapEntryKeyPayloadOffset =
    kAotMapEntryKeyTagOffset + sizeof(std::uint64_t);
constexpr std::size_t kAotMapEntrySize = kAotMapEntryKeyPayloadOffset + sizeof(std::uint64_t);

constexpr std::size_t kAotRangeStartOffset = offsetof(AotRange, start);
constexpr std::size_t kAotRangeEndOffset = offsetof(AotRange, end);
constexpr std::size_t kAotRangeInclusiveOffset = offsetof(AotRange, inclusive);

constexpr std::size_t kAotErrorMessageOffset = offsetof(AotError, message);
constexpr std::size_t kAotErrorCodeOffset = offsetof(AotError, code);

constexpr std::size_t kAotPtrKindOffset = offsetof(AotPtr, kind);
constexpr std::size_t kAotPtrDataOffset = offsetof(AotPtr, data);
constexpr std::size_t kAotPtrLengthOffset = offsetof(AotPtr, length);
constexpr std::size_t kAotPtrReleasedOffset = offsetof(AotPtr, released);
constexpr std::size_t kAotPtrSourceOffset = offsetof(AotPtr, source);

constexpr std::size_t kAotSbLengthOffset = offsetof(AotStringBuilder, length);
constexpr std::size_t kAotSbCapacityOffset = offsetof(AotStringBuilder, capacity);
constexpr std::size_t kAotSbDataOffset = offsetof(AotStringBuilder, data);

static_assert(sizeof(AotValue) == 16,
              "AotValue must be 16 bytes to be passed and returned in two registers");
static_assert(std::is_trivially_copyable<AotValue>::value,
              "AotValue crosses the ABI boundary and must stay trivially copyable");
static_assert(alignof(AotValue) == 8, "AotValue is two naturally aligned 64-bit words");

static_assert(kAotValueSize == 16 && kAotValueTagOffset == 0 && kAotValuePayloadOffset == 8,
              "a value is a 64-bit tag followed by a 64-bit payload");
static_assert(kAotStringHeaderSize == 8 && kAotStringLengthOffset == 0 && kAotStringDataOffset == 8,
              "a string is an 8-byte length followed by the bytes");
static_assert(kAotClosureHeaderSize == 32 && kAotClosureCodeOffset == 0 &&
                  kAotClosureArityOffset == 8 && kAotClosureUpvalueCountOffset == 16 &&
                  kAotClosureDisplayOffset == 24,
              "a closure is code, arity, upvalue count and display, then the cells");
// A capacity that carries the kind bit still reads as a positive count once the
// bit is cleared, so the flag must not collide with any real capacity.
static_assert(kAotArrayIntFlag > (std::uint64_t{1} << 40) && kAotArrayIntItemSize == 8 &&
                  kAotArrayIntFlag % kAotArrayIntItemSize == 0,
              "the int kind bit is the top bit of a capacity and keeps 8-byte alignment");
static_assert(kAotArrayValueItemSize == sizeof(AotValue) && kAotArrayValueItemSize == 16,
              "a generic slot is one AotValue");
static_assert(kAotArrayInt32Flag > (std::uint64_t{1} << 40) && kAotArrayInt32ItemSize == 4 &&
                  kAotArrayCountMask == kAotArrayInt32Flag - 1 &&
                  kAotArrayCountMask > (std::uint64_t{1} << 40),
              "the int32 bit sits under the int bit and both leave the count alone");
static_assert(kAotArrayHeaderSize == 24 && kAotArrayLengthOffset == 0 &&
                  kAotArrayCapacityOffset == 8 && kAotArrayItemsOffset == 16,
              "an array header is length, capacity and items");
static_assert(kAotMapHeaderSize == 56 && kAotMapLengthOffset == 0 && kAotMapCapacityOffset == 8 &&
                  kAotMapEntriesOffset == 16 && kAotMapHashCapacityOffset == 24 &&
                  kAotMapHashTableOffset == 32 && kAotMapClassNameOffset == 40 &&
                  kAotMapMethodsOffset == 48,
              "a map header is length, capacity, entries, the hash index, class name and "
              "methods -- one shape for every backend");
static_assert(kAotMapEntrySize == 40 && kAotMapEntryKeyOffset == 0 &&
                  kAotMapEntryValueOffset == 8 && kAotMapEntryValuePayloadOffset == 16 &&
                  kAotMapEntryKeyTagOffset == 24 && kAotMapEntryKeyPayloadOffset == 32,
              "a map entry is the canonical key, the value and the original key");
static_assert(kAotRangeHeaderSize == 24 && kAotRangeStartOffset == 0 && kAotRangeEndOffset == 8 &&
                  kAotRangeInclusiveOffset == 16,
              "a range is start, end and the inclusive flag");
static_assert(kAotErrorHeaderSize == 16 && kAotErrorMessageOffset == 0 && kAotErrorCodeOffset == 8,
              "an error is the message address and the code");
static_assert(kAotPtrHeaderSize == 40 && kAotPtrKindOffset == 0 && kAotPtrDataOffset == 8 &&
                  kAotPtrLengthOffset == 16 && kAotPtrReleasedOffset == 24 &&
                  kAotPtrSourceOffset == 32,
              "a pointer handle is kind, data, length, the released flag and the C source");
static_assert(kAotSbHeaderSize == 24 && kAotSbLengthOffset == 0 && kAotSbCapacityOffset == 8 &&
                  kAotSbDataOffset == 16,
              "a string builder is length, capacity and the bytes block");

// Builders used by the tests and by the runtime prelude. They are `constexpr`
// so a caller can name a constant value without a constructor call.

/** The `nil` value. */
constexpr AotValue aotNil() { return AotValue{static_cast<std::uint64_t>(AotTag::Nil), 0}; }

/**
 * A boolean value.
 *
 * @param value the truth value; the payload is 0 or 1.
 * @return a `Bool`-tagged value.
 */
constexpr AotValue aotBool(bool value) {
  return AotValue{static_cast<std::uint64_t>(AotTag::Bool), value ? 1u : 0u};
}

/**
 * An integer value.
 *
 * @param value the signed 64-bit integer, stored two's-complement in the
 *              payload.
 * @return an `Int`-tagged value.
 */
constexpr AotValue aotInt(std::int64_t value) {
  return AotValue{static_cast<std::uint64_t>(AotTag::Int), static_cast<std::uint64_t>(value)};
}

/**
 * Reinterprets a double as its IEEE-754 bit pattern.
 *
 * The payload of a float/double is the bit pattern, not the numeric value: a
 * runtime helper moves it into an xmm register with `movq` and never
 * reinterprets it through an integer ALU, so a signalling NaN or a negative
 * zero survives the round trip unchanged. `memcpy` is the portable way to
 * reinterpret the bits and is a no-op at `-O2`.
 *
 * @param value the double to reinterpret.
 * @return its 64-bit IEEE-754 representation.
 */
inline std::uint64_t doubleBits(double value) {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof bits);
  return bits;
}

/**
 * A double value.
 *
 * @param value the double; its bits are stored in the payload.
 * @return a `Double`-tagged value.
 */
inline AotValue aotDouble(double value) {
  return AotValue{static_cast<std::uint64_t>(AotTag::Double), doubleBits(value)};
}

/**
 * A float value, widened to binary64.
 *
 * @param value the value; the hosted engine widens binary32 to binary64 the
 *              same way, so the two agree.
 * @return a `Float`-tagged value whose payload is the binary64 bit pattern.
 */
inline AotValue aotFloat(double value) {
  return AotValue{static_cast<std::uint64_t>(AotTag::Float), doubleBits(value)};
}
