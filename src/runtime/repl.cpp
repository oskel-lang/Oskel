#include "runtime/repl.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "compiler.h"
#include "core/util.h"
#include "frontend/ast.h"
#include "frontend/cli_internal.h"
#include "frontend/diagnostic.h"
#include "frontend/lexer.h"
#include "frontend/parser.h"
#include "jit/jit.h"
#include "runtime/builtins.h"
#include "version.h"
#include "vm.h"

namespace oskel {

namespace {

void printReplHelp() {
  std::cout << "commands:\n"
               "  :help            show this help\n"
               "  :quit            exit the REPL\n"
               "  :clear           forget all user definitions\n"
               "  :load <file>     run a script in this session\n"
               "  :vars            list global variables\n";
}

}  // namespace

// The compile-time state a REPL entry inherits from the entries before it: the
// interfaces the session has discovered plus the compiler's struct, class and
// enum tables. It owns neither -- it is a view over the session's compiler and
// interface map -- but every parse goes through `makeParser`, which seats all
// seven metadata tables in one place. A new scanner is wired here once, so an
// entry cannot seed six of seven and quietly behave differently from a script.
struct ReplSession::Impl {
  // The VM is owned here rather than borrowed: the terminal host leaks its
  // session so a stored callback can still run from an `atexit` handler after
  // the REPL exits, while a test can destroy the session and free it.
  std::unique_ptr<VM> vm;
  Compiler compiler;
  ModuleResolver resolver;
  ModuleScanners scanners;
  std::unordered_map<std::string, Parser::InterfaceInfo> interfaces;
  std::string argv0;
  std::vector<std::string> scriptArgs;
  std::string buffer;

  Impl(std::vector<std::string> args, std::string program, bool useJit)
      : vm(std::make_unique<VM>()),
        resolver(resolverFor("<repl>", program)),
        scanners(makeModuleScanners(resolver)),
        argv0(std::move(program)),
        scriptArgs(std::move(args)) {
    vm->sourceName = "<repl>";
    vm->scriptArgs = scriptArgs;
    vm->setJitEnabled(useJit);
    if (useJit && !jitHostSupported()) {
      std::cerr << "oskel: the JIT is unavailable on this host (" << jitUnsupportedReason()
                << "); running interpreted\n";
    }
    // One compiler for the whole session so a module imported in an earlier
    // entry is compiled once and reused by later entries.
    compiler.setImportLoader(makeImportLoader(resolver));
    compiler.setEnumScanner(scanners.enums);
    compiler.setInterfaceScanner(scanners.interfaces);
    compiler.setAnnotationScanner(scanners.annotations);
    compiler.setStructScanner(scanners.structs);
  }

  Parser makeParser(std::vector<Token> tokens, const std::string& name,
                    const ModuleScanners& moduleScanners) const {
    Parser parser(std::move(tokens), name);
    installModuleProbes(parser, moduleScanners);
    parser.seedInterfaces(interfaces);
    parser.seedStructNames(compiler.structNames());
    parser.seedGenericStructArities(compiler.genericStructArities());
    parser.seedClassNames(compiler.classNames());
    parser.seedClassInfos(compiler.classInfos());
    parser.seedEnumNames(compiler.enumNames());
    parser.seedEnumValues(compiler.enumValues(), compiler.enumMemberOwners());
    return parser;
  }

  // Keeps the interfaces a just-parsed entry made visible for later entries.
  void absorb(const Parser& parsed) {
    for (const auto& entry : parsed.visibleInterfaces()) interfaces[entry.first] = entry.second;
  }

