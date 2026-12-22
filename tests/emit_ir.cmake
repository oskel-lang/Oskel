# `oskelc --emit-ir` lifts the chunk to the AOT IR, verifies it and prints it
# (docs/aot-ir.md). The unit test (`ir_test`) pins the lift and the verifier;
# this guards the front-end query: that the flag is wired, that it compiles the
# file rather than only parsing it, that `-o` and stdout agree byte for byte,
# and that the query writes no image beside the source.

if(NOT DEFINED OSKELC OR NOT EXISTS "${OSKELC}")
  message(FATAL_ERROR "emit_ir: OSKELC is not set")
endif()

set(source "${ROOT}/tests/native_build_concat_chain.oskl")

execute_process(
  COMMAND "${OSKELC}" --emit-ir "${source}"
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "emit_ir: exit ${rc}\n${err}")
endif()

if(NOT out MATCHES "; oskel IR \\(docs/aot-ir\\.md\\) -- module")
  message(FATAL_ERROR "emit_ir: no module header in\n${out}")
endif()
if(NOT out MATCHES "function <main> \\(params=0\\)")
  message(FATAL_ERROR "emit_ir: no main function in\n${out}")
endif()
if(NOT out MATCHES "  b0:")
  message(FATAL_ERROR "emit_ir: no block label in\n${out}")
endif()
# The fixture builds strings, so the lift must show the arithmetic it does and
# the call that prints the result.
if(NOT out MATCHES "bin add")
  message(FATAL_ERROR "emit_ir: no bin add in\n${out}")
endif()
if(NOT out MATCHES "call argc=")
  message(FATAL_ERROR "emit_ir: no call in\n${out}")
endif()
# Every block is terminated, and the dump says so on every function.
if(NOT out MATCHES "(br|condbr|ret|halt)   ; bc=")
  message(FATAL_ERROR "emit_ir: no terminator in\n${out}")
endif()

# The flag is a query, not a build: no image may be written beside the source.
if(EXISTS "${ROOT}/tests/native_build_concat_chain.oskc")
  message(FATAL_ERROR "emit_ir: the query wrote an image")
endif()

# `-o` writes the same text stdout printed.
set(dump "${CMAKE_CURRENT_BINARY_DIR}/emit_ir.dump")
execute_process(
  COMMAND "${OSKELC}" --emit-ir "${source}" -o "${dump}"
  OUTPUT_VARIABLE written_stdout
  ERROR_VARIABLE written_err
  RESULT_VARIABLE written_rc)
if(NOT written_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir -o: exit ${written_rc}\n${written_err}")
endif()
if(NOT written_stdout STREQUAL "")
  message(FATAL_ERROR "emit_ir -o: wrote to stdout as well")
endif()
file(READ "${dump}" written)
if(NOT written STREQUAL out)
  message(FATAL_ERROR "emit_ir -o: the file and stdout disagree")
endif()

# The usage errors are the shared query ones: an unknown option is 64 and a
# missing file is 66, never a silent success with an empty dump.
execute_process(
  COMMAND "${OSKELC}" --emit-ir --nope "${source}"
  OUTPUT_QUIET ERROR_VARIABLE unknown_err
  RESULT_VARIABLE unknown_rc)
if(NOT unknown_rc EQUAL 64)
  message(FATAL_ERROR "emit_ir: an unknown option exited ${unknown_rc}, not 64")
endif()
if(NOT unknown_err MATCHES "unknown option")
  message(FATAL_ERROR "emit_ir: the unknown-option message is\n${unknown_err}")
endif()

execute_process(
  COMMAND "${OSKELC}" --emit-ir "${ROOT}/tests/does_not_exist.oskl"
  OUTPUT_QUIET ERROR_VARIABLE missing_err
  RESULT_VARIABLE missing_rc)
if(NOT missing_rc EQUAL 66)
  message(FATAL_ERROR "emit_ir: a missing file exited ${missing_rc}, not 66")
endif()
