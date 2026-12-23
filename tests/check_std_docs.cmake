# `docs/std` is generated, never hand-written: every page is rendered from the
# module's own doc comments, and `oskeldoc` is the only writer. This test
# regenerates the tree and compares it page by page, so a doc comment edited in
# `std/` cannot leave the reference behind, and a page that no module produces
# any more cannot survive.
#
# The input is the relative `std` from the repository root: `oskeldoc` names a
# module from its path (`std/math.oskl` -> `std.math`), and an absolute path
# keeps only the base name, which would rename every page.

if(NOT DEFINED OSKELDOC_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED ROOT
   OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "OSKELDOC_EXE, OSKEL_EXE, ROOT and WORK_DIR are required")
endif()
# `oskeldoc` asks `oskel` for every module's model; the installed tool finds it
# on PATH, a test process names the engine the build produced.
set(ENV{OSKEL} "${OSKEL_EXE}")
get_filename_component(ROOT_ABS "${ROOT}" ABSOLUTE)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
execute_process(
  COMMAND "${OSKELDOC_EXE}" --out "${WORK_DIR}" std
  WORKING_DIRECTORY "${ROOT_ABS}"
  RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "oskeldoc --out failed (${rc}): ${err}")
endif()

file(GLOB fresh RELATIVE "${WORK_DIR}" "${WORK_DIR}/*")
file(GLOB checked RELATIVE "${ROOT_ABS}/docs/std" "${ROOT_ABS}/docs/std/*")
if(NOT fresh)
  message(FATAL_ERROR "oskeldoc rendered no pages; the std tree is missing?")
endif()

foreach(page IN LISTS fresh)
  if(NOT EXISTS "${ROOT_ABS}/docs/std/${page}")
    message(FATAL_ERROR
      "docs/std/${page} is missing; regenerate with "
      "`oskeldoc --out docs/std std`")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${ROOT_ABS}/docs/std/${page}" "${WORK_DIR}/${page}"
    RESULT_VARIABLE differs)
  if(NOT differs EQUAL 0)
    message(FATAL_ERROR
      "docs/std/${page} is stale; regenerate with "
      "`oskeldoc --out docs/std std`")
  endif()
endforeach()

foreach(page IN LISTS checked)
  list(FIND fresh "${page}" index)
  if(index EQUAL -1)
    message(FATAL_ERROR
      "docs/std/${page} no longer corresponds to a module; regenerate with "
      "`oskeldoc --out docs/std std`")
  endif()
endforeach()
