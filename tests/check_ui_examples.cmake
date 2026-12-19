cmake_minimum_required(VERSION 3.20)

# Guards the programs under `examples/ui/`.
#
# They sit outside the `examples/*.oskl` glob that `oskel_add_script_test` and
# `oskel.build_examples` walk, because they import `std.ui.window` and need SDL3
# and the Skia shim to *run*: the glob would block on a window and the native
# build would fail on a host without the bundle. The consequence is that no
# test compiled them at all, so a tutorial example could stop parsing and ship
# unnoticed.
#
# This check only runs the front end (`oskel -c`, which writes nothing), so it
# needs no display and no graphics library, and it covers every host the engine
# builds on. It is not a rendering test: the display list is pinned by
# `tools/capture_ui_screenshots.py` and the widget parity fixtures.
#
# Expects:
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKEL_EXAMPLES=<semicolon-separated list of .oskl files>

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_EXAMPLES)
  message(FATAL_ERROR "check_ui_examples.cmake requires OSKEL_EXE and OSKEL_EXAMPLES")
endif()

set(checked 0)
foreach(file ${OSKEL_EXAMPLES})
  execute_process(
    COMMAND "${OSKEL_EXE}" -c "${file}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "oskel -c ${file} failed with exit ${result}\n${out}${err}")
  endif()
  math(EXPR checked "${checked} + 1")
endforeach()

if(checked EQUAL 0)
  message(FATAL_ERROR "check_ui_examples: no example matched, the glob is wrong")
endif()

message(STATUS "check_ui_examples: ${checked} example(s) compile")
