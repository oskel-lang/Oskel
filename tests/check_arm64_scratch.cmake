# Guards the arm64 lowering's register discipline: a value that must survive a
# `bl` into the host C library lives in a callee-saved register (x19-x28), never
# in the scratch x9-x17.
#
# Nothing else catches this on an x86-64 runner. The lowering is correct against
# whatever the *host* libc happens to preserve: `emitStringIndex` and
# `emitStringStep` kept a code point's byte length in x11 across `malloc`, glibc
# 2.41 left that register alone, and the arm64 image printed the right answer --
# while glibc 2.43 (the Ubuntu 26.04 runner) turned the same image into a SIGSEGV
# on the first `s[i]`. The macOS job executes an arm64 image, but it is one
# runner and one libSystem; a disassembly of the emitted object is what makes the
# rule checkable everywhere the cross toolchain exists.
#
# Expects:
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKEL_SCRIPT=<the .oskl fixture whose object is inspected>
#   -DOSKEL_OBJDUMP=<an aarch64 objdump, e.g. aarch64-linux-gnu-objdump>
#   -DOSKEL_CHECK=<path to tests/arm64_scratch_check.py>

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_SCRIPT OR NOT DEFINED OSKEL_OBJDUMP)
  message(FATAL_ERROR
    "check_arm64_scratch.cmake requires OSKEL_EXE, OSKEL_SCRIPT and OSKEL_OBJDUMP")
endif()

find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
  message(STATUS "check_arm64_scratch: Python 3 is not available, skipping the check")
  return()
endif()

set(obj "${CMAKE_CURRENT_BINARY_DIR}/arm64_scratch_check.o")
file(REMOVE "${obj}")
execute_process(
  COMMAND "${OSKEL_EXE}" build --mode hosted --target aarch64-linux-aapcs64
    --emit-object "${OSKEL_SCRIPT}" -o "${obj}"
  RESULT_VARIABLE build_exit
  OUTPUT_VARIABLE build_stdout
  ERROR_VARIABLE build_stderr)
if(NOT build_exit EQUAL 0)
  message(FATAL_ERROR
    "oskel build --emit-object exited ${build_exit}\n--- stdout ---\n${build_stdout}\n"
    "--- stderr ---\n${build_stderr}")
endif()

execute_process(
  COMMAND "${OSKEL_OBJDUMP}" -d --no-show-raw-insn "${obj}"
  RESULT_VARIABLE dis_exit
  OUTPUT_VARIABLE disassembly
  ERROR_VARIABLE dis_error)
if(NOT dis_exit EQUAL 0)
  message(FATAL_ERROR "${OSKEL_OBJDUMP} exited ${dis_exit}: ${dis_error}")
endif()

# The checker reads a file, and the object's own path would collide between two
# parallel `cmake -P` runs, so the text goes beside it under the same unique name.
set(dis "${obj}.dis")
file(WRITE "${dis}" "${disassembly}")

execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${OSKEL_CHECK}" "${dis}"
  RESULT_VARIABLE check_exit
  OUTPUT_VARIABLE check_stdout
  ERROR_VARIABLE check_stderr)
if(NOT check_exit EQUAL 0)
  message(FATAL_ERROR
    "the arm64 object keeps a scratch register live across a call\n"
    "--- findings ---\n${check_stdout}\n--- stderr ---\n${check_stderr}")
endif()
