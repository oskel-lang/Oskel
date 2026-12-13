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
 * A lexical or syntactic error.
 *
 * The CLI reports `message` at `line`/`col` and exits with the compile-error
 * status; a tool may catch it and keep going.
 */
struct CompileError : std::exception {
  CompileError() = default;
  CompileError(std::string errorMessage, int errorLine, int errorCol)
      : message(std::move(errorMessage)), line(errorLine), col(errorCol) {}

  std::string message;
  int line = 1;
  int col = 1;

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

  std::string message;
  int line = 1;
  int col = 1;
  std::vector<Frame> stack;

  const char* what() const noexcept override { return message.c_str(); }
};
