# Shared by the two `oskeldoc` harnesses: a render that dies must say where.
#
# `oskeldoc` is a hosted AOT image, and on the Intel macOS runner it faults
# intermittently while rendering a whole tree (BACKLOG §6 item 72). A bare
# `Segmentation fault` names nothing, and `lldb` stops at the fault and prints
# every frame, which is what names the emitted helper and the frame. Retry until
# the process actually stops and say plainly when it never does.

function(oskeldoc_crash_trace)
  if(NOT APPLE)
    return()
  endif()
  find_program(LLDB_EXECUTABLE lldb)
  if(NOT LLDB_EXECUTABLE)
    return()
  endif()
  foreach(attempt RANGE 1 3)
    execute_process(
      COMMAND "${LLDB_EXECUTABLE}" -b -o run -o "thread backtrace all" -o quit
              -- ${ARGN}
      RESULT_VARIABLE lldb_rc OUTPUT_VARIABLE lldb_out ERROR_VARIABLE lldb_err)
    if(lldb_out MATCHES "stop reason")
      message(FATAL_ERROR
        "--- lldb, attempt ${attempt} of 3 ---\n${lldb_out}\n${lldb_err}")
    endif()
  endforeach()
  message(FATAL_ERROR
    "the fault did not reproduce in 3 lldb runs; the crash report is the "
    "reliable trace: tail -200 ~/Library/Logs/DiagnosticReports/oskeldoc-*.ips")
endfunction()
