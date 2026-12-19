# End-to-end check for a runtime error raised inside the compiler-emitted
# prelude. `oskel build` must succeed, and the image must exit with the VM's
# code and report the same wording.
#
# `aot_runtime_error.cmake` is the fuller harness: it also compares the source
# position, the quoted line and the stack trace. A prelude instruction has a
# position in the generated source but no line in the user's file, so the VM
# quotes an empty snippet there; this harness checks the contract a caller can
# observe instead of asserting on the synthetic position.
#
# Expects:
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKEL_SCRIPT=<the .oskl file to build>
#   -DOSKEL_TEST_NAME=<the CTest name, used for a unique output path>
#   -DOSKEL_EXPECTED_EXIT=<the runtime-error code the VM also uses>
#   -DOSKEL_EXPECTED_MESSAGE=<regex both engines must match>
# Optional:
#   -DOSKEL_BUILD_MODE=hosted|freestanding

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_SCRIPT OR NOT DEFINED OSKEL_TEST_NAME
   OR NOT DEFINED OSKEL_EXPECTED_EXIT OR NOT DEFINED OSKEL_EXPECTED_MESSAGE)
  message(FATAL_ERROR
    "aot_runtime_message.cmake requires OSKEL_EXE, OSKEL_SCRIPT, "
    "OSKEL_TEST_NAME, OSKEL_EXPECTED_EXIT and OSKEL_EXPECTED_MESSAGE")
endif()

set(build_mode_args "")
if(DEFINED OSKEL_BUILD_MODE)
  set(build_mode_args "--mode" "${OSKEL_BUILD_MODE}")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(exe_suffix ".exe")
else()
  set(exe_suffix "")
endif()
set(out "${CMAKE_CURRENT_BINARY_DIR}/${OSKEL_TEST_NAME}${exe_suffix}")
file(REMOVE "${out}")

execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" -o "${out}" ${build_mode_args}
  RESULT_VARIABLE build_exit
  OUTPUT_VARIABLE build_stdout
  ERROR_VARIABLE build_stderr
)
if(NOT build_exit EQUAL 0)
  message(FATAL_ERROR
    "oskel build exited ${build_exit}\n--- stdout ---\n${build_stdout}\n"
    "--- stderr ---\n${build_stderr}")
endif()

execute_process(
  COMMAND "${OSKEL_EXE}" "${OSKEL_SCRIPT}"
  RESULT_VARIABLE vm_exit
  OUTPUT_VARIABLE vm_stdout
  ERROR_VARIABLE vm_stderr
)
if(NOT vm_exit EQUAL OSKEL_EXPECTED_EXIT)
  message(FATAL_ERROR "the VM exited ${vm_exit}, expected ${OSKEL_EXPECTED_EXIT}")
endif()
if(NOT vm_stderr MATCHES "${OSKEL_EXPECTED_MESSAGE}")
  message(FATAL_ERROR
    "the VM does not report the expected error:\n"
    "--- expected (regex) ---\n${OSKEL_EXPECTED_MESSAGE}\n"
    "--- stderr ---\n${vm_stderr}")
endif()

execute_process(
  COMMAND "${out}"
  RESULT_VARIABLE run_exit
  OUTPUT_VARIABLE run_stdout
  ERROR_VARIABLE run_stderr
)
if(NOT run_exit EQUAL OSKEL_EXPECTED_EXIT)
  message(FATAL_ERROR
    "the generated binary exited ${run_exit}, expected ${OSKEL_EXPECTED_EXIT}\n"
    "--- stdout ---\n${run_stdout}\n--- stderr ---\n${run_stderr}")
endif()
if(NOT run_stdout STREQUAL vm_stdout)
  message(FATAL_ERROR
    "the generated binary disagrees with the VM on stdout\n"
    "--- vm ---\n${vm_stdout}\n--- binary ---\n${run_stdout}")
endif()
if(NOT run_stderr MATCHES "${OSKEL_EXPECTED_MESSAGE}")
  message(FATAL_ERROR
    "the generated binary does not report the expected error:\n"
    "--- expected (regex) ---\n${OSKEL_EXPECTED_MESSAGE}\n"
    "--- stderr ---\n${run_stderr}")
endif()
