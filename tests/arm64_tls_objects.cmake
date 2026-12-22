# Compiles the TLS fixtures for the arm64 destinations.
#
# The arm64 lowering binds its own builtin surface, so a fixture that only
# builds on x86-64 is a gap the macOS runner would find late -- or not at all,
# since the TLS fixtures are not part of `native_build_arm64.oskl`. Compiling
# them to an object on every host keeps the missing-builtin class of failure in
# the portable suite; linking and executing stay with the arm64 runners.
#
# Expects -DOSKELC_EXE, -DOSKEL_ROOT and -DOSKEL_TEST_NAME.

if(NOT DEFINED OSKELC_EXE OR NOT DEFINED OSKEL_ROOT OR NOT DEFINED OSKEL_TEST_NAME)
  message(FATAL_ERROR
    "arm64_tls_objects.cmake requires OSKELC_EXE, OSKEL_ROOT and OSKEL_TEST_NAME")
endif()

set(work "${CMAKE_CURRENT_BINARY_DIR}/${OSKEL_TEST_NAME}")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}")

set(scripts
  "${OSKEL_ROOT}/tests/tls/http_tls.oskl"
  "${OSKEL_ROOT}/tests/tls/http_tls_server.oskl")
set(targets "aarch64-macos-aapcs64" "aarch64-linux-aapcs64")

foreach(script IN LISTS scripts)
  get_filename_component(stem "${script}" NAME_WE)
  foreach(target IN LISTS targets)
    set(object "${work}/${stem}-${target}.o")
    execute_process(
      COMMAND "${OSKELC_EXE}" --target "${target}" --mode hosted --emit-object
              "${script}" -o "${object}"
      RESULT_VARIABLE exit_code
      OUTPUT_VARIABLE stdout
      ERROR_VARIABLE stderr)
    if(NOT exit_code EQUAL 0)
      message(FATAL_ERROR
        "oskelc --target ${target} '${script}' exited ${exit_code}\n"
        "--- stdout ---\n${stdout}\n--- stderr ---\n${stderr}")
    endif()
    if(NOT EXISTS "${object}")
      message(FATAL_ERROR "oskelc --target ${target} did not write '${object}'")
    endif()
    file(READ "${object}" head HEX LIMIT 4)
    if(target MATCHES "macos")
      set(expected "cffaedfe")
    else()
      set(expected "7f454c46")
    endif()
    if(NOT head STREQUAL expected)
      message(FATAL_ERROR
        "'${object}' starts with ${head}, expected ${expected}")
    endif()
  endforeach()
endforeach()

message(STATUS "the TLS fixtures compile for the arm64 macOS and Linux destinations")