  // Returns true when the REPL should exit.
  bool handleCommand(const std::string& command) {
    if (command == ":quit" || command == ":q" || command == ":exit") return true;

    if (command == ":help" || command == ":?") {
      printReplHelp();
      return false;
    }

    if (command == ":clear") {
      vm->clearGlobals();
      registerBuiltins(*vm);
      // The session state (types, structs, imports) belongs to the definitions
      // just forgotten, so it is dropped with them; otherwise a later entry
      // would still see a type or a module the user no longer has.
      compiler.clearSession();
      interfaces.clear();
      std::cout << "all definitions cleared\n";
      return false;
    }

    if (command == ":vars") {
      std::vector<std::pair<std::string, std::string>> entries;
      for (const auto& entry : vm->globals()) {
        const Value& value = entry.second;
        if (value.isFunc() && value.func().isNative()) continue;
        // Internal globals (the `$module$...` tables that keep imported modules
        // alive) are not user definitions, so they stay out of the listing.
        if (!entry.first.empty() && entry.first[0] == '$') continue;
        entries.emplace_back(entry.first, value.typeName());
      }
      std::sort(entries.begin(), entries.end());
      if (entries.empty()) {
        std::cout << "(no user definitions)\n";
      }
      for (const auto& entry : entries) {
        std::cout << "  " << entry.first << ": " << entry.second << '\n';
      }
      return false;
    }

    if (startsWith(command, ":load")) {
      std::string path = trim(command.substr(5));
      if (path.empty()) {
        std::cout << "usage: :load <file.oskl>\n";
        return false;
      }
      std::string source;
      if (!readSourceFile(path, source)) {
        std::cout << "cannot read file '" << path << "'\n";
        return false;
      }
      // `:load` runs the file *in the current session*: it sees the session's
      // structs, types and imports, and its own definitions persist for later
      // entries. Its imports still resolve relative to the file, so the file's
      // loader and enum scanner are used only for this call.
      try {
        ModuleResolver fileResolver = resolverFor(path, argv0);
        auto fileScanners = makeModuleScanners(fileResolver);
        struct InterfaceScannerGuard {
          Compiler& compiler;
          Parser::InterfaceScanner saved;
          ~InterfaceScannerGuard() { compiler.setInterfaceScanner(std::move(saved)); }
        } interfaceGuard{compiler, scanners.interfaces};
        compiler.setInterfaceScanner(fileScanners.interfaces);
        struct ScannerGuard {
          Compiler& compiler;
          Parser::EnumScanner saved;
          ~ScannerGuard() { compiler.setEnumScanner(std::move(saved)); }
        } guard{compiler, scanners.enums};
        compiler.setEnumScanner(fileScanners.enums);
        struct AnnotationScannerGuard {
          Compiler& compiler;
          Parser::AnnotationScanner saved;
          ~AnnotationScannerGuard() { compiler.setAnnotationScanner(std::move(saved)); }
        } annotationGuard{compiler, scanners.annotations};
        compiler.setAnnotationScanner(fileScanners.annotations);
        struct StructScannerGuard {
          Compiler& compiler;
          Parser::StructScanner saved;
          ~StructScannerGuard() { compiler.setStructScanner(std::move(saved)); }
        } structGuard{compiler, scanners.structs};
        compiler.setStructScanner(fileScanners.structs);
        Parser parser = makeParser(lex(source), path, fileScanners);
        StmtPtr program = parser.parseProgram();
        absorb(parser);
        Bytecode bytecode =
            compiler.compileLoaded(std::move(program), makeImportLoader(fileResolver), path);
        for (const Warning& warning : parser.warnings())
          printCompileWarning(path, source, warning, platformPosix());
        for (const Warning& warning : compiler.warnings())
          printCompileWarning(path, source, warning, platformPosix());
        vm->run(bytecode);
      } catch (const CompileError& error) {
        printCompileError(path, source, error, platformPosix());
      } catch (const RuntimeError& error) {
        printRuntimeError(path, source, error, platformPosix());
      }
      return false;
    }

    std::cout << "unknown command '" << command << "'; try :help\n";
    return false;
  }

  // Reports the value of a REPL expression and keeps it in `_`, like the AST
  // interpreter did.
  void publishValue(const Value& value) {
    vm->defineGlobal("_", value, false);
    if (!value.isNil()) std::cout << value.repr() << '\n';
  }

