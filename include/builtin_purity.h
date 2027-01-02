#pragma once

#include <string>

// The builtins that keep no reference to the value they are handed.
//
// Two static analyses ask the same question and must answer it identically: the
// AOT frame rewind (`protoReleasesArena`) may hand a whole frame's arena back on
// return only when nothing the frame called kept a pointer into it, and the
// compiler's implicit loop mark (`Compiler::arenaStmtIsClean`) may rewind an
// iteration only when the same holds for the body. A builtin that stores its
// argument -- every array and map mutator (`push`, `insert`, `set`, `sort`), the
// string builder helpers, `pcall`, a file handle -- must never be added here: an
// entry on this list is a promise that freeing the arena above the mark cannot
// leave the builtin holding a stale pointer.
//
// The list is deliberately short and conservative. A builtin that is not here
// only makes a frame or a loop ineligible for the rewind, which costs memory and
// nothing else; the reverse mistake frees a live value.
inline bool builtinKeepsNoArguments(const std::string& name) {
  static const char* const kNames[] = {
      "print",  "len",  "type",    "str",    "repr",        "ord",  "chr",   "int",
      "double", "bool", "isError", "abs",    "min",         "max",  "floor", "ceil",
      "round",  "sqrt", "seed",    "random", "randomBytes", "exit", "error", "assert",
  };
  for (const char* candidate : kNames) {
    if (name == candidate) return true;
  }
  return false;
}

// The builtins whose call is a pure computation of its arguments: they read no
// ambient state and change none, so calling one twice with the same arguments
// answers the same value and leaves the program where it was.
//
// One analysis reads this list: the AOT backend drops a module body that only
// builds the values it owns (`protoIsSideEffectFree` in `native/lower.cpp`), and
// a body that calls `double("nan")` to initialise a constant is still such a
// body. Everything that writes (`print`, `exit`, `panic`, the file and thread
// families), everything that reads or advances state (`random`, `seed`,
// `clock`, `input`, `cErrno`) and everything that hands out a value whose
// identity matters (`buffer`, `cstring`, `error`, `pcall`) is deliberately
// absent: a body that calls one of those keeps its code, which costs size and
// nothing else. The reverse mistake would drop a module whose import *is* its
// effect -- a driver that registers itself at load.
inline bool builtinHasNoSideEffects(const std::string& name) {
  static const char* const kNames[] = {
      "len",       "type",     "str",      "repr",       "ord",        "chr",
      "int",       "double",   "bool",     "isError",    "abs",        "min",
      "max",       "floor",    "ceil",     "round",      "sqrt",       "pow",
      "sin",       "cos",      "tan",      "log",        "exp",        "$slice",
      "arch",      "memSize",  "platform", "bitsDouble", "doubleBits", "floatBits",
      "bitsFloat", "intToPtr", "ptrToInt", "byteLen",    "loadByte",   "cstrAt",
  };
  for (const char* candidate : kNames) {
    if (name == candidate) return true;
  }
  return false;
}
