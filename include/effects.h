#pragma once

#include <string>
#include <vector>

/**
 * The effect model (`docs/language.md` §7.7.4, `docs/design-decisions.md` D36):
 * what a function may do to the world besides computing a value.
 *
 * Two effects, and no third. `kIo` is an observable interaction with the world
 * -- the console, the file system, the process, the clock, the dynamic loader,
 * the C library's error slot. `kBlocking` is a call that may park the calling
 * OS thread -- a lock, a channel, a join, a thread sleep, a descriptor read, a
 * blocking file operation. The split is the one a cooperative scheduler needs:
 * `async fn` runs on the program's own thread, so a blocking call inside one
 * stops every other task instead of yielding.
 *
 * `@Pure` claims **neither** effect: it is *not* a claim of referential
 * transparency, because a pure function may still mutate a local, a map it
 * owns or (in this slice) a global. It is the cheap, provable half of the
 * question, which is the half that keeps the scheduler correct.
 *
 * The analysis runs in the front end and emits no code, so the VM, the AOT
 * image and WebAssembly agree by construction and the annotations are erased
 * like every other piece of compile-time metadata.
 */
namespace effects {

enum Bits : unsigned {
  kNone = 0,
  kIo = 1u << 0,
  kBlocking = 1u << 1,
};

/**
 * The effects of a builtin, or `kNone` for a name the table does not carry. The
 * default is "no observable interaction" -- `len`, `str`, `type` and the
 * collection methods must stay usable in a `@Pure` function -- so the table in
 * `src/frontend/effects.cpp` is exhaustive over the builtins that have one and
 * CTest `effect_table` fails when a name there is not a builtin.
 */
unsigned builtinEffects(const std::string& name);

/**
 * The effects of a host binding (`native fn`, `extern "C"`, `asm fn`), which
 * has no body to inspect. A binding with no effect annotation may do anything,
 * so it is `kIo | kBlocking`: that conservative default is what makes a
 * `@Pure` contract fail on a call into C the author forgot to describe.
 * `@Pure` on the declaration is the escape hatch -- a promise the compiler
 * cannot check, like a `native fn` signature.
 */
inline unsigned hostBindingEffects(bool pure, bool any, unsigned bits) {
  if (pure) return kNone;
  if (any) return bits;
  return kIo | kBlocking;
}

/** One resolved call: the callee's key in `Function::name`. */
struct CallSite {
  std::string callee;
  int line = 1;
  int col = 1;
};

/** A call the compiler cannot name (a call through a value or a local). */
struct UnknownCall {
  int line = 1;
  int col = 1;
};

/**
 * An effect the body itself carries, because the callee is a builtin or a host
 * binding and has no node of its own. Keeping the name and the position is what
 * lets the diagnostic point at the page rather than at the whole function.
 */
struct BodyEffect {
  std::string source;
  unsigned bits = kNone;
  int line = 1;
  int col = 1;
};

/**
 * One analysed function. `name` is the key a call resolves against: the
 * declaration's own name at the top level, or `<module>.<name>` for a function
 * of a module, so a qualified call resolves through the same table.
 */
struct Function {
  std::string name;
  std::string display;
  int line = 1;
  int col = 1;
  /** `@IO` / `@Blocking` on the declaration. */
  unsigned declared = kNone;
  /** Effects found in the body: builtins and host bindings it calls directly. */
  unsigned body = kNone;
  /** One entry per source of `body`, in the order the calls were compiled. */
  std::vector<BodyEffect> bodyEffects;
  /** `@Pure` on the declaration. */
  bool pure = false;
  bool isAsync = false;
  std::vector<CallSite> calls;
  std::vector<UnknownCall> unknown;
};

/** One diagnostic the analysis produced. A fatal one aborts the compile. */
struct Diagnostic {
  bool fatal = false;
  std::string message;
  int line = 1;
  int col = 1;
  std::string code;
  /** Index in the vector `analyze` was handed: the function it is about. */
  std::size_t function = 0;
};

/**
 * Resolves the call graph, propagates the effects to a fixed point and answers
 * the diagnostics. A "may do" set only grows, so the iteration is monotone and
 * terminates; recursion and mutual recursion need no special case.
 */
std::vector<Diagnostic> analyze(const std::vector<Function>& functions);

}  // namespace effects
