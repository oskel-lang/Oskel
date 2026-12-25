# Bootstraps the UI bundle, builds the screenshot renderer and runs the tool.
#
#   cmake -P tools/capture_ui_screenshots.cmake
#   cmake -DTOOL_ARGS="--only todo" -P tools/capture_ui_screenshots.cmake
#   cmake -DTOOL_ARGS="--only todo --gif" -P tools/capture_ui_screenshots.cmake
#
# The first run downloads and builds SDL3 and Skia through
# `tools/prepare_ui_deps.cmake`, which is the same path a user follows. The
# result lives in `build-ui/`: an engine with the UI bundle, the bundle itself
# and the hosted `render_main` image the tool starts for every screenshot.

cmake_minimum_required(VERSION 3.20)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(BUILD_DIR "${REPO_ROOT}/build-ui")
set(JOBS "$ENV{OSKEL_JOBS}")
if(JOBS STREQUAL "")
  set(JOBS 4)
endif()

find_program(CMAKE_COMMAND_EXE cmake REQUIRED)
find_program(NINJA_EXE ninja)

# 1. The bundle. `prepare_ui_deps` configures and builds `build/` when it is
# missing, then prints the prefix path the UI configure needs.
message(STATUS "capture_ui_screenshots: preparing the UI bundle")
execute_process(
  COMMAND "${CMAKE_COMMAND_EXE}"
    "-DVCPKG_ROOT=${REPO_ROOT}/.vcpkg"
    "-DVCPKG_CACHE=${REPO_ROOT}/.vcpkg-cache"
    -P "${REPO_ROOT}/tools/prepare_ui_deps.cmake"
  RESULT_VARIABLE prepare_status
  OUTPUT_VARIABLE prepare_out
  ERROR_VARIABLE prepare_err)
if(NOT prepare_status EQUAL 0)
  message(FATAL_ERROR "prepare_ui_deps failed:\n${prepare_out}\n${prepare_err}")
endif()
string(REGEX MATCH "CMAKE_PREFIX_PATH=([^\r\n]*)" _ "${prepare_out}")
if(NOT CMAKE_MATCH_1)
  message(FATAL_ERROR "prepare_ui_deps printed no CMAKE_PREFIX_PATH")
endif()
set(UI_PREFIX "${CMAKE_MATCH_1}")
# The helper prints the environment form (the host's path separator); the
# CMake cache variable is always a semicolon-separated list.
if(NOT WIN32)
  string(REPLACE ":" ";" UI_PREFIX "${UI_PREFIX}")
endif()
# The list travels as one command-line argument, so its separators are
# escaped: an unquoted `${configure_args}` expansion splits on them and the
# cache keeps only the first prefix, which is how a stale `build-ui` ended up
# without Skia while SDL3 was found.
string(REPLACE ";" "\\;" UI_PREFIX_ARG "${UI_PREFIX}")

# 2. The UI engine, configured once.
if(NOT EXISTS "${BUILD_DIR}/CMakeCache.txt")
  set(configure_args
    "-S" "${REPO_ROOT}" "-B" "${BUILD_DIR}"
    "-DCMAKE_BUILD_TYPE=Release"
    "-DCMAKE_PREFIX_PATH=${UI_PREFIX_ARG}")
  if(NINJA_EXE)
    list(APPEND configure_args "-G" "Ninja")
  endif()
  execute_process(COMMAND "${CMAKE_COMMAND_EXE}" ${configure_args}
    RESULT_VARIABLE configure_status)
  if(NOT configure_status EQUAL 0)
    message(FATAL_ERROR "configuring ${BUILD_DIR} failed")
  endif()
endif()

message(STATUS "capture_ui_screenshots: building the UI engine")
execute_process(
  COMMAND "${CMAKE_COMMAND_EXE}" --build "${BUILD_DIR}"
    --target oskel skia_shim --parallel "${JOBS}"
  RESULT_VARIABLE build_status)
if(NOT build_status EQUAL 0)
  message(FATAL_ERROR "building the UI engine failed")
endif()

# 3. The hosted renderer. It links the bundle and runs as a plain image, which
# is what makes a GIF frame affordable.
set(RENDERER "${BUILD_DIR}/render_main")
set(RENDER_SOURCE
  "${REPO_ROOT}/tools/capture_ui_screenshots/src/capture_ui_screenshots/render_main.oskl")
message(STATUS "capture_ui_screenshots: building the renderer")
execute_process(
  COMMAND "${CMAKE_COMMAND_EXE}" -E env
    "OSKEL_MODULE_ROOT=${REPO_ROOT}/tools/capture_ui_screenshots/src"
    "${BUILD_DIR}/oskel" build --mode hosted -o "${RENDERER}" "${RENDER_SOURCE}"
  RESULT_VARIABLE render_status)
if(NOT render_status EQUAL 0)
  message(FATAL_ERROR "building ${RENDERER} failed")
endif()

# 4. The tool. It parses the command line, dumps the display lists and starts
# the renderer.
set(tool_args)
if(DEFINED TOOL_ARGS AND NOT TOOL_ARGS STREQUAL "")
  separate_arguments(tool_args UNIX_COMMAND "${TOOL_ARGS}")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND_EXE}" -E env
    "OSKEL_MODULE_ROOT=${REPO_ROOT}/tools/capture_ui_screenshots/src"
    "OSKEL_REPO_ROOT=${REPO_ROOT}"
    "OSKEL_UI_RENDERER=${RENDERER}"
    "OSKEL_JOBS=${JOBS}"
    "${BUILD_DIR}/oskel" --no-jit
    "${REPO_ROOT}/tools/capture_ui_screenshots/src/capture_ui_screenshots/main.oskl"
    ${tool_args}
  RESULT_VARIABLE tool_status)
if(NOT tool_status EQUAL 0)
  message(FATAL_ERROR "capture_ui_screenshots exited ${tool_status}")
endif()
