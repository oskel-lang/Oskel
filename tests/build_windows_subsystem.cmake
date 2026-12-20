# A Windows image carries a subsystem in its optional header, and it decides
# whether the loader creates a console window for the process: 3 (console) puts
# a `cmd` frame behind a program that draws its own window, 2 (GUI) does not.
#
# The compiler derives the default from the program: `std.ui.window` opens a
# window, so its image is a GUI one, and every other program keeps its console.
# `--subsystem` overrides the default in both directions.
#
# The image is written by the project's own PE linker, so the check reads the
# optional header directly and needs neither a Windows host nor a C toolchain.
#
# `oskelld` closes the object by hand, so it carries the same flag: a program
# linked outside `oskel build` can still ask for a GUI image.
#
# The decision itself is the compiler's: a program that imports `std.ui.window`
# records the requirement in its `.oskc` header (`kOskcNeedsWindow`), so building
# from an image makes the same choice the source would. That half needs no
# linker and no UI bundle, so it is checked here too.
#
# Inputs: `OSKEL_EXE`, `OSKEL_COMPILER`, `OSKEL_SCRIPT` (a plain `print`
# program), `OSKEL_UI_SCRIPT` (a `std.ui.window` program), `WORK_DIR`.

foreach(required OSKEL_EXE OSKEL_COMPILER OSKEL_LD OSKEL_SCRIPT OSKEL_UI_SCRIPT WORK_DIR)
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

# The PE subsystem of `image`, read from its optional header.
function(read_subsystem image out)
  read_le("${image}" 60 4 lfanew)
  math(EXPR offset "${lfanew} + 24 + 68")
  read_le("${image}" ${offset} 2 value)
  set(${out} ${value} PARENT_SCOPE)
endfunction()

set(WORK_DIR "${WORK_DIR}/windows-subsystem")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(common
  --mode hosted
  --linker own
  "${OSKEL_SCRIPT}")

function(build_image name expected)
  set(image "${WORK_DIR}/${name}.exe")
  execute_process(
    COMMAND "${OSKEL_EXE}" build ${ARGN} ${common} -o "${image}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
  if(NOT status EQUAL 0)
    message(FATAL_ERROR "${name}: the build failed (${status})\n${output}${error}")
  endif()
  if(NOT EXISTS "${image}")
    message(FATAL_ERROR "${name}: no image was written")
  endif()
  read_subsystem("${image}" subsystem)
  if(NOT subsystem EQUAL ${expected})
    message(FATAL_ERROR
      "${name}: the image says subsystem ${subsystem}, expected ${expected}")
  endif()
endfunction()

# A program that prints is a console program.
build_image(console_default 3 --target x86_64-windows-win64)
build_image(console_explicit 3 --target x86_64-windows-win64 --subsystem console)

# A GUI image is the same program with the other subsystem; the flag is what a
# program that draws through a raw `extern "C"` window API asks for.
build_image(gui 2 --target x86_64-windows-win64 --subsystem windows)

function(expect_rejection name pattern)
  execute_process(
    COMMAND "${OSKEL_EXE}" build ${ARGN}
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
  if(NOT status EQUAL 64)
    message(FATAL_ERROR
      "${name}: expected exit 64, got ${status}\n${output}${error}")
  endif()
  if(NOT error MATCHES "${pattern}")
    message(FATAL_ERROR
      "${name}: the diagnostic does not name the rule\n${error}")
  endif()
endfunction()

expect_rejection(unknown_subsystem "unknown subsystem 'graphical'"
  --target x86_64-windows-win64 --mode hosted --subsystem graphical
  "${OSKEL_SCRIPT}" -o "${WORK_DIR}/bad.exe")
expect_rejection(needs_hosted "requires '--mode hosted'"
  --target x86_64-windows-win64 --subsystem windows
  "${OSKEL_SCRIPT}" -o "${WORK_DIR}/bad.exe")
# `--subsystem` names a Windows property, so a build for another destination
# rejects it. A Windows host *is* that destination, so the same command line is
# the valid form there and the check asks for the image instead.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  build_image(host_target 2 --subsystem windows)
else()
  expect_rejection(windows_only "applies to the x86_64-windows-win64 target only"
    --mode hosted --subsystem windows
    "${OSKEL_SCRIPT}" -o "${WORK_DIR}/bad.exe")
endif()
# The compiler marks a window program in the image header. The bit is the
# fourth `u32` after the magic: magic, version, flags, ABI, requirements.
function(build_image_file script name)
  set(image "${WORK_DIR}/${name}.oskc")
  execute_process(
    COMMAND "${OSKEL_COMPILER}" -c "${script}" -o "${image}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
  if(NOT status EQUAL 0)
    message(FATAL_ERROR "${name}: the compile failed (${status})\n${output}${error}")
  endif()
  read_le("${image}" 16 4 needs)
  set(${name} ${needs} PARENT_SCOPE)
endfunction()

build_image_file("${OSKEL_UI_SCRIPT}" ui_needs)
math(EXPR window_bit "${ui_needs} & 32")
if(NOT window_bit EQUAL 32)
  message(FATAL_ERROR
    "a std.ui.window program did not record the window requirement (needs ${ui_needs})")
endif()
build_image_file("${OSKEL_SCRIPT}" plain_needs)
math(EXPR plain_window_bit "${plain_needs} & 32")
if(NOT plain_window_bit EQUAL 0)
  message(FATAL_ERROR
    "a program without a window recorded the window requirement (needs ${plain_needs})")
endif()

# `oskelld` reads the object `--emit-object` writes and writes the same image.
set(link_object "${WORK_DIR}/hello.obj")
execute_process(
  COMMAND "${OSKEL_EXE}" build --target x86_64-windows-win64 --mode hosted
          --emit-object "${OSKEL_SCRIPT}" -o "${link_object}"
  RESULT_VARIABLE status
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "the object build failed (${status})\n${output}${error}")
endif()
set(link_image "${WORK_DIR}/linked.exe")
execute_process(
  COMMAND "${OSKEL_LD}" --target windows-x64 "${link_object}" -o "${link_image}"
          --subsystem windows
  RESULT_VARIABLE status
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "oskelld failed (${status})\n${output}${error}")
endif()
read_subsystem("${link_image}" linked)
if(NOT linked EQUAL 2)
  message(FATAL_ERROR "oskelld wrote subsystem ${linked}, expected 2")
endif()
execute_process(
  COMMAND "${OSKEL_LD}" --target windows-x64 "${link_object}" -o "${link_image}"
  RESULT_VARIABLE status)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "oskelld failed without the flag (${status})")
endif()
read_subsystem("${link_image}" linked_default)
if(NOT linked_default EQUAL 3)
  message(FATAL_ERROR "oskelld defaulted to subsystem ${linked_default}, expected 3")
endif()

expect_rejection(not_an_object "applies to an executable image"
  --target x86_64-windows-win64 --mode hosted --emit-object --subsystem windows
  "${OSKEL_SCRIPT}" -o "${WORK_DIR}/bad.obj")
