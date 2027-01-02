#pragma once

#include <exception>
#include <string>
#include <vector>

/** One entry of a runtime error's call stack. */
struct Frame {
  std::string function;
  int line = 0;
  int col = 0;
};

/**
 * The stable identifiers a diagnostic carries.
 *
 * A tool selects a diagnostic by its code and never by its message: the message
 * is prose and changes between releases, the code is an API (a suppression
 * list, a quick fix, a filter). The vocabulary is deliberately coarse -- one
 * code per *kind* of problem, not one per message -- and adding one is
 * additive.
 */
namespace diag {

// Errors. A `CompileError` that names no code is a syntax error: most of the
// throw sites live in the parser, and a token stream that does not match the
// grammar is the family a new site is most likely to be. A semantic check
// passes `kSemantic` and the lexer `kLex`, so the default only covers the
// parser.
inline constexpr const char* kSyntax = "syntax";
inline constexpr const char* kLex = "lex";
inline constexpr const char* kSemantic = "semantic";
inline constexpr const char* kUnknownName = "unknown-name";
inline constexpr const char* kUnknownType = "unknown-type";
inline constexpr const char* kArity = "arity";
inline constexpr const char* kNotAssignable = "not-assignable";
inline constexpr const char* kDuplicateDeclaration = "duplicate-declaration";
inline constexpr const char* kUnsupported = "unsupported";
inline constexpr const char* kConstant = "constant";
inline constexpr const char* kModule = "module";
inline constexpr const char* kInternal = "internal";
// A function declared `@Pure` calls something that may do IO or block
// (`docs/language.md` §7.7.4): the declaration is a contract, so the violation
// is an error, and only a program that opted into the annotation can see it.
inline constexpr const char* kPureViolation = "pure-violation";

// Warnings.
inline constexpr const char* kUnusedMustUse = "unused-must-use";
inline constexpr const char* kDeprecated = "deprecated";
inline constexpr const char* kNoSuchField = "no-such-field";
inline constexpr const char* kDuplicateCase = "duplicate-case";
inline constexpr const char* kIntOverflow = "int-overflow";
// `@Pure` on a function that calls a value the compiler cannot name: the
// contract is unverifiable at that site, not broken.
inline constexpr const char* kEffectUnverifiable = "effect-unverifiable";
// `@IO`/`@Blocking` the body does not justify: annotation drift.
inline constexpr const char* kEffectRedundant = "effect-redundant";
// An `async fn` calling something that may block the scheduler's own thread.
inline constexpr const char* kBlockingCall = "blocking-call";

}  // namespace diag

/**
 * A lexical or syntactic error.
 *
 * The CLI reports `message` at `line`/`col` and exits with the compile-error
 * status; a tool may catch it and keep going.
 */
struct CompileError : std::exception {
  CompileError() = default;
  CompileError(std::string errorMessage, int errorLine, int errorCol)
      : message(std::move(errorMessage)), line(errorLine), col(errorCol) {}
  CompileError(std::string errorMessage, int errorLine, int errorCol, std::string errorCode)
      : message(std::move(errorMessage)),
        line(errorLine),
        col(errorCol),
        code(std::move(errorCode)) {}

  std::string message;
  int line = 1;
  int col = 1;
  // A stable identifier for the diagnostic kind, so a tool classifies it
  // without matching the message text. Defaults to `syntax`: the parser is
  // where most of the sites are.
  std::string code = diag::kSyntax;

  const char* what() const noexcept override { return message.c_str(); }
};

/**
 * A non-fatal diagnostic raised while compiling.
 *
 * Warnings never stop the compilation: they are collected so the CLI can print
 * them and the program still runs. A hard error would violate the §4.6
 * principle that inference never rejects a program that would have run.
 */
struct Warning {
  std::string message;
  int line = 1;
  int col = 1;
  // A stable identifier for the warning kind (empty when uncoded), so a tool
  // can suppress or classify it without matching the message text.
  std::string code;
};

/**
 * A runtime error raised while a program runs.
 *
 * `stack` holds the call frames innermost first, which is what the VM prints
 * under `stack trace:`; `pcall` catches the error value built from `message`.
 */
struct RuntimeError : std::exception {
  RuntimeError() = default;
  explicit RuntimeError(std::string errorMessage) : message(std::move(errorMessage)) {}

  // The trace is captured at raise time (the stack unwinds before it is
  // printed) but bounded: `stackDepth` is the real depth, and `stack` holds
  // every frame when the depth is at most `kHead + kTail`, otherwise the
  // outermost `kHead` frames (outermost first) followed by the innermost
  // `kTail` (innermost first). Copying the whole vector on every raise was
  // O(depth) for a trace the printer only ever shows as a bounded head and tail.
  static constexpr std::size_t kHead = 10;
  static constexpr std::size_t kTail = 10;

  std::string message;
  int line = 1;
  int col = 1;
  std::size_t stackDepth = 0;
  std::vector<Frame> stack;

  const char* what() const noexcept override { return message.c_str(); }
};
