# A DLL built by the own linker, consumed by a program the own linker closes
# (PHASE 10.3a.1).
#
# This is the shape `std.sqlite` has on Windows: the vendor ships the DLL and no
# import library, so `--link-lib <name>` names the DLL, whose export table the
# own linker reads in place of a `.lib`. Nothing here is a vendor binary -- the
# library is this tree's own `export fn` fixture -- so the test needs no
# toolchain, no package and no download, and it runs on a Windows runner the
# same way a user's `--link-lib sqlite3` does.
#
# It asserts:
#   1. `--emit-shared --linker own` writes the DLL,
#   2. `--linker own --link-lib <name> -L <dir>` closes a consumer against it,
#      which only works if the linker found the symbols in the DLL's export
#      table (no name here is one the CRT provides),
#   3. the image runs and prints the pinned output, so the loader bound the
#      import and the program reached the DLL's code and its module state.
#
# Expects: OSKEL_EXE, OSKEL_EXPORTS_SCRIPT, OSKEL_CONSUMER_SCRIPT,
# OSKEL_EXPECTED (a golden stdout file), OSKEL_TEST_NAME, and optionally
# OSKEL_TARGET (default x86_64-windows-win64) and OSKEL_DLL_NAME.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_EXPORTS_SCRIPT
   OR NOT DEFINED OSKEL_CONSUMER_SCRIPT OR NOT DEFINED OSKEL_EXPECTED
   OR NOT DEFINED OSKEL_TEST_NAME)
  message(FATAL_ERROR
    "build_dll_import.cmake requires OSKEL_EXE, OSKEL_EXPORTS_SCRIPT, "
    "OSKEL_CONSUMER_SCRIPT, OSKEL_EXPECTED and OSKEL_TEST_NAME")
endif()

if(NOT DEFINED OSKEL_TARGET OR OSKEL_TARGET STREQUAL "")
  set(OSKEL_TARGET "x86_64-windows-win64")
endif()
if(NOT DEFINED OSKEL_DLL_NAME OR OSKEL_DLL_NAME STREQUAL "")
  set(OSKEL_DLL_NAME "oskel_dll_test")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(exe_suffix ".exe")
else()
  set(exe_suffix "")
endif()

set(work "${CMAKE_CURRENT_BINARY_DIR}/dll_import/${OSKEL_TEST_NAME}")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}")
set(dll "${work}/${OSKEL_DLL_NAME}.dll")
set(exe "${work}/consumer${exe_suffix}")

execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_EXPORTS_SCRIPT}" --target "${OSKEL_TARGET}"
          --mode hosted --emit-shared --linker own -o "${dll}"
  RESULT_VARIABLE dll_result
  OUTPUT_VARIABLE dll_output
  ERROR_VARIABLE dll_error)
if(NOT dll_result EQUAL 0)
  message(FATAL_ERROR
    "building the DLL failed (${dll_result})\n--- stdout ---\n${dll_output}\n"
    "--- stderr ---\n${dll_error}")
endif()
if(NOT EXISTS "${dll}")
  message(FATAL_ERROR "the DLL was not written to '${dll}'")
endif()

execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_CONSUMER_SCRIPT}" --target "${OSKEL_TARGET}"
          --mode hosted --linker own --link-lib "${OSKEL_DLL_NAME}" -L "${work}"
          -o "${exe}"
  RESULT_VARIABLE link_result
  OUTPUT_VARIABLE link_output
  ERROR_VARIABLE link_error)
if(NOT link_result EQUAL 0)
  message(FATAL_ERROR
    "linking the consumer against '${OSKEL_DLL_NAME}.dll' failed (${link_result})\n"
    "--- stdout ---\n${link_output}\n--- stderr ---\n${link_error}")
endif()
if(NOT EXISTS "${exe}")
  message(FATAL_ERROR "the consumer was not written to '${exe}'")
endif()

file(READ "${OSKEL_EXPECTED}" expected)
execute_process(
  COMMAND "${exe}"
  RESULT_VARIABLE run_result
  OUTPUT_VARIABLE run_output
  ERROR_VARIABLE run_error)
if(NOT run_result EQUAL 0)
  message(FATAL_ERROR
    "the DLL-consuming image failed (${run_result})\n--- stdout ---\n${run_output}\n"
    "--- stderr ---\n${run_error}")
endif()
string(STRIP "${run_output}" actual)
string(STRIP "${expected}" expected_stripped)
if(NOT actual STREQUAL expected_stripped)
  message(FATAL_ERROR
    "output mismatch\n--- expected ---\n${expected_stripped}\n--- actual ---\n${actual}")
endif()
