# Bootstrap for `tools/prepare_ui_deps`, which runs on the engine and therefore
# needs an engine that already exists. Configure the tree, build the `oskel`
# target (the bundle is not involved: without it CMake simply does not find
# SDL3/Skia), then run the tool with the same options.
#
# Usage:
#   cmake -P tools/prepare_ui_deps.cmake
#   cmake -DVCPKG_ROOT=.vcpkg -DVCPKG_CACHE=.vcpkg-cache \
#         -DGITHUB_ENV="$GITHUB_ENV" -P tools/prepare_ui_deps.cmake

cmake_minimum_required(VERSION 3.20)

get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(build "${repo}/build")
if(DEFINED OSKEL_BUILD_DIR AND NOT OSKEL_BUILD_DIR STREQUAL "")
  get_filename_component(build "${OSKEL_BUILD_DIR}" ABSOLUTE)
endif()

if(NOT EXISTS "${build}/CMakeCache.txt")
  # Fresh tree: pick the generator the release workflow picks, so its later
  # configure with `-G Ninja` reuses this cache instead of conflicting with it.
  set(generator "")
  if(NOT WIN32)
    find_program(OSKEL_NINJA ninja)
    if(OSKEL_NINJA)
      set(generator -G Ninja)
    endif()
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${repo}" -B "${build}"
            ${generator} -DCMAKE_BUILD_TYPE=Release
    RESULT_VARIABLE configured)
  if(NOT configured EQUAL 0)
    message(FATAL_ERROR "prepare_ui_deps: configure failed (${configured})")
  endif()
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" --build "${build}" --config Release
          --target oskel --parallel
  RESULT_VARIABLE built)
if(NOT built EQUAL 0)
  message(FATAL_ERROR "prepare_ui_deps: building oskel failed (${built})")
endif()

set(oskel "")
foreach(candidate
    "${build}/oskel"
    "${build}/oskel.exe"
    "${build}/Release/oskel.exe"
    "${build}/Debug/oskel.exe")
  if(EXISTS "${candidate}")
    set(oskel "${candidate}")
    break()
  endif()
endforeach()
if(oskel STREQUAL "")
  message(FATAL_ERROR "prepare_ui_deps: the oskel target produced no executable under ${build}")
endif()

set(options "")
if(DEFINED VCPKG_ROOT AND NOT VCPKG_ROOT STREQUAL "")
  list(APPEND options --vcpkg-root "${VCPKG_ROOT}")
endif()
if(DEFINED VCPKG_CACHE AND NOT VCPKG_CACHE STREQUAL "")
  list(APPEND options --cache "${VCPKG_CACHE}")
endif()
if(DEFINED GITHUB_ENV AND NOT GITHUB_ENV STREQUAL "")
  list(APPEND options --github-env "${GITHUB_ENV}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
          "OSKEL_MODULE_ROOT=${repo}/tools/prepare_ui_deps/src"
          "${oskel}" --no-jit
          "${repo}/tools/prepare_ui_deps/src/prepare_ui_deps/main.oskl"
          ${options}
  RESULT_VARIABLE ran)
if(NOT ran EQUAL 0)
  message(FATAL_ERROR "prepare_ui_deps: the tool failed (${ran})")
endif()
