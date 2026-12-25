# Guards what the documentation claims against the tree it documents.
#
# `docs_sections.py` checks the language reference's numbering; nothing checked
# its *content* or the other documents, and four claims drifted at once: the AOT
# IR document opened with "design record, no code yet" while the IR had been the
# default emitter for weeks, the language reference still taught `--loose-types`
# (a flag the compiler no longer accepts), its out-of-scope list still said "No
# generics" while §4.6.1 documents them and `tests/92_generics.oskl` runs them,
# and the release checklist still named 0.6.0 while the tree said 0.7.0. The
# shell completions taught the same two removed flags, which nothing else
# noticed.
#
# `tests/docs_claims.py` reads each answer from the file that owns it: the
# executables CMake installs to `bin`, the option strings in the sources, the
# fixture a feature claim denies, and `include/version.h` for the version. It is
# standard-library Python and reads the repository only, so it runs on every
# runner; a host without Python 3 skips it, the way the icon and Node checks do.
#
# Usage: cmake -DROOT=<repository root> -DPROJECT_VERSION=<version> -P tests/check_docs_claims.cmake

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
if(NOT DEFINED PROJECT_VERSION)
  message(FATAL_ERROR "check_docs_claims: PROJECT_VERSION must name the version the tree is cut at")
endif()

find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
  message(STATUS "check_docs_claims: Python 3 is not available, skipping the claim check")
  return()
endif()

set(checker "${ROOT}/tests/docs_claims.py")
if(NOT EXISTS "${checker}")
  message(FATAL_ERROR "check_docs_claims: ${checker} is missing")
endif()

execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${checker}" "${ROOT}" "${PROJECT_VERSION}"
  RESULT_VARIABLE status
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "check_docs_claims: the documentation disagrees with the tree\n${output}${error}")
endif()
message(STATUS "${output}")
