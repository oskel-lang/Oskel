# Cross-target build test for the arm64 macOS container.
#
# `tests/cross_targets.cmake` covers the four containers one host emits from
# `native_build_hello.oskl`. The arm64 lowering binds a narrower surface than
# the x86-64 one -- the rest of the `Core` builtin catalogue is BACKLOG §28 --
# so it gets its own fixture and its own script instead of a flag on that one.
# What is checked here is the property the target needs: the lowering, the
# Mach-O object writer and the own linker are host-independent, the short alias
# names the same target, a build is deterministic, the image names
# `CPU_TYPE_ARM64`, and on an Apple Silicon host the image runs and agrees with
# the VM.
#
# Expects -DOSKEL_EXE, -DOSKEL_SCRIPT and -DOSKEL_TEST_NAME.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_SCRIPT OR NOT DEFINED OSKEL_TEST_NAME)
  message(FATAL_ERROR
    "cross_targets_arm64.cmake requires OSKEL_EXE, OSKEL_SCRIPT and OSKEL_TEST_NAME")
endif()

set(work "${CMAKE_CURRENT_BINARY_DIR}/${OSKEL_TEST_NAME}")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}")

function(arm64_build target output)
  execute_process(
    COMMAND "${OSKEL_EXE}" build --target "${target}" --mode hosted --linker own
            "${OSKEL_SCRIPT}" -o "${output}"
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr)
  if(NOT exit_code EQUAL 0)
    message(FATAL_ERROR
      "oskel build --target ${target} exited ${exit_code}\n"
      "--- stdout ---\n${stdout}\n--- stderr ---\n${stderr}")
  endif()
  if(NOT EXISTS "${output}")
    message(FATAL_ERROR "oskel build --target ${target} did not create '${output}'")
  endif()
endfunction()

set(image "${work}/app-macos-arm64")
arm64_build("aarch64-macos-aapcs64" "${image}")
arm64_build("macos-arm64" "${work}/app-macos-arm64-alias")
arm64_build("aarch64-macos-aapcs64" "${work}/app-macos-arm64-repeat")

# The magic and `CPU_TYPE_ARM64` in one eight-byte prefix: a build that emitted
# the x86-64 container under the arm64 name would keep the magic and change
# these four bytes, so checking only `cffaedfe` would not notice.
file(READ "${image}" head HEX LIMIT 8)
if(NOT head STREQUAL "cffaedfe0c000001")
  message(FATAL_ERROR
    "'${image}' starts with ${head}, expected the arm64 Mach-O header")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${image}"
          "${work}/app-macos-arm64-alias"
  RESULT_VARIABLE alias_exit)
if(NOT alias_exit EQUAL 0)
  message(FATAL_ERROR "the macos-arm64 alias produced a different image")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${image}"
          "${work}/app-macos-arm64-repeat"
  RESULT_VARIABLE repeat_exit)
if(NOT repeat_exit EQUAL 0)
  message(FATAL_ERROR "a repeated arm64 build produced a different image")
endif()

# `--emit-object` plus `oskelld` is the same image as `--linker own`, so the
# object an external build consumes describes exactly what the direct path
# links. `oskelld` ships beside the engine, so it is found from `OSKEL_EXE`
# rather than from `PATH`.
execute_process(
  COMMAND "${OSKEL_EXE}" build --target macos-arm64 --emit-object
          "${OSKEL_SCRIPT}" -o "${work}/app-macos-arm64.o"
  RESULT_VARIABLE object_exit
  ERROR_VARIABLE object_stderr)
if(NOT object_exit EQUAL 0)
  message(FATAL_ERROR
    "oskel build --emit-object exited ${object_exit}\n${object_stderr}")
endif()
get_filename_component(engine_dir "${OSKEL_EXE}" DIRECTORY)
set(oskelld_exe "${engine_dir}/oskelld${CMAKE_EXECUTABLE_SUFFIX}")
if(EXISTS "${oskelld_exe}")
  execute_process(
    COMMAND "${oskelld_exe}" --target macos-arm64 "${work}/app-macos-arm64.o"
            -o "${work}/app-macos-arm64-linked"
    RESULT_VARIABLE ld_exit
    ERROR_VARIABLE ld_stderr)
  if(NOT ld_exit EQUAL 0)
    message(FATAL_ERROR "oskelld exited ${ld_exit}\n${ld_stderr}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${work}/app-macos-arm64-linked" "${image}"
    RESULT_VARIABLE ld_compare)
  if(NOT ld_compare EQUAL 0)
    message(FATAL_ERROR
      "oskelld and `--linker own` produced different arm64 images")
  endif()
endif()

# The execution gate is an Apple Silicon host. On every other host the image
# builds and is checked structurally, which is what the rest of this script is
# for; `oskel.build_arm64` runs the same fixture through the host C compiler.
string(TOLOWER "${CMAKE_HOST_SYSTEM_PROCESSOR}" host_arch)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND
   host_arch MATCHES "^(arm64|aarch64)$")
  execute_process(
    COMMAND "${OSKEL_EXE}" "${OSKEL_SCRIPT}"
    RESULT_VARIABLE vm_exit
    OUTPUT_VARIABLE vm_stdout
    ERROR_VARIABLE vm_stderr)
  if(NOT vm_exit EQUAL 0)
    message(FATAL_ERROR "the VM failed to run the fixture (exit ${vm_exit})\n${vm_stderr}")
  endif()
  execute_process(
    COMMAND "${image}"
    RESULT_VARIABLE run_exit
    OUTPUT_VARIABLE run_stdout
    ERROR_VARIABLE run_stderr)
  if(NOT run_exit EQUAL 0)
    message(FATAL_ERROR "the arm64 image exited ${run_exit}\n${run_stderr}")
  endif()
  if(NOT run_stdout STREQUAL vm_stdout)
    message(FATAL_ERROR
      "the arm64 image disagrees with the VM\n"
      "--- vm ---\n${vm_stdout}\n--- image ---\n${run_stdout}")
  endif()
endif()

message(STATUS "the arm64 macOS image builds, is deterministic and names its architecture")