  Status feed(const std::string& line) {
    std::string trimmed = trim(line);
    if (!buffer.empty() && trimmed.empty()) {
      buffer.clear();
      return Status::Ready;
    }
    if (buffer.empty() && !trimmed.empty() && trimmed[0] == ':') {
      return handleCommand(trimmed) ? Status::Exit : Status::Ready;
    }
    if (buffer.empty() && trimmed.empty()) return Status::Ready;

    buffer += line;
    buffer += '\n';

    std::vector<Token> tokens;
    try {
      tokens = lex(buffer);
    } catch (const CompileError& error) {
      if (error.message.find("unterminated") != std::string::npos) return Status::Incomplete;
      printCompileError("<repl>", buffer, error, platformPosix());
      buffer.clear();
      return Status::Ready;
    }

    // An entry is parsed structurally: it is tried as a bare expression first
    // and, when that parse fails (a `let`, a `fn`, an `import`, ...), as a
    // program. A declaration can never parse as an expression, so the split
    // does not depend on a keyword list that would have to track the grammar.
    {
      try {
        Parser expressionParser = makeParser(tokens, "<repl>", scanners);
        // An entry typed with its terminator (`x + 1;`) is still an expression
        // here: a statement would run without printing the value.
        auto expr = expressionParser.parseFullExpression(true);
        Bytecode bytecode = compiler.compileExpression(expr);
        Value value = vm->run(bytecode);
        publishValue(value);
        buffer.clear();
        return Status::Ready;
      } catch (const CompileError&) {
        // Fall through and try to parse it as a program.
      } catch (const RuntimeError& error) {
        printRuntimeError("<repl>", buffer, error, platformPosix());
        buffer.clear();
        return Status::Ready;
      }
    }

    StmtPtr program;
    std::vector<Warning> parseWarnings;
    try {
      Parser parser = makeParser(tokens, "<repl>", scanners);
      program = parser.parseProgram();
      parseWarnings = parser.warnings();
      absorb(parser);
    } catch (const CompileError& error) {
      if (error.message.find("end of input") != std::string::npos) {
        // Convenience: accept a missing ';' at the end of a REPL entry.
        try {
          Parser parser = makeParser(lex(buffer + ";"), "<repl>", scanners);
          program = parser.parseProgram();
          parseWarnings = parser.warnings();
          absorb(parser);
        } catch (const CompileError& retry) {
          // The appended `;` can land right after a `}`, which the language
          // rejects; that says the entry is still open, not that it is wrong.
          bool incomplete = retry.message.find("end of input") != std::string::npos ||
                            retry.message.find("unterminated") != std::string::npos ||
                            retry.message.find("is not allowed after '}'") != std::string::npos;
          if (incomplete) return Status::Incomplete;
          printCompileError("<repl>", buffer, retry, platformPosix());
          buffer.clear();
          return Status::Ready;
        }
      } else {
        printCompileError("<repl>", buffer, error, platformPosix());
        buffer.clear();
        return Status::Ready;
      }
    }

    try {
      const auto& block = std::get<BlockStmt>(program->node);
      if (block.stmts.empty()) {
        buffer.clear();
        return Status::Ready;
      }

      bool endsWithExpression = false;
      const ExprPtr* tailExpression = nullptr;
      if (const auto* last = std::get_if<ExprStmt>(&block.stmts.back()->node)) {
        endsWithExpression = true;
        tailExpression = &last->expr;
      }

      Bytecode bytecode = compiler.compileRepl(program);
      for (const Warning& warning : parseWarnings)
        printCompileWarning("<repl>", buffer, warning, platformPosix());
      for (const Warning& warning : compiler.warnings())
        printCompileWarning("<repl>", buffer, warning, platformPosix());
      Value value = vm->run(bytecode);
      if (endsWithExpression && tailExpression) publishValue(value);
      buffer.clear();
      return Status::Ready;
    } catch (const CompileError& error) {
      printCompileError("<repl>", buffer, error, platformPosix());
      buffer.clear();
      return Status::Ready;
    } catch (const RuntimeError& error) {
      printRuntimeError("<repl>", buffer, error, platformPosix());
      buffer.clear();
      return Status::Ready;
    }
  }
};

ReplSession::ReplSession(std::vector<std::string> scriptArgs, std::string argv0, bool useJit)
    : impl_(std::make_unique<Impl>(std::move(scriptArgs), std::move(argv0), useJit)) {}

ReplSession::~ReplSession() = default;

void ReplSession::greet() const {
  std::cout << "Oskel " << kVersion << " - a small scripting language written in C++\n";
  std::cout << "Type :help for help, :quit to exit.\n";
}

ReplSession::Status ReplSession::feed(const std::string& line) { return impl_->feed(line); }

bool ReplSession::continuation() const { return !impl_->buffer.empty(); }

VM& ReplSession::vm() { return *impl_->vm; }

}  // namespace oskel
