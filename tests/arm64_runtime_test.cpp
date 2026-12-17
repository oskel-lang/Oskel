// Test for the arm64 runtime prelude and the scalar program lowering (PHASE
// 10.3f.3b/10.3f.3c). It checks the emitted helper/entry words, wraps the text
// in an arm64 `MH_OBJECT`, links a structural `MH_EXECUTE` and verifies that
// the two libSystem calls became stubs. It also compiles a hello, an
// arithmetic, a loop and a bool/nil/branch program through the real front end,
// lowers each to a complete image and links it. On an arm64 macOS host it runs
// every image and checks stdout; on every other host the image cannot execute,
// so only the structure is checked.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "compiler.h"
#include "frontend/lexer.h"
#include "frontend/parser.h"

#include "native/arm64_lower.h"
#include "native/link.h"
#include "native/lower.h"
#include "native/macho.h"
#include "native/object.h"
#include "native/target.h"

#if defined(__APPLE__) && defined(__aarch64__)
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static int g_failures = 0;

static void check(bool condition, const char* what) {
  if (!condition) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  } else {
    std::printf("ok: %s\n", what);
  }
}

static std::uint32_t read32(const std::vector<std::uint8_t>& b, std::size_t off) {
  return static_cast<std::uint32_t>(b[off]) | (static_cast<std::uint32_t>(b[off + 1]) << 8) |
         (static_cast<std::uint32_t>(b[off + 2]) << 16) |
         (static_cast<std::uint32_t>(b[off + 3]) << 24);
}

static std::uint64_t read64(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(b[off + i]) << (8 * i);
  return v;
}

static std::string fixedName(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::string s;
  for (std::size_t i = 0; i < 16 && b[off + i] != 0; ++i) {
    s.push_back(static_cast<char>(b[off + i]));
  }
  return s;
}

static std::size_t findCommand(const std::vector<std::uint8_t>& b, std::uint32_t want) {
  const std::uint32_t ncmds = read32(b, 16);
  std::size_t at = 32;
  for (std::uint32_t i = 0; i < ncmds; ++i) {
    if (read32(b, at) == want) return at;
    at += read32(b, at + 4);
  }
  return 0;
}

static Bytecode compileSource(const std::string& source) {
  auto tokens = lex(source);
  Parser parser(std::move(tokens), "<arm64-runtime-test>");
  auto program = parser.parseProgram();
  Compiler compiler;
  compiler.setStrictTypes(false);
  return compiler.compile(program);
}

struct Section {
  bool found = false;
  std::uint64_t addr = 0;
  std::uint64_t size = 0;
  std::uint32_t offset = 0;
  std::uint32_t reserved2 = 0;
};

static Section findSection(const std::vector<std::uint8_t>& b, const char* segName,
                           const char* sectName) {
  const std::uint32_t ncmds = read32(b, 16);
  std::size_t at = 32;
  for (std::uint32_t i = 0; i < ncmds; ++i) {
    const std::uint32_t cmd = read32(b, at);
    const std::uint32_t size = read32(b, at + 4);
    if (cmd == 0x19) {
      const std::uint32_t nsects = read32(b, at + 64);
      std::size_t sect = at + 72;
      for (std::uint32_t s = 0; s < nsects; ++s) {
        if (fixedName(b, sect) == sectName && fixedName(b, sect + 16) == segName) {
          Section out;
          out.found = true;
          out.addr = read64(b, sect + 32);
          out.size = read64(b, sect + 40);
          out.offset = read32(b, sect + 48);
          out.reserved2 = read32(b, sect + 72);
          return out;
        }
        sect += 80;
      }
    }
    at += size;
  }
  return Section{};
}

static void testPreludeWords() {
  const arm64::RuntimePrelude prelude = arm64::emitRuntimePrelude("hello\n");
  const std::vector<std::uint8_t>& text = prelude.text;

  check(prelude.externals.size() == 2, "prelude names two libSystem calls");
  if (prelude.externals.size() == 2) {
    check(
        prelude.externals[0].symbol == "write" && prelude.externals[0].kind == RelocKind::Branch26,
        "first external is a BRANCH26 to write");
    check(prelude.externals[1].symbol == "exit" && prelude.externals[1].kind == RelocKind::Branch26,
          "second external is a BRANCH26 to exit");
    check(prelude.externals[0].patchAt == 8, "write call is the third word");
    check(prelude.externals[1].patchAt == 28, "exit call follows the second prologue");
  }
  check(prelude.exports.size() == 1 && prelude.exports[0].name == "main", "prelude exports main");

  check(text.size() >= 82, "prelude carries both helpers, main and the message");
  if (text.size() < 82) return;
  check(read32(text, 0) == 0xA9BF7BFDu, "oskel_write saves x29/x30");
  check(read32(text, 4) == 0x910003FDu, "oskel_write sets the frame pointer");
  check(read32(text, 8) == 0x94000000u, "oskel_write calls write");
  check(read32(text, 12) == 0xA8C17BFDu, "oskel_write restores x29/x30");
  check(read32(text, 16) == 0xD65F03C0u, "oskel_write returns");

  check(read32(text, 20) == 0xA9BF7BFDu, "oskel_exit saves x29/x30");
  check(read32(text, 28) == 0x94000000u, "oskel_exit calls exit");
  check(read32(text, 36) == 0xD65F03C0u, "oskel_exit returns");

  check(prelude.exports[0].offset == 40, "main starts after the two helpers");
  const std::size_t main = prelude.exports[0].offset;
  check(read32(text, main + 0) == 0xA9BF7BFDu, "main saves x29/x30");
  check(read32(text, main + 4) == 0x910003FDu, "main sets the frame pointer");
  check(read32(text, main + 8) == 0xD2800020u, "main selects stdout");
  check(read32(text, main + 12) == 0x100000C1u, "main addresses the message");
  check(read32(text, main + 16) == 0xD28000C2u, "main passes the message length");
  check(read32(text, main + 20) == 0x97FFFFF1u, "main calls oskel_write");
  check(read32(text, main + 24) == 0xD2800000u, "main returns zero");
  check(read32(text, main + 32) == 0xD65F03C0u, "main returns");

  check(text.size() == main + 36 + 6, "the message follows main");
  check(std::memcmp(text.data() + main + 36, "hello\n", 6) == 0,
        "the message bytes are embedded after main");
}

static void testObjectAndImage() {
  const arm64::RuntimePrelude prelude = arm64::emitRuntimePrelude("hello\n");
  const std::vector<std::uint8_t> object = buildRelocatableObject(
      Target::macArm64(), prelude.text, {}, prelude.externals, prelude.exports);
  check(read32(object, 4) == 0x0100000Cu, "object cputype is CPU_TYPE_ARM64");
  const Section textSection = findSection(object, "__TEXT", "__text");
  check(textSection.found && textSection.size == prelude.text.size(),
        "object __text holds the prelude");

  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);

  check(read32(image, 4) == 0x0100000Cu, "image cputype is CPU_TYPE_ARM64");
  check(read32(image, 12) == 2u, "image filetype is MH_EXECUTE");
  const Section text = findSection(image, "__TEXT", "__text");
  const Section stubs = findSection(image, "__TEXT", "__stubs");
  const Section got = findSection(image, "__DATA", "__got");
  check(text.found && text.size == prelude.text.size(), "image __text holds the prelude");
  check(stubs.found && stubs.size == 24u, "image has two twelve-byte stubs");
  check(got.found && got.size == 16u, "image has two __got slots");
  if (!text.found || !stubs.found) return;

  const std::size_t main = findCommand(image, 0x80000028);
  check(main != 0, "image has LC_MAIN");
  if (main != 0) {
    check(read64(image, main + 8) == text.offset + prelude.exports[0].offset,
          "LC_MAIN enters at main, not at the first helper");
  }

  // The `bl write` and `bl exit` displacements now name the two stubs.
  for (int i = 0; i < 2; ++i) {
    const std::size_t callOffset = prelude.externals[static_cast<std::size_t>(i)].patchAt;
    const std::uint32_t word = read32(image, text.offset + callOffset);
    std::int64_t imm = static_cast<std::int64_t>(word & 0x03FFFFFFu);
    if (imm & 0x02000000) imm -= 0x04000000;
    const std::int64_t target = static_cast<std::int64_t>(text.addr + callOffset) + imm * 4;
    check(target == static_cast<std::int64_t>(stubs.addr) + i * 12,
          i == 0 ? "bl write reaches the first stub" : "bl exit reaches the second stub");
  }
}

