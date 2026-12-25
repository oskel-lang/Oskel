# `docs/std` is generated, never hand-written: every page is rendered from the
# module's own doc comments, and `oskeldoc` is the only writer. This test
# regenerates the tree and compares it page by page, so a doc comment edited in
# `std/` cannot leave the reference behind, and a page that no module produces
# any more cannot survive.
#
# The input is the relative `std` from the repository root: `oskeldoc` names a
# module from its path (`std/math.oskl` -> `std.math`), and an absolute path
# keeps only the base name, which would rename every page.
#
# It renders with the **interpreter**, not with the hosted image the package
# ships. The two produce the same bytes (`oskeldoc.end_to_end` is the image's
# own test, and this test compared them before the split), and the image is an
# x86-64 hosted binary: on the Intel macOS runner it faulted intermittently
# while rendering the whole tree (BACKLOG §6 item 72, ~2 runs in 12), which made
# this test report a docs problem the docs did not have and cost the failure
# message its meaning. Item 72 is an engine defect with its own witnesses
# (`oskel.build_hosted_http_server`, `oskel.build_hosted_http_tls`), and the
# tool's image keeps its end-to-end; a test about whether a page is current
# must not be the third one to notice.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED ROOT OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "OSKEL_EXE, ROOT and WORK_DIR are required")
endif()
get_filename_component(ROOT_ABS "${ROOT}" ABSOLUTE)
# `oskeldoc` asks `oskel` for every module's model, and the interpreter needs
# the tool's own modules; both are named here rather than left to the caller,
# because a CTest process inherits neither.
set(ENV{OSKEL} "${OSKEL_EXE}")
set(ENV{OSKEL_MODULE_ROOT} "${ROOT_ABS}/tools/oskeldoc/src")

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
execute_process(
  COMMAND "${OSKEL_EXE}" tools/oskeldoc/src/oskeldoc/main.oskl
          --verbose --out "${WORK_DIR}" std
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
