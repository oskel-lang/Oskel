# A `native fn` the host does not provide must be reported as such, not as the
# `undefined variable '<name>'` a typo produces (BACKLOG section 3 item 13).
#
# The fixture catches the call with `pcall`, so it exits 0; what this test adds
# is the load-time warning on stderr, which is what makes the gap visible before
# the program runs.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_SCRIPT)
  message(FATAL_ERROR "native_fn_warning.cmake requires OSKEL_EXE and OSKEL_SCRIPT")
endif()

execute_process(
  COMMAND "${OSKEL_EXE}" "${OSKEL_SCRIPT}"
  RESULT_VARIABLE run_exit
  OUTPUT_VARIABLE run_stdout
  ERROR_VARIABLE run_stderr
)
if(NOT run_exit EQUAL 0)
  message(FATAL_ERROR
    "the trap fixture exited ${run_exit}\n--- stderr ---\n${run_stderr}")
endif()
if(NOT run_stderr MATCHES "warning: native function 'notProvidedByAnyHost' is not provided by this host")
  message(FATAL_ERROR
    "the VM did not warn about the unprovided native\n--- stderr ---\n${run_stderr}")
endif()
if(run_stderr MATCHES "undefined variable")
  message(FATAL_ERROR
    "the VM reported an undefined variable instead of the native gap\n--- stderr ---\n${run_stderr}")
endif()
if(NOT run_stdout MATCHES "native fn trap ok")
  message(FATAL_ERROR "the fixture did not finish\n--- stdout ---\n${run_stdout}")
endif()