#if defined(__APPLE__) && defined(__aarch64__)
static void runImage(const std::vector<std::uint8_t>& image, const std::string& expected,
                     const char* what) {
  char path[] = "/tmp/oskel-arm64-runtime-XXXXXX";
  const int fd = mkstemp(path);
  if (fd < 0) {
    check(false, what);
    return;
  }
  std::size_t written = 0;
  while (written < image.size()) {
    const ssize_t n = write(fd, image.data() + written, image.size() - written);
    if (n <= 0) break;
    written += static_cast<std::size_t>(n);
  }
  fchmod(fd, 0755);
  close(fd);
  if (written != image.size()) {
    check(false, what);
    unlink(path);
    return;
  }
  std::string output;
  FILE* pipe = popen(path, "r");
  bool ok = false;
  if (pipe != nullptr) {
    char buffer[256];
    std::size_t n = 0;
    while ((n = fread(buffer, 1, sizeof(buffer), pipe)) > 0) output.append(buffer, n);
    const int status = pclose(pipe);
    ok = WIFEXITED(status) && WEXITSTATUS(status) == 0 && output == expected;
  }
  unlink(path);
  if (!ok) std::printf("  expected %s, got %s\n", expected.c_str(), output.c_str());
  check(ok, what);
}

static void runImageFailure(const std::vector<std::uint8_t>& image, int expectedCode,
                            const std::string& expected, const char* what) {
  char path[] = "/tmp/oskel-arm64-runtime-XXXXXX";
  const int fd = mkstemp(path);
  if (fd < 0) {
    check(false, what);
    return;
  }
  std::size_t written = 0;
  while (written < image.size()) {
    const ssize_t n = write(fd, image.data() + written, image.size() - written);
    if (n <= 0) break;
    written += static_cast<std::size_t>(n);
  }
  fchmod(fd, 0755);
  close(fd);
  if (written != image.size()) {
    check(false, what);
    unlink(path);
    return;
  }
  std::string output;
  bool ok = false;
  const std::string command = std::string(path) + " 2>&1";
  FILE* pipe = popen(command.c_str(), "r");
  if (pipe != nullptr) {
    char buffer[256];
    std::size_t n = 0;
    while ((n = fread(buffer, 1, sizeof(buffer), pipe)) > 0) output.append(buffer, n);
    const int status = pclose(pipe);
    ok = WIFEXITED(status) && WEXITSTATUS(status) == expectedCode &&
         output.find(expected) != std::string::npos;
  }
  unlink(path);
  if (!ok)
    std::printf("  expected exit %d with %s, got %s\n", expectedCode, expected.c_str(),
                output.c_str());
  check(ok, what);
}

static void testExecution() {
  const arm64::RuntimePrelude prelude = arm64::emitRuntimePrelude("hello\n");
  const std::vector<std::uint8_t> object = buildRelocatableObject(
      Target::macArm64(), prelude.text, {}, prelude.externals, prelude.exports);
  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);
  runImage(image, "hello\n", "the prelude image writes its message");

  // The `extern "C"` thunks against the real libSystem: an int, a string
  // argument, a `cstring` return (with its NULL and its `type`), and a double.
  const arm64::Arm64Image externImage = arm64::lowerArm64Program(compileSource(kExternSource));
  runImage(linkProgram(externImage), "7 7\n5 0\ncstring\ntrue\ntrue\n",
           "the extern thunk image matches the VM");

  // The libm-backed builtins: the value each answers, the int passthrough of
  // the three rounding ones and the imports the image needs to run them.
  {
    const arm64::Arm64Image mathImage =
        arm64::lowerArm64Program(compileSource(kMathSource));
    std::vector<std::string> imported;
    for (const ExternalRef& ref : mathImage.externals) imported.push_back(ref.symbol);
    for (const char* name : {"sqrt", "floor", "ceil", "round", "pow", "sin", "cos", "exp", "log"}) {
      check(std::find(imported.begin(), imported.end(), name) != imported.end(),
            (std::string("the math image imports ") + name).c_str());
    }
    runImage(linkProgram(mathImage),
             "true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n",
             "the math image matches the VM");
  }
  // `print`/`str` of a container: the brackets, the quoted strings, the nested
  // shapes, the empty ones and the depth-8 ellipsis, all as the VM writes them.
  const arm64::Arm64Image containerImage =
      arm64::lowerArm64Program(compileSource(kContainerSource));
  runImage(linkProgram(containerImage),
           "[1, \"a\", nil, true, 1.5]\n"
           "{\"a\": [1, 2], \"b\": nil}\n"
           "[]\n"
           "{}\n"
           "[1, 2]\n"
           "[\"q\\\"uote\", \"tab\\there\"]\n"
           "[[[[[[[[[...]]]]]]]]]\n"
           "[\"a\", \"b\", \"\", \"c\"]\n",
           "the container image matches the VM");
}
#endif

static std::vector<std::uint8_t> linkProgram(const arm64::Arm64Image& lowered) {
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), lowered.text, {}, lowered.externals,
                             lowered.exports, {}, {}, lowered.functions);
  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  return linkMachOExecutable(inputs, options);
}

// The `extern "C"` fixture: an int, a string argument, a `cstring` return and a
// double, all against libSystem symbols every macOS runner exports.
static const char* const kExternSource =
    "extern \"C\" {\n"
    "  fn abs(x: int): int;\n"
    "  fn strlen(s: cstring): int;\n"
    "  fn getenv(name: cstring): cstring;\n"
    "  fn sqrt(x: double): double;\n"
    "}\n"
    "print(abs(-7), abs(7));\n"
    "print(strlen(\"hello\"), strlen(\"\"));\n"
    "print(type(getenv(\"PATH\")));\n"
    "print(getenv(\"OSKEL_NO_SUCH_VARIABLE\") == nil);\n"
    "print(sqrt(2.0) > 1.41);\n";

// The container fixture: the shapes `print`/`str` bracket, including the
// escapes and the ellipsis a cycle-less nest reaches at depth 8.
// The math fixture: a comparison per builtin, so the image's answer is visible
// without formatting a double.
static const char* const kMathSource =
    "print(floor(3.7) == 3.0);\n"
    "print(floor(3) == 3);\n"
    "print(ceil(3.2) == 4.0);\n"
    "print(round(2.5) == 3.0);\n"
    "print(sqrt(16.0) == 4.0);\n"
    "print(pow(2.0, 10.0) == 1024.0);\n"
    "print(sin(0.0) == 0.0);\n"
    "print(cos(0.0) == 1.0);\n"
    "print(exp(0.0) == 1.0);\n"
    "print(log(1.0) == 0.0);\n";

static const char* const kContainerSource =
    "print([1, \"a\", nil, true, 1.5]);\n"
    "print({\"a\": [1, 2], \"b\": nil});\n"
    "print([]);\n"
    "print({});\n"
    "print(str([1, 2]));\n"
    "print([\"q\\\"uote\", \"tab\\there\"]);\n"
    "print([[[[[[[[[[1]]]]]]]]]]);\n"
    "print(\"a,b,,c\".split(\",\"));\n";

