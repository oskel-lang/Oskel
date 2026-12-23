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

if(NOT DEFINED FIXTURE)
  set(FIXTURE "ir_emitter_scalar")
endif()
set(fixture "${ROOT}/tests/${FIXTURE}.oskl")
if(NOT EXISTS "${fixture}")
  message(FATAL_ERROR "ir_emitter: '${fixture}' does not exist")
endif()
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
build_and_run("${BUILD_DIR}/${FIXTURE}-bytecode" FALSE bytecode_out)
build_and_run("${BUILD_DIR}/${FIXTURE}-ir" TRUE ir_out)

if(NOT bytecode_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the bytecode image diverged from the VM\n"
                      "--- vm\n${reference}--- image\n${bytecode_out}")
endif()
if(NOT ir_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the IR image diverged from the VM\n"
                      "--- vm\n${reference}--- ir\n${ir_out}")
endif()

# A row outside the slice is refused with the exit code the CLI documents for a
# lowering failure, and the reason names it. `args()` is the row §13.2 records as
# unlowered: its slot is reserved by the runtime and filled from the process
# command line, which the IR path has no binding for yet. Four earlier samples
# graduated -- an array literal became a supported row in slice 2, a capturing
# closure in slice 3, a variadic proto in slice 4 and a shared class's unbound
# method body in slice 5 -- so this check is what keeps a refusal from becoming
# a mis-compiled image when a slice grows.
set(unsupported "${BUILD_DIR}/${FIXTURE}-unsupported.oskl")
file(WRITE "${unsupported}"
  "let argv = args();\nprint(len(argv) > 0);\n")
file(REMOVE "${BUILD_DIR}/${FIXTURE}-unsupported")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "OSKEL_IR_EMIT=1" "${OSKEL_EXE}" build -o
          "${BUILD_DIR}/${FIXTURE}-unsupported" "${unsupported}"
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
if(EXISTS "${BUILD_DIR}/${FIXTURE}-unsupported")
  message(FATAL_ERROR "ir_emitter: a refused build wrote an image")
endif()
