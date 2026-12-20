# A program that opens a window must not get a console window behind it. On
# Windows the image's PE subsystem decides that: the compiler writes 2 (GUI)
# for a program that imports `std.ui.window` and 3 (console) for everything
# else, and `--subsystem` overrides the default in either direction.
#
# This is the end-to-end gate: the fixture really imports `std.ui.window` and
# the image really goes through the host C linker (`cl` or mingw), so the
# `/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup` pair (or the mingw
# `--subsystem,windows` + console-CRT-entry pair) is what the header proves. It
# needs the UI bundle, which is why it is registered only where CMake found
# SDL3 and Skia -- the pull-request workflow does not install that bundle, so
# the link half runs where the bundle exists and the *decision* is pinned on
# every runner by `oskel.build_windows_subsystem` (the `.oskc` requirement bit).
#
# Inputs: `OSKEL_EXE`, `OSKEL_SCRIPT` (a `std.ui.window` program), `WORK_DIR`.

foreach(required OSKEL_EXE OSKEL_SCRIPT WORK_DIR)
  if(NOT DEFINED ${required})
    message(FATAL_ERROR "${required} is required")
  endif()
endforeach()

# Reads a little-endian integer out of `image`: `bytes` bytes at `offset`.
function(read_le image offset bytes out)
  file(READ "${image}" raw OFFSET ${offset} LIMIT ${bytes} HEX)
  set(value 0)
  set(shift 0)
  math(EXPR last "${bytes} - 1")
  foreach(index RANGE ${last})
    math(EXPR position "2 * ${index}")
    string(SUBSTRING "${raw}" ${position} 2 byte)
    math(EXPR scaled "0x${byte} << ${shift}")
    math(EXPR value "${value} + ${scaled}")
    math(EXPR shift "${shift} + 8")
  endforeach()
  set(${out} ${value} PARENT_SCOPE)
endfunction()

function(read_subsystem image out)
  read_le("${image}" 60 4 lfanew)
  math(EXPR offset "${lfanew} + 24 + 68")
  read_le("${image}" ${offset} 2 value)
  set(${out} ${value} PARENT_SCOPE)
endfunction()

set(WORK_DIR "${WORK_DIR}/windows-ui-subsystem")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(build_window_image name expected)
  set(image "${WORK_DIR}/${name}.exe")
  execute_process(
    COMMAND "${OSKEL_EXE}" build --mode hosted ${ARGN} "${OSKEL_SCRIPT}" -o "${image}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
  if(NOT status EQUAL 0)
    message(FATAL_ERROR "${name}: the build failed (${status})\n${output}${error}")
  endif()
  read_subsystem("${image}" subsystem)
  if(NOT subsystem EQUAL ${expected})
    message(FATAL_ERROR
      "${name}: the image says subsystem ${subsystem}, expected ${expected}")
  endif()
endfunction()

# The default: a window program is a GUI binary, with no console behind it.
build_window_image(gui_default 2)
# The override keeps the console, which is what a window program that logs to
# stdout wants when it is started from a terminal.
build_window_image(console_override 3 --subsystem console)
