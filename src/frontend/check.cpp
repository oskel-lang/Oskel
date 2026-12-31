#include "frontend/check.h"

#include <utility>

#include "compiler.h"
#include "frontend/lexer.h"
#include "frontend/parser.h"

CompileCheck checkProgram(const std::string& source, const std::string& name,
                          const std::string& argv0) {
  return checkProgramWithResolver(source, name, resolverFor(name, argv0));
}

CompileCheck checkProgramWithResolver(const std::string& source, const std::string& name,
                                      const ModuleResolver& resolver) {
  CompileCheck result;

  std::vector<Token> tokens;
  try {
    tokens = lex(source);
  } catch (const CompileError& error) {
    result.error = error;
    return result;
  }

  StmtPtr program;
  auto scanners = makeModuleScanners(resolver);
  try {
    Parser parser(std::move(tokens), name);
    installModuleProbes(parser, scanners);
    program = parser.parseProgram();
    result.warnings = parser.warnings();
  } catch (const CompileError& error) {
    result.error = error;
    return result;
  }

  Compiler compiler;
  compiler.setEnumScanner(scanners.enums);
  compiler.setStructScanner(scanners.structs);
  compiler.setInterfaceScanner(scanners.interfaces);
  compiler.setAnnotationScanner(scanners.annotations);
  try {
    compiler.setImportLoader(makeImportLoader(resolver));
    result.bytecode = compiler.compile(program);
  } catch (const CompileError& error) {
    result.error = error;
    return result;
  }

  for (const Warning& warning : compiler.warnings()) result.warnings.push_back(warning);
  result.ok = true;
  return result;
}
