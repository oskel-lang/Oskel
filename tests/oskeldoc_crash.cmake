# Shared by the two `oskeldoc` harnesses: a render that dies must say where.
#
# `oskeldoc` is a hosted AOT image, and on the Intel macOS runner it faults
# intermittently while rendering a whole tree (BACKLOG §6 item 72). A bare
# `Segmentation fault` names nothing, so this returns the evidence for the
# caller's own failure message -- it must never raise one itself, or the pass
# number and the module the render reached are lost, which is exactly what
# happened on the first run of `oskeldoc.image_render`.
#
# The order is: the frames from `lldb` when it stops, then the newest crash
# report, then where to look. The crash report goes in either way -- an
# intermittent fault often refuses to stop under `lldb`, and the report is what
# names the register state.

function(oskeldoc_crash_trace out_var)
  set(trace "")
  if(APPLE)
    find_program(LLDB_EXECUTABLE lldb)
    if(LLDB_EXECUTABLE)
      foreach(attempt RANGE 1 3)
        execute_process(
          COMMAND "${LLDB_EXECUTABLE}" -b -o run -o "thread backtrace all"
                  -o quit -- ${ARGN}
          RESULT_VARIABLE lldb_rc OUTPUT_VARIABLE lldb_out
          ERROR_VARIABLE lldb_err)
        if(lldb_out MATCHES "stop reason")
          string(APPEND trace
            "--- lldb, attempt ${attempt} of 3 ---\n${lldb_out}\n${lldb_err}\n")
          break()
        endif()
      endforeach()
      if(NOT trace MATCHES "stop reason")
        string(APPEND trace
          "the fault did not stop in 3 lldb runs; the crash report is the "
          "reliable trace.\n")
      endif()
    endif()
  endif()

  file(GLOB crash_reports "$ENV{HOME}/Library/Logs/DiagnosticReports/oskeldoc*.ips")
  if(crash_reports)
    list(SORT crash_reports)
    list(GET crash_reports -1 newest)
    file(READ "${newest}" report LIMIT 4000)
    string(APPEND trace "--- ${newest} (first 4000 bytes) ---\n${report}\n")
  else()
    string(APPEND trace
      "no crash report under ~/Library/Logs/DiagnosticReports; on a host "
      "without one, run the render under lldb by hand.\n")
  endif()

  set(${out_var} "${trace}" PARENT_SCOPE)
endfunction()
