# `oskeldoc --strict` turns a doc tag that names nothing -- a `@param` for a
# parameter the function does not have, a `@return` on a void function -- into a
# report and exit 1. The suite exercised that mode only against a synthetic file
# (`tests/run_oskeldoc_case.cmake`), so nothing ever asked the question of the
# real standard library: `std/jwt.oskl` carried two `@param options` tags on
# functions whose signature is `(token, secret, algorithm, rest...)`, and both
# had survived a signature change unnoticed.
#
# This test is the missing question. It renders the whole tree the way `std_docs`
# does -- same input, same interpreter, same environment -- but with `--strict`,
# so a tag that names nothing fails the suite instead of reaching a release. The
# rendered pages are discarded; `std_docs` is the test that compares them.
#
# It runs the interpreter rather than the hosted image for the reason
# `check_std_docs.cmake` records: the bytes are the same, and the image is an
# x86-64 hosted binary that faulted intermittently on the Intel macOS runner
# while rendering the whole tree (BACKLOG §6 item 72).

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED ROOT OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "OSKEL_EXE, ROOT and WORK_DIR are required")
endif()
get_filename_component(ROOT_ABS "${ROOT}" ABSOLUTE)
set(ENV{OSKEL} "${OSKEL_EXE}")
set(ENV{OSKEL_MODULE_ROOT} "${ROOT_ABS}/tools/oskeldoc/src")

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
execute_process(
  COMMAND "${OSKEL_EXE}" tools/oskeldoc/src/oskeldoc/main.oskl
          --strict --out "${WORK_DIR}" std
  WORKING_DIRECTORY "${ROOT_ABS}"
  RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR
    "oskeldoc --strict reported a doc tag that names nothing (${rc}):\n${err}\n"
    "Fix the doc comment the report names; the tag has to match the "
    "signature, not the prose above it.")
endif()

# A run that rendered nothing would also exit 0, so pin that it did the work:
# a silently empty render is how a gate becomes a no-op.
file(GLOB pages RELATIVE "${WORK_DIR}" "${WORK_DIR}/*")
if(NOT pages)
  message(FATAL_ERROR
    "oskeldoc --strict rendered no pages; the std tree is missing or the "
    "invocation stopped doing anything")
endif()
