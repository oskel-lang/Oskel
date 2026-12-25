# Type-checks the page-engine bridge's macOS branch on a host that is not a
# Mac.
#
# The bridge is one C file with three backends behind `#if`: WebKitGTK on Linux,
# WebView2 on `_WIN32` and WKWebView on `__APPLE__`. Only one of them compiles
# on any given runner, so a call the macOS branch gets wrong is invisible to
# Linux and Windows -- which is how `oskel_webview_create` gained a policy
# argument and the WKWebView `file` branch kept a two-argument message send
# through the whole of a pull request's Linux and Windows jobs.
#
# The branch is plain C over `dlfcn.h` and the Objective-C runtime looked up at
# run time, so a POSIX host can type-check it with `-D__APPLE__` and
# `-fsyntax-only`: no Apple header, no Mac, no linking. Windows has no
# `dlfcn.h`, so CMake registers this test on every other platform.
#
# Registered by CMakeLists.txt. Expects:
#   -DOSKEL_CC=<the C compiler that built the shim>
#   -DOSKEL_SHIM=<bindings/webview/webview_shim.c>
#   -DOSKEL_INCLUDE=<bindings/webview>

foreach(required OSKEL_CC OSKEL_SHIM OSKEL_INCLUDE)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "check_webview_branches: ${required} is not set")
  endif()
endforeach()

execute_process(
  COMMAND "${OSKEL_CC}" -fsyntax-only -D__APPLE__ "-I${OSKEL_INCLUDE}" "${OSKEL_SHIM}"
  RESULT_VARIABLE code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)
if(NOT code EQUAL 0)
  message(FATAL_ERROR
    "the macOS branch of webview_shim.c does not compile:\n${out}${err}")
endif()
