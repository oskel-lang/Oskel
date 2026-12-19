#pragma once

#include <string>
#include <vector>

#include "core/errors.h"
#include "platform.h"

// `platform` defaults to the development implementation so existing call sites
// (and the host toolchain) keep working; freestanding callers pass their own.
void printCompileError(const std::string& sourceName, const std::string& source,
                       const CompileError& error, Platform& platform);
// Non-fatal diagnostics (PHASE 6.7.5): printed to stderr like an error, but the
// program still compiles and runs.
void printCompileWarning(const std::string& sourceName, const std::string& source,
                         const Warning& warning, Platform& platform);
void printRuntimeError(const std::string& sourceName, const std::string& source,
                       const RuntimeError& error, Platform& platform);

// The `--check --json` document: one file's diagnostics as a single JSON
// object. Warnings come first and the error last, the order the text output
// uses, and `code` is the stable identifier a tool selects a diagnostic by.
std::string checkResultJson(const std::string& sourceName, const std::vector<Warning>& warnings,
                            bool ok, const CompileError& error);
