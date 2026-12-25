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
  # `oskeldoc` is a hosted AOT image, and on the macOS x86-64 runner it faults
  # before it renders a page (BACKLOG item 72). The crash is not reproducible on
  # Linux, so the next run needs the macOS stack: `lldb` stops at the fault and
  # prints every frame, which is what names the emitted helper and the frame.
  find_program(LLDB_EXECUTABLE lldb)
  if(APPLE AND LLDB_EXECUTABLE)
    file(MAKE_DIRECTORY "${WORK_DIR}/lldb")
    # The fault is intermittent, so a single `lldb` run usually exits 0 and
    # prints an empty trace, which reads like a fix. Retry until the process
    # actually stops, and say plainly when it never does: the run then needs the
    # runner's own report, which a crash leaves in DiagnosticReports.
    foreach(attempt RANGE 1 5)
      execute_process(
        COMMAND "${LLDB_EXECUTABLE}" -b -o run -o "thread backtrace all" -o quit
                -- "${OSKELDOC_EXE}" --out "${WORK_DIR}/lldb" std
        WORKING_DIRECTORY "${ROOT_ABS}"
        RESULT_VARIABLE lldb_rc OUTPUT_VARIABLE lldb_out ERROR_VARIABLE lldb_err)
      if(lldb_out MATCHES "stop reason")
        message(FATAL_ERROR
          "oskeldoc --out failed (${rc}): ${err}\n"
          "--- lldb, attempt ${attempt} of 5 ---\n${lldb_out}\n${lldb_err}")
      endif()
    endforeach()
    message(FATAL_ERROR
      "oskeldoc --out failed (${rc}): ${err}\n"
      "the fault did not reproduce in 5 lldb runs (each exited 0), so it is "
      "intermittent; the crash report is the reliable trace:\n"
      "  tail -200 ~/Library/Logs/DiagnosticReports/oskeldoc-*.ips")
  endif()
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