static std::string cStringAt(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::string s;
  while (off < b.size() && b[off] != 0) s.push_back(static_cast<char>(b[off++]));
  return s;
}

// The undefined symbols of a Mach-O object: one per import its relocations name.
static std::vector<std::string> undefinedSymbols(const std::vector<std::uint8_t>& object) {
  std::vector<std::string> names;
  const std::size_t symtab = findCommand(object, 0x2);  // LC_SYMTAB
  if (symtab == 0) return names;
  const std::uint32_t symoff = read32(object, symtab + 8);
  const std::uint32_t nsyms = read32(object, symtab + 12);
  const std::uint32_t stroff = read32(object, symtab + 16);
  for (std::uint32_t i = 0; i < nsyms; ++i) {
    const std::size_t base = symoff + i * 16u;
    if ((object[base + 4] & 0x0Eu) != 0) continue;  // not N_UNDF
    std::string name = cStringAt(object, stroff + read32(object, base));
    if (!name.empty()) names.push_back(std::move(name));  // index 0 is the null symbol
  }
  return names;
}

static void testExternThunks() {
  const arm64::Arm64Image image = arm64::lowerArm64Program(compileSource(kExternSource));
  const std::vector<std::uint8_t> object = buildRelocatableObject(
      Target::macArm64(), image.text, {}, image.externals, image.exports, {}, {}, image.functions);
  const std::vector<std::string> imports = undefinedSymbols(object);
  const auto importsName = [&imports](const char* name) {
    return std::find(imports.begin(), imports.end(), name) != imports.end();
  };
  check(importsName("_abs"), "the object imports abs");
  check(importsName("_strlen"), "the object imports strlen");
  check(importsName("_getenv"), "the object imports getenv");
  check(importsName("_sqrt"), "the object imports sqrt");
  check(importsName("_malloc"), "the object imports malloc for the result boxes");

  // One `bl` per declaration reaches a stub: the thunk is what the program
  // calls, and the symbol is what the thunk calls.
  const std::vector<std::uint8_t> executable = linkProgram(image);
  const Section text = findSection(executable, "__TEXT", "__text");
  const Section stubs = findSection(executable, "__TEXT", "__stubs");
  check(text.found && stubs.found, "the extern image has __text and __stubs");
  if (text.found && stubs.found) {
    check(stubs.size == imports.size() * 12u, "the extern image has one stub per import");
    const char* wanted[] = {"abs", "strlen", "getenv", "sqrt"};
    for (const char* symbol : wanted) {
      bool reaches = false;
      for (const ExternalRef& ref : image.externals) {
        if (ref.symbol != symbol) continue;
        const std::uint32_t word = read32(executable, text.offset + ref.patchAt);
        std::int64_t imm = static_cast<std::int64_t>(word & 0x03FFFFFFu);
        if (imm & 0x02000000) imm -= 0x04000000;
        const std::int64_t target = static_cast<std::int64_t>(text.addr + ref.patchAt) + imm * 4;
        if (target >= static_cast<std::int64_t>(stubs.addr) &&
            target < static_cast<std::int64_t>(stubs.addr + stubs.size)) {
          reaches = true;
        }
      }
      check(reaches, symbol == std::string("abs")      ? "bl abs reaches a stub"
                     : symbol == std::string("strlen") ? "bl strlen reaches a stub"
                     : symbol == std::string("getenv") ? "bl getenv reaches a stub"
                                                       : "bl sqrt reaches a stub");
    }
  }

  // A shape the thunk cannot marshal is refused by name when the program calls
  // it, and an unused declaration stays harmless.
  bool refused = false;
  try {
    arm64::lowerArm64Program(compileSource(
        "extern \"C\" {\n  fn printf(fmt: cstring, ...): int;\n}\nprint(printf(\"hi\"));\n"));
  } catch (const LoweringError& error) {
    refused = std::string(error.what()).find("C variadic") != std::string::npos;
  }
  check(refused, "a used C variadic is refused by name");
  bool unusedBuilds = true;
  try {
    arm64::lowerArm64Program(compileSource(
        "extern \"C\" {\n  fn printf(fmt: cstring, ...): int;\n}\nprint(\"no call\");\n"));
  } catch (const LoweringError&) {
    unusedBuilds = false;
  }
  check(unusedBuilds, "an unused variadic declaration stays harmless");
}

