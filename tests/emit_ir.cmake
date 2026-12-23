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
# `halt` may carry the chunk's result as an operand, so the terminator line is
# the mnemonic, an optional value and then the bytecode offset.
if(NOT out MATCHES "(br|condbr|ret|halt)( %[0-9]+| b[0-9]+)?   ; bc=")
  message(FATAL_ERROR "emit_ir: no terminator in\n${out}")
endif()

# The flag is a query, not a build: no image may be written beside the source.
if(EXISTS "${ROOT}/tests/native_build_concat_chain.oskc")
  message(FATAL_ERROR "emit_ir: the query wrote an image")
endif()

# `--promote` runs `mem2reg` over the same module and prints the result: the
# header says which form it is, every slot the function writes is gone, and the
# two dumps are not the same text.
execute_process(
  COMMAND "${OSKELC}" --emit-ir --promote "${source}"
  OUTPUT_VARIABLE promoted
  ERROR_VARIABLE promoted_err
  RESULT_VARIABLE promoted_rc)
if(NOT promoted_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir --promote: exit ${promoted_rc}\n${promoted_err}")
endif()
if(NOT out MATCHES "; form: memory ssa")
  message(FATAL_ERROR "emit_ir: the lift is not marked as memory ssa in\n${out}")
endif()
if(NOT promoted MATCHES "; form: promoted ssa")
  message(FATAL_ERROR "emit_ir --promote: no promoted header in\n${promoted}")
endif()
if(promoted MATCHES "reg\\.addr|local\\.addr")
  message(FATAL_ERROR "emit_ir --promote: a slot survived the promotion in\n${promoted}")
endif()
if(promoted MATCHES "\n    (load|store) %")
  message(FATAL_ERROR "emit_ir --promote: a load or store survived in\n${promoted}")
endif()
if(promoted MATCHES "phi")
  # The fixture's loop is the shape a phi exists for.
  message(STATUS "emit_ir: the promoted form carries phis")
endif()
if(promoted STREQUAL out)
  message(FATAL_ERROR "emit_ir --promote: the promoted dump equals the memory one")
endif()

# A promoted dump is still a dump: the terminator and the call survive.
if(NOT promoted MATCHES "call argc=")
  message(FATAL_ERROR "emit_ir --promote: no call in\n${promoted}")
endif()
if(NOT promoted MATCHES "(br|condbr|ret|halt)( %[0-9]+| b[0-9]+)?   ; bc=")
  message(FATAL_ERROR "emit_ir --promote: no terminator in\n${promoted}")
endif()

# `--promote` is an option of this query, so it is accepted before the file and
# after it, and `-o` still writes the promoted text.
execute_process(
  COMMAND "${OSKELC}" --emit-ir "${source}" --promote -o "${CMAKE_CURRENT_BINARY_DIR}/emit_ir.promoted"
  OUTPUT_VARIABLE promoted_stdout
  ERROR_VARIABLE promoted_o_err
  RESULT_VARIABLE promoted_o_rc)
if(NOT promoted_o_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir --promote -o: exit ${promoted_o_rc}\n${promoted_o_err}")
endif()
file(READ "${CMAKE_CURRENT_BINARY_DIR}/emit_ir.promoted" promoted_written)
if(NOT promoted_written STREQUAL promoted)
  message(FATAL_ERROR "emit_ir --promote -o: the file and stdout disagree")
endif()

# `--optimize` runs the clean-up passes over the promoted form: the header says
# so, the copy a member write leaves behind is gone, and the dump still
# verifies (a failure there exits 1 with the verifier's message).
execute_process(
  COMMAND "${OSKELC}" --emit-ir --optimize "${source}"
  OUTPUT_VARIABLE optimized
  ERROR_VARIABLE optimized_err
  RESULT_VARIABLE optimized_rc)
if(NOT optimized_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir --optimize: exit ${optimized_rc}\n${optimized_err}")
endif()
if(NOT optimized MATCHES "; form: promoted ssa, optimized")
  message(FATAL_ERROR "emit_ir --optimize: no optimized header in\n${optimized}")
endif()
if(optimized MATCHES "= move")
  message(FATAL_ERROR "emit_ir --optimize: a copy survived in\n${optimized}")
endif()
if(optimized MATCHES "reg\\.addr|local\\.addr|\n    (load|store) %")
  message(FATAL_ERROR "emit_ir --optimize: a slot survived in\n${optimized}")
endif()
if(NOT optimized MATCHES "call argc=")
  message(FATAL_ERROR "emit_ir --optimize: no call in\n${optimized}")
endif()
if(optimized STREQUAL promoted)
  message(FATAL_ERROR "emit_ir --optimize: the optimized dump equals the promoted one")
endif()
# `--optimize` implies the promotion: it is not a second way of printing the
# memory form.
if(NOT optimized MATCHES "; form: promoted ssa")
  message(FATAL_ERROR "emit_ir --optimize: the promotion was skipped")
endif()

# `--slots` is the form the emitter reads: `demotePhis` turns every phi into a
# promotion slot, so no phi survives and the block layout is the machine's. The
# fixture has a loop, so it has phis to eliminate.
set(loop_source "${ROOT}/tests/native_build_loop_globals.oskl")
execute_process(
  COMMAND "${OSKELC}" --emit-ir --promote "${loop_source}"
  OUTPUT_VARIABLE loop_promoted
  ERROR_VARIABLE loop_promoted_err
  RESULT_VARIABLE loop_promoted_rc)
if(NOT loop_promoted_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir --promote (loop): exit ${loop_promoted_rc}\n${loop_promoted_err}")
endif()
if(NOT loop_promoted MATCHES "phi")
  message(FATAL_ERROR "emit_ir: the loop fixture has no phi to eliminate")
endif()

execute_process(
  COMMAND "${OSKELC}" --emit-ir --slots "${loop_source}"
  OUTPUT_VARIABLE slots
  ERROR_VARIABLE slots_err
  RESULT_VARIABLE slots_rc)
if(NOT slots_rc EQUAL 0)
  message(FATAL_ERROR "emit_ir --slots: exit ${slots_rc}\n${slots_err}")
endif()
if(NOT slots MATCHES "; form: slot")
  message(FATAL_ERROR "emit_ir --slots: no slot header in\n${slots}")
endif()
if(slots MATCHES "phi")
  message(FATAL_ERROR "emit_ir --slots: a phi survived in\n${slots}")
endif()
if(NOT slots MATCHES "slot\\.addr")
  message(FATAL_ERROR "emit_ir --slots: no slot address in\n${slots}")
endif()
if(NOT slots MATCHES "\n    (load|store) %")
  message(FATAL_ERROR "emit_ir --slots: no slot traffic in\n${slots}")
endif()
# The frame the emitter will build is part of the dump: one slot per value plus
# the widest call's window, a multiple of 16.
if(NOT slots MATCHES "; frame: [0-9]+ values \\+ [0-9]+ window = [0-9]+ bytes")
  message(FATAL_ERROR "emit_ir --slots: no frame line in\n${slots}")
endif()

# `--slots` implies the promotion and the clean-up, so no bytecode slot comes
# back: `ir_test` pins that every address is in the entry block, which is what
# this text cannot check cheaply.
if(slots MATCHES "reg\\.addr|local\\.addr")
  message(FATAL_ERROR "emit_ir --slots: a bytecode slot survived in\n${slots}")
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
