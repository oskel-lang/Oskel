#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "bytecode.h"
#include "native/codegen.h"
#include "native/lower.h"
#include "native/object.h"

// The arm64 lowering (PHASE 10.3f.3). It is a parallel emitter, not a
// re-parameterised `CodeGen`: the x86-64 interface is x86-specific, and the
// arm64 path starts with the register file and the scalar opcodes.
//
// The caller wraps the bytes with `buildRelocatableObject(Target::macArm64(),
// ...)` and exports `main` at offset 0. `oskel build --target macos-arm64`
// does exactly that and closes the object with the host C compiler or the
// project's own Mach-O linker; the destination is hosted-only, because macOS
// has no freestanding image.
namespace arm64 {

/**
 * The minimal `main` for a program with no statements: a frame record, a zero
 * return value and `ret`.
 */
std::vector<std::uint8_t> lowerEmptyMain();

/**
 * Lowers the root proto's scalar surface to arm64: `LOADK` (nil/bool/int/
 * float/double/string), `MOVE`, the integer arithmetic and comparison opcodes,
 * `UNOP`, the branches, `GETGLOBAL`/`SETGLOBAL`, `CALL`, `RETURN` and `HALT`.
 * The register file is `frameRegisters()` 16-byte `AotValue` slots on the
 * stack, based at x19, and the locals follow it at x20. Any other opcode throws
 * `LoweringError` rather than emitting a wrong binary. Without a runtime (this
 * entry point) the opcodes that need a helper -- arithmetic, calls, globals --
 * are rejected; `lowerArm64Program` supplies the helpers. `CLOSURE` needs the
 * runtime and the child labels that entry point owns, so it is rejected here
 * too.
 */
std::vector<std::uint8_t> lowerArm64Chunk(const Bytecode& proto);

/**
 * The arm64 runtime prelude (PHASE 10.3f.3b): `oskel_write` and `oskel_exit`
 * over libSystem, plus a `main` that writes `message` to standard output. It is
 * the entry convention the scalar lowering will call into; the image is closed
 * by `linkMachOExecutable` (or the host linker) and the two libSystem calls
 * travel as `BRANCH26` relocations to `write` and `exit`.
 */
struct RuntimePrelude {
  std::vector<std::uint8_t> text;
  std::vector<ExternalRef> externals;
  std::vector<ExportedSymbol> exports;
};

RuntimePrelude emitRuntimePrelude(const std::string& message = "hello\n");

/**
 * A complete arm64 program image: the lowered chunk, its top-level functions,
 * the runtime helpers it calls (`oskel_write`/`oskel_exit` over libSystem,
 * `oskel_fail`, the integer arithmetic and comparison helpers, `oskel_call` and
 * `print`) and a `main` that builds the globals table, seeds `print` and runs
 * the chunk.
 *
 * A function is a `CLOSURE`: its closure is the 32-byte `AotClosure` header
 * plus one cell pointer per captured local, allocated on the heap (`malloc`) so
 * it can outlive the frame that built it. A captured local lives in a shared
 * 16-byte cell; `GETUPVAL`/`SETUPVAL` read and write it through the closure,
 * and a nested function is lowered recursively. A variadic function packs its
 * extras into an array; a boxed upvalue (async) and an `export fn` wrapper are
 * rejected with `LoweringError` rather than mis-compiled.
 *
 * The bound surface is the scalar set (`int`, `bool`, `nil`, `float`,
 * `double`, `string`), the arithmetic, bitwise and comparison opcodes,
 * closures and upvalues, arrays and maps with `GETTABLE`/`SETTABLE`/`ITER`
 * (string keys only), slicing, `print`/`str` and interpolation, and the whole
 * string-method surface: `contains`, `startsWith`, `endsWith`, `indexOf`,
 * `substr`, `repeat`, `reversed`, `trim`/`trimStart`/`trimEnd`, `chars`,
 * `split` (three shapes), `lines`, `replace`/`replaceFirst`,
 * `padStart`/`padEnd` and `upper`/`lower`, the last two reading the VM's own
 * Unicode case runs. `std` modules over that surface build; what is still
 * missing is the rest of the `Core` builtin catalogue, non-string map keys,
 * the source-position tracking the x86-64 image carries and the AAPCS64 extern
 * thunk.
 */
struct Arm64Image {
  std::vector<std::uint8_t> text;
  std::vector<ExternalRef> externals;
  std::vector<ExportedSymbol> exports;
  std::uint64_t mainOffset = 0;
  /**
   * Every lowered function, in emission order. The Mach-O object turns each
   * into a local `__text` symbol (`LC_FUNCTION_STARTS` is rebuilt from those)
   * and a frame-based one into a `__compact_unwind` entry.
   */
  std::vector<Arm64Function> functions;
};

Arm64Image lowerArm64Program(const Bytecode& proto, const DebugSource& debug = DebugSource{},
                             const std::string& platform = "unknown");

}  // namespace arm64
