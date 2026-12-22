# The AOT IR emitter (docs/aot-ir.md §13.2) is opt-in through
# `$OSKEL_IR_EMIT=1`, and this is its gate: the same source must print the same
# bytes from the VM, from the bytecode-emitted image and from the IR-emitted
# image, and a row the slice does not lower must be *refused by name* instead of
# coming out mis-compiled.
#
# Three runs per fixture, one process each: the VM is the reference the other
# two are compared with.

if(NOT DEFINED OSKEL_EXE OR NOT EXISTS "${OSKEL_EXE}")
  message(FATAL_ERROR "ir_emitter: OSKEL_EXE is not set")
endif()
if(NOT DEFINED BUILD_DIR)
  message(FATAL_ERROR "ir_emitter: BUILD_DIR is not set")
endif()

set(fixture "${ROOT}/tests/ir_emitter_scalar.oskl")
file(MAKE_DIRECTORY "${BUILD_DIR}")

function(run_reference out_var)
  execute_process(
    COMMAND "${OSKEL_EXE}" "${fixture}"
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the VM exited ${rc}\n${err}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

function(build_and_run image flag out_var)
  file(REMOVE "${image}")
  if(flag)
    set(env "OSKEL_IR_EMIT=1")
  else()
    set(env "")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${env} "${OSKEL_EXE}" build -o "${image}" "${fixture}"
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
    RESULT_VARIABLE build_rc)
  if(NOT build_rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the build failed (${build_rc})\n${build_out}${build_err}")
  endif()
  execute_process(
    COMMAND "${image}"
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the image exited ${rc}\n${err}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

run_reference(reference)
build_and_run("${BUILD_DIR}/ir_emitter-bytecode" FALSE bytecode_out)
build_and_run("${BUILD_DIR}/ir_emitter-ir" TRUE ir_out)

if(NOT bytecode_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the bytecode image diverged from the VM\n"
                      "--- vm\n${reference}--- image\n${bytecode_out}")
endif()
if(NOT ir_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the IR image diverged from the VM\n"
                      "--- vm\n${reference}--- ir\n${ir_out}")
endif()

# A row outside the slice is refused with the exit code the CLI documents for a
# lowering failure, and the reason names it. An array literal needs `NEWTABLE`,
# which PHASE 1 does not lower.
set(unsupported "${BUILD_DIR}/ir_emitter-unsupported.oskl")
file(WRITE "${unsupported}" "let xs = [1, 2, 3];\nprint(xs);\n")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "OSKEL_IR_EMIT=1" "${OSKEL_EXE}" build -o
          "${BUILD_DIR}/ir_emitter-unsupported" "${unsupported}"
  OUTPUT_VARIABLE refused_out
  ERROR_VARIABLE refused_err
  RESULT_VARIABLE refused_rc)
if(NOT refused_rc EQUAL 65)
  message(FATAL_ERROR "ir_emitter: an unsupported row exited ${refused_rc}, not 65\n"
                      "${refused_out}${refused_err}")
endif()
if(NOT refused_err MATCHES "AOT IR emitter: .* is not lowered yet")
  message(FATAL_ERROR "ir_emitter: the refusal does not name the row\n${refused_err}")
endif()
if(EXISTS "${BUILD_DIR}/ir_emitter-unsupported")
  message(FATAL_ERROR "ir_emitter: a refused build wrote an image")
endif()
