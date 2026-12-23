# Guards the backlog's `§N #M` numbering.
#
# `docs/BACKLOG.md` is the active list and `docs/BACKLOG_CLOSED.md` the closed
# one, and a reference resolves in the active list first. That only holds while
# no number is answered twice, so this check fails on a number used by both
# files, on a number repeated inside one section, and on a reference naming an
# item neither file has. The sweep that made the numbering unambiguous is
# recorded in `docs/BACKLOG_CLOSED.md` §20 #50; without the check a later
# closed item that reuses an active number would reintroduce the ambiguity
# silently.
#
# The checker is an Oskel program (`tools/backlog_numbers`), so the test needs
# the engine: pass `-DOSKEL_EXE=<build>/oskel` when driving it by hand.
#
# Usage: cmake -DROOT=<repository root> -DOSKEL_EXE=<oskel> \
#          -P tests/check_backlog_numbers.cmake

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

if(NOT DEFINED OSKEL_EXE)
  message(FATAL_ERROR "check_backlog_numbers: pass -DOSKEL_EXE=<path to oskel>")
endif()

set(checker "${ROOT}/tools/backlog_numbers/src/backlog_numbers/main.oskl")
if(NOT EXISTS "${checker}")
  message(FATAL_ERROR "check_backlog_numbers: ${checker} is missing")
endif()

execute_process(
  COMMAND "${OSKEL_EXE}" --no-jit "${checker}" --check
  WORKING_DIRECTORY "${ROOT}"
  RESULT_VARIABLE status
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error)
if(NOT status EQUAL 0)
  message(FATAL_ERROR
    "check_backlog_numbers: the backlog numbering is ambiguous\n${output}${error}")
endif()
message(STATUS "${output}")
