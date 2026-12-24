# Runs the Oskel browser screenshot tool.
#
#   cmake -P tools/capture_browser_screenshot.cmake
#   cmake -DTOOL_ARGS="--headless" -P tools/capture_browser_screenshot.cmake
#
# The tool builds the gallery module itself and serves it from an ephemeral
# loopback port. It needs `build/oskel`; configure and build the engine first
# (`cmake -S . -B build && cmake --build build --target oskel`).

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(OSKEL_EXE "${REPO_ROOT}/build/oskel")
if(NOT EXISTS "${OSKEL_EXE}")
  message(FATAL_ERROR "${OSKEL_EXE} is missing; build the oskel target first")
endif()

set(tool_args)
if(DEFINED TOOL_ARGS AND NOT TOOL_ARGS STREQUAL "")
  separate_arguments(tool_args UNIX_COMMAND "${TOOL_ARGS}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
    "OSKEL_MODULE_ROOT=${REPO_ROOT}/tools/capture_browser_screenshot/src"
    "OSKEL_REPO_ROOT=${REPO_ROOT}"
    "${OSKEL_EXE}" --no-jit
    "${REPO_ROOT}/tools/capture_browser_screenshot/src/capture_browser_screenshot/main.oskl"
    ${tool_args}
  RESULT_VARIABLE tool_status)
if(NOT tool_status EQUAL 0)
  message(FATAL_ERROR "capture_browser_screenshot exited ${tool_status}")
endif()