static void testProgram() {
  const Bytecode hello = compileSource("print(\"hello from arm64\");\n");
  arm64::Arm64Image helloImage;
  try {
    helloImage = arm64::lowerArm64Program(hello);
  } catch (const LoweringError& error) {
    std::printf("FAIL: %s\n", error.what());
    ++g_failures;
    return;
  }
  check(!helloImage.text.empty(), "the hello program lowers to code");
  const Bytecode withFunction =
      compileSource("fn add(a: int, b: int): int { return a + b; }\nprint(add(1, 2));\n");
  const arm64::Arm64Image functionImage = arm64::lowerArm64Program(withFunction);
  check(functionImage.functions.size() == 1, "the image records the lowered function");
  if (functionImage.functions.size() == 1) {
    const Arm64Function& f = functionImage.functions.front();
    check(f.start < f.end, "the recorded function has a non-empty range");
    check(f.end <= functionImage.text.size(), "the recorded range stays inside __text");
    check(f.frame, "a function body with locals records a frame");
  }
  check(helloImage.exports.size() == 1 && helloImage.exports[0].name == "main",
        "the hello program exports main");
  // The *set* of libSystem symbols, not the number of relocation entries: a
  // helper that calls `malloc` twice adds an entry without adding a dependency,
  // and a new name is what would change the image's portability.
  {
    std::vector<std::string> imported;
    for (const ExternalRef& ref : helloImage.externals) imported.push_back(ref.symbol);
    std::sort(imported.begin(), imported.end());
    imported.erase(std::unique(imported.begin(), imported.end()), imported.end());
    const std::vector<std::string> expected = {"exit",   "fmod",   "malloc", "snprintf",
                                               "strtod", "strtof", "write"};
    check(imported == expected, "the hello program imports only the libSystem symbols it needs");
  }
  bool hasWrite = false;
  bool hasExit = false;
  bool hasMalloc = false;
  bool hasFmod = false;
  bool hasSnprintf = false;
  bool hasStrtod = false;
  bool hasStrtof = false;
  for (const ExternalRef& ref : helloImage.externals) {
    if (ref.symbol == "write") hasWrite = true;
    if (ref.symbol == "exit") hasExit = true;
    if (ref.symbol == "malloc") hasMalloc = true;
    if (ref.symbol == "fmod") hasFmod = true;
    if (ref.symbol == "snprintf") hasSnprintf = true;
    if (ref.symbol == "strtod") hasStrtod = true;
    if (ref.symbol == "strtof") hasStrtof = true;
  }
  check(hasWrite && hasExit && hasMalloc && hasFmod && hasSnprintf && hasStrtod && hasStrtof,
        "the hello program imports write, exit, malloc, fmod, snprintf, strtod and strtof");
  const std::vector<std::uint8_t> helloExecutable = linkProgram(helloImage);
  check(read32(helloExecutable, 4) == 0x0100000Cu, "the hello image is arm64");
  check(read32(helloExecutable, 12) == 2u, "the hello image is MH_EXECUTE");
  const Section helloText = findSection(helloExecutable, "__TEXT", "__text");
  check(helloText.found && helloText.size == helloImage.text.size(),
        "the hello image holds the lowered text");

  const Bytecode arithmetic = compileSource("print(1 + 2 * 3);\n");
  const arm64::Arm64Image arithmeticImage = arm64::lowerArm64Program(arithmetic);
  const std::vector<std::uint8_t> arithmeticExecutable = linkProgram(arithmeticImage);
  check(read32(arithmeticExecutable, 12) == 2u, "the arithmetic image is MH_EXECUTE");

  const Bytecode loop = compileSource(
      "var i = 0;\n"
      "while (i < 3) {\n"
      "  print(i);\n"
      "  i = i + 1;\n"
      "}\n");
  const arm64::Arm64Image loopImage = arm64::lowerArm64Program(loop);
  const std::vector<std::uint8_t> loopExecutable = linkProgram(loopImage);
  check(read32(loopExecutable, 12) == 2u, "the loop image is MH_EXECUTE");

  const Bytecode scalars = compileSource(
      "print(true, false, nil);\n"
      "print(7 / 2, 7 % 2, 7 - 9);\n"
      "if (true) { print(\"yes\"); } else { print(\"no\"); }\n");
  const arm64::Arm64Image scalarsImage = arm64::lowerArm64Program(scalars);
  const std::vector<std::uint8_t> scalarsExecutable = linkProgram(scalarsImage);
  check(read32(scalarsExecutable, 12) == 2u, "the scalar image is MH_EXECUTE");

  // Top-level functions: parameters, recursion, a loop with locals, a bool and
  // a string return, and a call in an expression. Each closure is a bare
  // 32-byte header in the root's frame; the callee binds its parameters from
  // the caller's argument window.
  const Bytecode functions = compileSource(
      "fn add(a, b) { return a + b; }\n"
      "fn fib(n) { if (n < 2) { return n; } return fib(n - 1) + fib(n - 2); }\n"
      "fn sum(n) { var i = 0; var s = 0; while (i < n) { s = s + i; i = i + 1; } return s; }\n"
      "fn even(n) { return n % 2 == 0; }\n"
      "fn greeting() { return \"hi\"; }\n"
      "fn square(x) { return x * x; }\n"
      "fn same(a, b) { return a == b; }\n"
      "fn isnil(x) { if (x == nil) { return 1; } return 0; }\n"
      "print(add(2, 3));\n"
      "print(fib(10));\n"
      "print(sum(5));\n"
      "print(even(4), even(5));\n"
      "print(greeting());\n"
      "print(square(3) + square(4));\n"
      "print(same(\"hi\", \"hi\"), same(\"hi\", \"ho\"));\n"
      "print(isnil(nil), isnil(0));\n"
      "print(same(1, nil), same(true, 1));\n");
  const arm64::Arm64Image functionsImage = arm64::lowerArm64Program(functions);
  const std::vector<std::uint8_t> functionsExecutable = linkProgram(functionsImage);
  check(read32(functionsExecutable, 12) == 2u, "the functions image is MH_EXECUTE");
  check(functionsImage.exports.size() == 1 && functionsImage.exports[0].name == "main",
        "the functions image exports main");

  // Captures: a nested function reads and writes a local of its parent through
  // a shared cell, a closure returned from its frame keeps the cell alive, and
  // a grandchild re-exports the parent's upvalue.
  const Bytecode captures = compileSource(
      "fn counter(start) {\n"
      "  var n = start;\n"
      "  fn next() { n = n + 1; return n; }\n"
      "  return next;\n"
      "}\n"
      "fn pair() {\n"
      "  var v = 0;\n"
      "  fn inc() { v = v + 1; }\n"
      "  fn get() { return v; }\n"
      "  inc(); inc();\n"
      "  return get();\n"
      "}\n"
      "fn outer(x) {\n"
      "  fn mid() {\n"
      "    fn inner() { return x + 1; }\n"
      "    return inner;\n"
      "  }\n"
      "  let f = mid();\n"
      "  return f();\n"
      "}\n"
      "let c = counter(10);\n"
      "print(c());\n"
      "print(c());\n"
      "let d = counter(100);\n"
      "print(d());\n"
      "print(pair());\n"
      "print(outer(41));\n");
  const arm64::Arm64Image capturesImage = arm64::lowerArm64Program(captures);
  const std::vector<std::uint8_t> capturesExecutable = linkProgram(capturesImage);
  check(read32(capturesExecutable, 12) == 2u, "the captures image is MH_EXECUTE");
  // A function value prints the display the closure carries, like the VM's
  // `<fn name>`.
  const Bytecode functionDisplay = compileSource(
      "fn add(a, b) { return a + b; }\n"
      "print(add);\n"
      "let f = add;\n"
      "print(f);\n");
  const arm64::Arm64Image functionDisplayImage = arm64::lowerArm64Program(functionDisplay);
  const std::vector<std::uint8_t> functionDisplayExecutable = linkProgram(functionDisplayImage);
  check(read32(functionDisplayExecutable, 12) == 2u, "the function display image is MH_EXECUTE");

  // Float/double arithmetic: the int fast path stays, a Float/Double operand
  // promotes to binary64, a Float result rounds back to binary32, and the
  // comparisons follow the VM's `lessThan` rules.
  const Bytecode numeric = compileSource(
      "print(1.5f + 1.5f == 3.0);\n"
      "print(0.1f + 0.2f == 0.3f);\n"
      "print(0.1 + 0.2 == 0.3);\n"
      "print(0.1f == 0.1);\n"
      "print(1.5f == 1.5);\n"
      "print(1.5 + 1.5 == 3.0);\n"
      "print(1 + 1.5f == 2.5);\n"
      "print(2 * 3 == 6);\n"
      "print(7 % 2.5 == 2.0);\n"
      "print(7.5 % 2 == 1.5);\n"
      "print(1.0 / 4.0 == 0.25);\n"
      "print(1 < 1.5);\n"
      "print(2.0 > 1);\n"
      "print(1.5 <= 1.5);\n"
      "print(1.5 >= 2.5);\n"
      "print(2 == 2.0);\n"
      "print(2 != 2.0);\n"
      "print(-1.5 == -1.5);\n"
      "print(-1.5f == -1.5f);\n");
  const arm64::Arm64Image numericImage = arm64::lowerArm64Program(numeric);
  const std::vector<std::uint8_t> numericExecutable = linkProgram(numericImage);
  check(read32(numericExecutable, 12) == 2u, "the numeric image is MH_EXECUTE");
  // Float/double printing: the shortest round-trip text, the fixed/scientific
  // choice of `std::to_chars`, and the inf/nan/zero special cases.
  const Bytecode floatPrint = compileSource(
      "print(1.5);\n"
      "print(0.1);\n"
      "print(0.1f);\n"
      "print(100.0);\n"
      "print(1e20);\n"
      "print(1e-7);\n"
      "print(-2.5);\n"
      "print(1.0 / 3.0);\n"
      "print(1.0f / 3.0f);\n"
      "print(0.0);\n"
      "print(-0.0);\n"
      "print(1e308 * 10);\n"
      "print(-1e308 * 10);\n"
      "print(1e308 * 10 - 1e308 * 10);\n"
      "print(123456789012345680.0);\n"
      "print(0.000123);\n"
      "print(2.5e-10);\n"
      "print(-0.5f);\n"
      "print(1.25e300);\n");
  const arm64::Arm64Image floatPrintImage = arm64::lowerArm64Program(floatPrint);
  const std::vector<std::uint8_t> floatPrintExecutable = linkProgram(floatPrintImage);
  check(read32(floatPrintExecutable, 12) == 2u, "the float print image is MH_EXECUTE");

  // A wrong arity is a run-time error the callee raises: `f` is a value, so the
  // compile-time call check cannot see it and the prologue's guard must.
  const Bytecode arity = compileSource(
      "fn add(a, b) { return a + b; }\n"
      "let f = add;\n"
      "f(1);\n");
  const arm64::Arm64Image arityImage = arm64::lowerArm64Program(arity);
  const std::vector<std::uint8_t> arityExecutable = linkProgram(arityImage);
  check(read32(arityExecutable, 12) == 2u, "the arity image is MH_EXECUTE");

  // A variadic function packs its extras into a fixed array; the body reads
  // `length` and indexes it. The arity guard accepts `fixed` or more and the
  // message says so.
  const Bytecode variadic = compileSource(
      "fn sum(rest: int...): int {\n"
      "  var total = 0;\n"
      "  var i = 0;\n"
      "  while (i < rest.length) {\n"
      "    total = total + rest[i];\n"
      "    i = i + 1;\n"
      "  }\n"
      "  return total;\n"
      "}\n"
      "fn head(first: int, rest: int...): int { return first + rest.length; }\n"
      "print(sum());\n"
      "print(sum(1));\n"
      "print(sum(1, 2, 3));\n"
      "print(sum(10, 20, 30, 40));\n"
      "print(head(10, 20, 30));\n"
      "print(head(5));\n");
  const arm64::Arm64Image variadicImage = arm64::lowerArm64Program(variadic);
  const std::vector<std::uint8_t> variadicExecutable = linkProgram(variadicImage);
  check(read32(variadicExecutable, 12) == 2u, "the variadic image is MH_EXECUTE");

  const Bytecode variadicArity = compileSource(
      "fn head(first: int, rest: int...): int { return first + rest.length; }\n"
      "let f = head;\n"
      "f();\n");
  const arm64::Arm64Image variadicArityImage = arm64::lowerArm64Program(variadicArity);
  const std::vector<std::uint8_t> variadicArityExecutable = linkProgram(variadicArityImage);
  check(read32(variadicArityExecutable, 12) == 2u, "the variadic arity image is MH_EXECUTE");

  const Bytecode arrays = compileSource(
      "let a = [10, 20, 30];\n"
      "print(a[0]);\n"
      "print(a[2]);\n"
      "print(a[-1]);\n"
      "print(a.length);\n"
      "a[1] = 99;\n"
      "print(a[1]);\n"
      "a[3] = 40;\n"
      "print(a.length);\n"
      "var total = 0;\n"
      "for x in a { total = total + x; }\n"
      "print(total);\n");
  const arm64::Arm64Image arraysImage = arm64::lowerArm64Program(arrays);
  const std::vector<std::uint8_t> arraysExecutable = linkProgram(arraysImage);
  check(read32(arraysExecutable, 12) == 2u, "the array image is MH_EXECUTE");

  const Bytecode maps = compileSource(
      "let m = {\"a\": 1, \"b\": 2};\n"
      "print(m[\"a\"]);\n"
      "print(m[\"b\"]);\n"
      "print(m[\"z\"]);\n"
      "print(m.length);\n"
      "m[\"a\"] = 10;\n"
      "print(m[\"a\"]);\n"
      "m[\"c\"] = 3;\n"
      "print(m.length);\n"
      "var total = 0;\n"
      "for k, v in m { total = total + v; }\n"
      "print(total);\n"
      "print(m.a);\n"
      "m.d = 4;\n"
      "print(m.d);\n"
      "let g = {};\n"
      "g[\"k0\"] = 0;\n"
      "g[\"k1\"] = 2;\n"
      "g[\"k2\"] = 4;\n"
      "g[\"k3\"] = 6;\n"
      "g[\"k4\"] = 8;\n"
      "g[\"k5\"] = 10;\n"
      "g[\"k6\"] = 12;\n"
      "g[\"k7\"] = 14;\n"
      "g[\"k8\"] = 16;\n"
      "g[\"k9\"] = 18;\n"
      "print(g.length);\n"
      "var gs = 0;\n"
      "for k, v in g { gs = gs + v; }\n"
      "print(gs);\n"
      "print(g[\"k9\"]);\n");
  const arm64::Arm64Image mapsImage = arm64::lowerArm64Program(maps);
  const std::vector<std::uint8_t> mapsExecutable = linkProgram(mapsImage);
  check(read32(mapsExecutable, 12) == 2u, "the map image is MH_EXECUTE");

  const Bytecode strings = compileSource(
      "print(\"ab\" + \"cd\");\n"
      "print(\"h\xC3\xA9llo\".length);\n"
      "print(\"h\xC3\xA9llo\".byteLength);\n"
      "print(\"abc\"[1]);\n"
      "print(\"h\xC3\xA9llo\"[1]);\n"
      "print(\"abc\"[-1]);\n"
      "for c in \"h\xC3\xA9llo\" { print(c); }\n"
      "print(\"a\" < \"b\");\n"
      "print(\"b\" <= \"a\");\n"
      "print(\"abc\" == \"abc\");\n"
      "var s = \"foo\";\n"
      "s = s + \"bar\";\n"
      "print(s);\n"
      "print(\"a\" + \"b\" + \"c\");\n");
  const arm64::Arm64Image stringsImage = arm64::lowerArm64Program(strings);
  const std::vector<std::uint8_t> stringsExecutable = linkProgram(stringsImage);
  check(read32(stringsExecutable, 12) == 2u, "the string image is MH_EXECUTE");

  const Bytecode toString = compileSource(
      "print(str(42));\n"
      "print(str(-7));\n"
      "print(str(1.5));\n"
      "print(str(2.0));\n"
      "print(str(0.1));\n"
      "print(str(true));\n"
      "print(str(nil));\n"
      "print(str(\"hi\"));\n"
      "print(\"x\" + str(3));\n"
      "let n = 3;\n"
      "print(\"n=${n}\");\n"
      "fn f(): int { return 1; }\n"
      "print(str(f));\n");
  const arm64::Arm64Image toStringImage = arm64::lowerArm64Program(toString);
  const std::vector<std::uint8_t> toStringExecutable = linkProgram(toStringImage);
  check(read32(toStringExecutable, 12) == 2u, "the str image is MH_EXECUTE");
  const Bytecode slices = compileSource(
      "let a = [10, 20, 30, 40, 50];\n"
      "let r1 = a[1:3];\n"
      "print(r1.length);\n"
      "print(r1[0]);\n"
      "print(r1[1]);\n"
      "let r2 = a[::-1];\n"
      "print(r2.length);\n"
      "print(r2[0]);\n"
      "print(r2[4]);\n"
      "let r3 = a[::2];\n"
      "print(r3.length);\n"
      "print(r3[0]);\n"
      "print(r3[1]);\n"
      "print(r3[2]);\n"
      "let r4 = a[-2:];\n"
      "print(r4.length);\n"
      "print(r4[0]);\n"
      "print(r4[1]);\n"
      "let s = \"hello\";\n"
      "print(s[1:3]);\n"
      "print(s[:2]);\n"
      "print(s[2:]);\n"
      "print(s[-2:]);\n"
      "print(s[::-1]);\n"
      "print(s[::2]);\n");
  const arm64::Arm64Image slicesImage = arm64::lowerArm64Program(slices);
  const std::vector<std::uint8_t> slicesExecutable = linkProgram(slicesImage);
  check(read32(slicesExecutable, 12) == 2u, "the slice image is MH_EXECUTE");
  const Bytecode methods = compileSource(
      "let s = \"hello world\";\n"
      "print(s.contains(\"world\"));\n"
      "print(s.contains(\"xyz\"));\n"
      "print(s.startsWith(\"hell\"));\n"
      "print(s.endsWith(\"world\"));\n"
      "print(s.indexOf(\"world\"));\n"
      "print(s.indexOf(\"o\"));\n"
      "print(\"h\xC3\xA9llo\".indexOf(\"llo\"));\n");
  const arm64::Arm64Image methodsImage = arm64::lowerArm64Program(methods);
  const std::vector<std::uint8_t> methodsExecutable = linkProgram(methodsImage);
  check(read32(methodsExecutable, 12) == 2u, "the string methods image is MH_EXECUTE");

  // The case/split/pad surface shares the byte and code-point helpers above:
  // `upper`/`lower` map through the same Unicode runs the VM reads, `split`
  // has the VM's whitespace, separator and empty-separator shapes, `lines`
  // drops one trailing `\r` and no trailing empty line, and `pad*` cycles the
  // fill's code points. The expected text is the VM's own output.
  const Bytecode stringCases = compileSource(
      "fn show(items: any): void {\n"
      "  print(items.length);\n"
      "  var i = 0;\n"
      "  while (i < items.length) {\n"
      "    print(items[i]);\n"
      "    i += 1;\n"
      "  }\n"
      "}\n"
      "print(\"Hello, World\".upper());\n"
      "print(\"Hello, World\".lower());\n"
      "show(\"a,b,,c\".split(\",\"));\n"
      "show(\"\".split(\",\"));\n"
      "show(\"  a  b \".split());\n"
      "show(\"\".split());\n"
      "print(\"\xCE\xB1\xCE\xB2\xCE\xB3\".upper());\n"
      "print(\"\xCE\x91\xCE\x92\xCE\x93\".lower());\n"
      "show(\"a\\r\\nb\\nc\".lines());\n"
      "show(\"a\\n\\nb\\n\".lines());\n"
      "print(\"banana\".replace(\"an\", \"AN\"));\n"
      "print(\"banana\".replaceFirst(\"an\", \"AN\"));\n"
      "print(\"x\".padStart(5));\n"
      "print(\"x\".padStart(5, \"ab\"));\n"
      "print(\"x\".padEnd(5, \"\xCE\xB1\xCE\xB2\"));\n");
  const arm64::Arm64Image stringCasesImage = arm64::lowerArm64Program(stringCases);
  const std::vector<std::uint8_t> stringCasesExecutable = linkProgram(stringCasesImage);
  check(read32(stringCasesExecutable, 12) == 2u, "the string case/split image is MH_EXECUTE");
  const Bytecode stringEdges = compileSource(
      "print(\"aaa\".replace(\"a\", \"\"));\n"
      "print(\"abc\".replace(\"abc\", \"xy\"));\n"
      "print(\"abc\".replace(\"b\", \"\"));\n"
      "print(\"abc\".replaceFirst(\"z\", \"y\"));\n"
      "print(\"abc\".replaceFirst(\"b\", \"zz\"));\n"
      "print(\"\xC4\xB1\".upper());\n"
      "print(\"\xC3\x9F\".upper());\n"
      "print(\"\xC7\x86\".upper());\n"
      "print(\"\xCE\xA3\".lower());\n"
      "print(\"\xCF\x82\".upper());\n"
      "print(\"x\".padStart(1));\n"
      "print(\"x\".padStart(0));\n"
      "print(\"\".padStart(3, \"ab\"));\n"
      "fn show(items: any): void {\n"
      "  print(items.length);\n"
      "  var i = 0;\n"
      "  while (i < items.length) {\n"
      "    print(items[i]);\n"
      "    i += 1;\n"
      "  }\n"
      "}\n"
      "show(\"a,\".split(\",\"));\n"
      "show(\",a\".split(\",\"));\n"
      "show(\"a\".split(\"a\"));\n"
      "show(\"a b  c\".split());\n"
      "show(\"\\n\".lines());\n"
      "show(\"\\r\\n\".lines());\n"
      "show(\"\".lines());\n"
      "show(\"a\\r\\n\".lines());\n");
  const arm64::Arm64Image stringEdgesImage = arm64::lowerArm64Program(stringEdges);
  const std::vector<std::uint8_t> stringEdgesExecutable = linkProgram(stringEdgesImage);
  check(read32(stringEdgesExecutable, 12) == 2u, "the string edge image is MH_EXECUTE");
  const Bytecode replaceEmpty = compileSource("\"abc\".replace(\"\", \"x\");\n");
  const arm64::Arm64Image replaceEmptyImage = arm64::lowerArm64Program(replaceEmpty);
  const std::vector<std::uint8_t> replaceEmptyExecutable = linkProgram(replaceEmptyImage);
  check(read32(replaceEmptyExecutable, 12) == 2u, "the empty search text image is MH_EXECUTE");
  const Bytecode padEmpty = compileSource("\"x\".padStart(3, \"\");\n");
  const arm64::Arm64Image padEmptyImage = arm64::lowerArm64Program(padEmpty);
  const std::vector<std::uint8_t> padEmptyExecutable = linkProgram(padEmptyImage);
  check(read32(padEmptyExecutable, 12) == 2u, "the empty fill image is MH_EXECUTE");
  const Bytecode splitArity = compileSource("\"a\".split(\"a\", 1);\n");
  const arm64::Arm64Image splitArityImage = arm64::lowerArm64Program(splitArity);
  const std::vector<std::uint8_t> splitArityExecutable = linkProgram(splitArityImage);
  check(read32(splitArityExecutable, 12) == 2u, "the split arity image is MH_EXECUTE");

  // Every argument error quotes the VM's own wording: the method, the expected
  // shape and the actual type, which the type-name helper renders from the tag.
  const auto failureImage = [](const char* source) {
    const Bytecode code = compileSource(source);
    return linkProgram(arm64::lowerArm64Program(code));
  };
  const std::vector<std::uint8_t> containsTypeExecutable = failureImage("\"a\".contains(1);\n");
  check(read32(containsTypeExecutable, 12) == 2u, "the contains type image is MH_EXECUTE");
  const std::vector<std::uint8_t> repeatTypeExecutable = failureImage("\"a\".repeat(\"x\");\n");
  check(read32(repeatTypeExecutable, 12) == 2u, "the repeat type image is MH_EXECUTE");
  const std::vector<std::uint8_t> substrTypeExecutable = failureImage("\"a\".substr(0, \"x\");\n");
  check(read32(substrTypeExecutable, 12) == 2u, "the substr type image is MH_EXECUTE");
  const std::vector<std::uint8_t> padFillTypeExecutable = failureImage("\"a\".padStart(3, 1);\n");
  check(read32(padFillTypeExecutable, 12) == 2u, "the pad fill type image is MH_EXECUTE");
  const std::vector<std::uint8_t> splitTypeExecutable = failureImage("\"a\".split(1);\n");
  check(read32(splitTypeExecutable, 12) == 2u, "the split type image is MH_EXECUTE");
  const std::vector<std::uint8_t> charsArityExecutable = failureImage("\"a\".chars(1);\n");
  check(read32(charsArityExecutable, 12) == 2u, "the chars arity image is MH_EXECUTE");
  const std::vector<std::uint8_t> substrArityExecutable = failureImage("\"a\".substr();\n");
  check(read32(substrArityExecutable, 12) == 2u, "the substr arity image is MH_EXECUTE");

  // The `Core` builtins the fixture file exercises only on the happy path: the
  // type-name table, its map branch and the three argument tails.
  const Bytecode coreBuiltins = compileSource(
      "print(type(1));\n"
      "print(type(\"a\"));\n"
      "print(type([1]));\n"
      "print(type({}));\n"
      "print(type(nil));\n"
      "print(type(true));\n"
      "print(type(1.5));\n"
      "print(len(\"h\xC3\xA9llo\"));\n"
      "print(len([1, 2, 3]));\n"
      "print(len({\"a\": 1}));\n"
      "print(ord(\"A\"));\n"
      "print(ord(\"\xE2\x82\xAC\"));\n"
      "print(chr(65));\n"
      "print(chr(8364));\n");
  const arm64::Arm64Image coreBuiltinsImage = arm64::lowerArm64Program(coreBuiltins);
  const std::vector<std::uint8_t> coreBuiltinsExecutable = linkProgram(coreBuiltinsImage);
  check(read32(coreBuiltinsExecutable, 12) == 2u, "the core builtins image is MH_EXECUTE");
  const std::vector<std::uint8_t> ordTypeExecutable = failureImage("ord(1);\n");
  check(read32(ordTypeExecutable, 12) == 2u, "the ord type image is MH_EXECUTE");
  const std::vector<std::uint8_t> lenTypeExecutable = failureImage("len(1.5);\n");
  check(read32(lenTypeExecutable, 12) == 2u, "the len type image is MH_EXECUTE");
  const std::vector<std::uint8_t> chrTypeExecutable = failureImage("chr(\"x\");\n");
  check(read32(chrTypeExecutable, 12) == 2u, "the chr type image is MH_EXECUTE");
  const std::vector<std::uint8_t> ordSingleExecutable = failureImage("ord(\"ab\");\n");
  check(read32(ordSingleExecutable, 12) == 2u, "the ord single-character image is MH_EXECUTE");

#if defined(__APPLE__) && defined(__aarch64__)
  runImage(helloExecutable, "hello from arm64\n", "the hello program prints its string");
  runImage(arithmeticExecutable, "7\n", "the arithmetic program prints 7");
  runImage(loopExecutable, "0\n1\n2\n", "the loop program prints 0, 1, 2");
  runImage(scalarsExecutable, "true false nil\n3 1 -2\nyes\n",
           "the scalar program prints bools, nil, division and a branch");
  runImage(functionsExecutable, "5\n55\n10\ntrue false\nhi\n25\ntrue false\n1 0\nfalse false\n",
           "the functions program calls, recurses and returns");
  runImage(capturesExecutable, "11\n12\n101\n2\n42\n",
           "the captures program shares cells and keeps a closure alive");
  runImage(functionDisplayExecutable, "<fn add>\n<fn add>\n", "a function value prints <fn name>");
  runImage(numericExecutable,
           "true\ntrue\nfalse\nfalse\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n"
           "true\ntrue\ntrue\nfalse\ntrue\nfalse\ntrue\ntrue\n",
           "float/double arithmetic matches the VM");
  runImage(floatPrintExecutable,
           "1.5\n0.1\n0.1\n100\n1e+20\n1e-07\n-2.5\n0.3333333333333333\n"
           "0.33333334\n0\n-0\ninf\n-inf\nnan\n123456789012345680\n0.000123\n"
           "2.5e-10\n-0.5\n1.25e+300\n",
           "float/double printing matches the VM");
  runImageFailure(arityExecutable, 70, "add() expects 2 arguments, got 1",
                  "a wrong arity exits 70 with the function's message");
  runImage(variadicExecutable, "0\n1\n6\n100\n12\n5\n", "variadic packing matches the VM");
  runImageFailure(variadicArityExecutable, 70, "head() expects 1 argument or more, got 0",
                  "a variadic arity guard names the minimum and the count");
  runImage(arraysExecutable, "10\n30\n30\n3\n99\n4\n179\n",
           "array literals, indexing, appends and for-in match the VM");
  runImage(mapsExecutable, "1\n2\nnil\n2\n10\n3\n15\n10\n4\n10\n90\n18\n",
           "map literals, keyed access, for key/value and growth match the VM");
  runImage(stringsExecutable,
           "abcd\n5\n6\nb\nÃ©\nc\nh\nÃ©\nl\nl\no\ntrue\nfalse\ntrue\nfoobar\nabc\n",
           "string concat, length, indexing, iteration and comparison match the VM");
  runImage(toStringExecutable, "42\n-7\n1.5\n2\n0.1\ntrue\nnil\nhi\nx3\nn=3\n<fn f>\n",
           "str() over int, float, bool, nil, string, function and interpolation match the VM");
  runImage(stringCasesExecutable,
           "HELLO, WORLD\n"
           "hello, world\n"
           "4\n"
           "a\n"
           "b\n"
           "\n"
           "c\n"
           "1\n"
           "\n"
           "2\n"
           "a\n"
           "b\n"
           "0\n"
           "ΑΒΓ\n"
           "αβγ\n"
           "3\n"
           "a\n"
           "b\n"
           "c\n"
           "3\n"
           "a\n"
           "\n"
           "b\n"
           "bANANa\n"
           "bANana\n"
           "    x\n"
           "ababx\n"
           "xαβαβ\n",
           "upper/lower, split, lines, replace and pad match the VM");
  runImage(stringEdgesExecutable,
           "\n"
           "xy\n"
           "ac\n"
           "abc\n"
           "azzc\n"
           "I\n"
           "ß\n"
           "Ǆ\n"
           "σ\n"
           "Σ\n"
           "x\n"
           "x\n"
           "aba\n"
           "2\n"
           "a\n"
           "\n"
           "2\n"
           "\n"
           "a\n"
           "2\n"
           "\n"
           "\n"
           "3\n"
           "a\n"
           "b\n"
           "c\n"
           "1\n"
           "\n"
           "1\n"
           "\n"
           "0\n"
           "1\n"
           "a\n",
           "the string edge cases match the VM");
  runImageFailure(replaceEmptyExecutable, 70, "replace() search text cannot be empty",
                  "an empty search text names the method and the rule");
  runImageFailure(padEmptyExecutable, 70, "padStart() fill cannot be empty",
                  "an empty fill names the method and the rule");
  runImageFailure(splitArityExecutable, 70, "split() expects between 0 and 1 arguments, got 2",
                  "a wrong split arity reports the range and the count");
  runImageFailure(containsTypeExecutable, 70, "contains() expects a string text, got 'int'",
                  "a wrong contains argument quotes the method and the type");
  runImageFailure(repeatTypeExecutable, 70, "repeat() expects an integer count, got 'string'",
                  "a wrong repeat argument quotes the method and the type");
  runImageFailure(substrTypeExecutable, 70, "substr() expects an integer length, got 'string'",
                  "a wrong substr length quotes the method and the type");
  runImageFailure(padFillTypeExecutable, 70, "padStart() expects a string fill, got 'int'",
                  "a wrong pad fill quotes the method and the type");
  runImageFailure(splitTypeExecutable, 70, "split() expects a string separator, got 'int'",
                  "a wrong split separator quotes the method and the type");
  runImageFailure(charsArityExecutable, 70, "chars() expects 0 arguments, got 1",
                  "a wrong chars arity reports the count");
  runImageFailure(substrArityExecutable, 70, "substr() expects between 1 and 2 arguments, got 0",
                  "a wrong substr arity reports the range and the count");
  runImage(coreBuiltinsExecutable,
           "int\nstring\narray\nmap\nnil\nbool\ndouble\n5\n3\n1\n65\n8364\nA\n\xE2\x82\xAC\n",
           "type(), len(), ord() and chr() match the VM");
  runImageFailure(ordTypeExecutable, 70, "ord() expects a string argument, got 'int'",
                  "a wrong ord argument quotes the method and the type");
  runImageFailure(lenTypeExecutable, 70, "len() is not defined for values of type 'double'",
                  "len() names the value's type");
  runImageFailure(chrTypeExecutable, 70, "chr() expects an integer argument, got 'string'",
                  "a wrong chr argument quotes the method and the type");
  runImageFailure(ordSingleExecutable, 70, "ord() expects a single-character string",
                  "ord() rejects a multi-character string");
  runImage(slicesExecutable,
           "2\n20\n30\n5\n50\n10\n3\n10\n30\n50\n2\n40\n50\nel\nhe\nllo\nlo\nolleh\nhlo\n",
           "array and string slicing matches the VM");
  runImage(methodsExecutable, "true\nfalse\ntrue\ntrue\n6\n4\n2\n",
           "string contains/startsWith/endsWith/indexOf match the VM");
  const Bytecode repeatReverse = compileSource(
      "print(\"ab\".repeat(3));\n"
      "print(\"x\".repeat(0));\n"
      "print(\"h\xC3\xA9llo\".reversed());\n"
      "print(\"abc\".reversed());\n");
  const arm64::Arm64Image repeatReverseImage = arm64::lowerArm64Program(repeatReverse);
  const std::vector<std::uint8_t> repeatReverseExecutable = linkProgram(repeatReverseImage);
  check(read32(repeatReverseExecutable, 12) == 2u, "the repeat/reversed image is MH_EXECUTE");
  runImage(repeatReverseExecutable, "ababab\n\noll\xC3\xA9h\ncba\n",
           "string repeat/reversed match the VM");
  const Bytecode trim = compileSource(
      "print(\"  hi  \".trim());\n"
      "print(\"  hi  \".trimStart());\n"
      "print(\"  hi  \".trimEnd());\n"
      "print(\"   \".trim());\n"
      "print(\"h\xC3\xA9llo \xE3\x80\x80\".trim());\n");
  const arm64::Arm64Image trimImage = arm64::lowerArm64Program(trim);
  const std::vector<std::uint8_t> trimExecutable = linkProgram(trimImage);
  check(read32(trimExecutable, 12) == 2u, "the trim image is MH_EXECUTE");
  runImage(trimExecutable, "hi\nhi  \n  hi\n\nh\xC3\xA9llo\n",
           "string trim/trimStart/trimEnd match the VM");
  const Bytecode substr = compileSource(
      "print(\"h\xC3\xA9llo\".substr(1));\n"
      "print(\"h\xC3\xA9llo\".substr(1, 3));\n"
      "print(\"h\xC3\xA9llo\".substr(-2));\n"
      "print(\"h\xC3\xA9llo\".substr(10));\n"
      "print(\"h\xC3\xA9llo\".substr(0, 100));\n");
  const arm64::Arm64Image substrImage = arm64::lowerArm64Program(substr);
  const std::vector<std::uint8_t> substrExecutable = linkProgram(substrImage);
  check(read32(substrExecutable, 12) == 2u, "the substr image is MH_EXECUTE");
  runImage(substrExecutable, "\xC3\xA9llo\n\xC3\xA9ll\nlo\n\nh\xC3\xA9llo\n",
           "string substr matches the VM");
  const Bytecode chars = compileSource(
      "let cs = \"h\xC3\xA9llo\".chars();\n"
      "print(cs[0]);\n"
      "print(cs[1]);\n"
      "print(cs[4]);\n"
      "let a = \"abc\".chars();\n"
      "print(a[2]);\n");
  const arm64::Arm64Image charsImage = arm64::lowerArm64Program(chars);
  const std::vector<std::uint8_t> charsExecutable = linkProgram(charsImage);
  check(read32(charsExecutable, 12) == 2u, "the chars image is MH_EXECUTE");
  runImage(charsExecutable, "h\n\xC3\xA9\no\nc\n", "string chars matches the VM");
  // The `Core` builtins: the type-name table (a class instance reports its
  // class), the three `len` shapes, `ord` over one- to four-byte code points
  // and `chr` back to the same text.
  const Bytecode core = compileSource(
      "class P {\n"
      "  var x = 1;\n"
      "}\n"
      "print(type(1));\n"
      "print(type(1.5));\n"
      "print(type(1.5f));\n"
      "print(type(true));\n"
      "print(type(nil));\n"
      "print(type(\"s\"));\n"
      "print(type([1]));\n"
      "print(type({\"a\": 1}));\n"
      "print(type(1..3));\n"
      "print(type(fn () => 1));\n"
      "print(type(P()));\n"
      "print(len(\"h\xC3\xA9llo\"));\n"
      "print(len([1, 2, 3]));\n"
      "print(len({\"a\": 1, \"b\": 2}));\n"
      "print(ord(\"A\"));\n"
      "print(ord(\"\xC3\xA9\"));\n"
      "print(ord(\"\xE2\x82\xAC\"));\n"
      "print(ord(\"\xF0\x9F\x98\x80\"));\n"
      "print(chr(65));\n"
      "print(chr(233));\n"
      "print(chr(8364));\n"
      "print(chr(128512));\n");
  const arm64::Arm64Image coreImage = arm64::lowerArm64Program(core);
  const std::vector<std::uint8_t> coreExecutable = linkProgram(coreImage);
  check(read32(coreExecutable, 12) == 2u, "the builtin image is MH_EXECUTE");
  runImage(coreExecutable,
           "int\ndouble\nfloat\nbool\nnil\nstring\narray\nmap\nrange\nfunction\nP\n"
           "5\n3\n2\n65\n233\n8364\n128512\nA\n\xC3\xA9\n\xE2\x82\xAC\n"
           "\xF0\x9F\x98\x80\n",
           "type/len/ord/chr match the VM");
  const Bytecode lenBadType = compileSource("print(len(1));\n");
  const arm64::Arm64Image lenBadTypeImage = arm64::lowerArm64Program(lenBadType);
  runImageFailure(linkProgram(lenBadTypeImage), 70, "len() is not defined for values of type 'int'",
                  "len() names the receiver's type");
  const Bytecode lenArity = compileSource("print(len());\n");
  const arm64::Arm64Image lenArityImage = arm64::lowerArm64Program(lenArity);
  runImageFailure(linkProgram(lenArityImage), 70, "len() expects 1 argument, got 0",
                  "len() reports its arity");
  const Bytecode ordSingle = compileSource("print(ord(\"ab\"));\n");
  const arm64::Arm64Image ordSingleImage = arm64::lowerArm64Program(ordSingle);
  runImageFailure(linkProgram(ordSingleImage), 70, "ord() expects a single character",
                  "ord() requires exactly one code point");
  const Bytecode ordType = compileSource("print(ord(1));\n");
  const arm64::Arm64Image ordTypeImage = arm64::lowerArm64Program(ordType);
  runImageFailure(linkProgram(ordTypeImage), 70, "ord() expects a string argument, got 'int'",
                  "ord() quotes the receiver's type");
  const Bytecode chrType = compileSource("print(chr(\"a\"));\n");
  const arm64::Arm64Image chrTypeImage = arm64::lowerArm64Program(chrType);
  runImageFailure(linkProgram(chrTypeImage), 70, "chr() expects an integer argument, got 'string'",
                  "chr() quotes the receiver's type");
  const Bytecode chrRange = compileSource("print(chr(-1));\n");
  const arm64::Arm64Image chrRangeImage = arm64::lowerArm64Program(chrRange);
  runImageFailure(linkProgram(chrRangeImage), 70, "chr() code point out of range",
                  "chr() rejects a negative code point");
  const Bytecode chrSurrogate = compileSource("print(chr(55296));\n");
  const arm64::Arm64Image chrSurrogateImage = arm64::lowerArm64Program(chrSurrogate);
  runImageFailure(linkProgram(chrSurrogateImage), 70, "chr() code point is a surrogate",
                  "chr() rejects a surrogate");
#endif
}

int main() {
  testPreludeWords();
  testObjectAndImage();
  testExternThunks();
  testProgram();
#if defined(__APPLE__) && defined(__aarch64__)
  testExecution();
#else
  std::printf("ok: execution skipped (the host cannot run an arm64 image)\n");
#endif
  if (g_failures != 0) {
    std::printf("%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("all arm64 runtime checks passed\n");
  return 0;
}
