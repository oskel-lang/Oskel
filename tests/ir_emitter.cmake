# The AOT IR emitter (docs/aot-ir.md §13.2) is the default, and this is its
# gate: the same source must print the same bytes from the VM, from the
# bytecode-emitted image and from the IR-emitted image, and a row the emitter
# does not lower must be *refused by name* instead of coming out mis-compiled.
# `$OSKEL_BYTECODE_EMIT=1` is the escape hatch the bytecode half builds with --
# the escape the plan deletes in phase 2, so it is pinned here for as long as it
# exists.
#
# Three runs per fixture, one process each: the VM is the reference the other
# two are compared with.

if(NOT DEFINED OSKEL_EXE OR NOT EXISTS "${OSKEL_EXE}")
  message(FATAL_ERROR "ir_emitter: OSKEL_EXE is not set")
endif()
if(NOT DEFINED BUILD_DIR)
  message(FATAL_ERROR "ir_emitter: BUILD_DIR is not set")
endif()

if(NOT DEFINED FIXTURE)
  set(FIXTURE "ir_emitter_scalar")
endif()
set(fixture "${ROOT}/tests/${FIXTURE}.oskl")
if(NOT EXISTS "${fixture}")
  message(FATAL_ERROR "ir_emitter: '${fixture}' does not exist")
endif()
file(MAKE_DIRECTORY "${BUILD_DIR}")

# The same argument vector goes to all three runs, so a fixture that reads
# `args()` (the runtime slice) compares equal rather than empty against empty.
# It is a CMake list, one element per argument, the way `build_binary.cmake`
# spells it: a quoted element with a space survives as one argument.
if(NOT DEFINED OSKEL_ARGS)
  set(OSKEL_ARGS "one;two words")
endif()

function(run_reference out_var)
  execute_process(
    COMMAND "${OSKEL_EXE}" "${fixture}" ${OSKEL_ARGS}
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the VM exited ${rc}\n${err}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

function(build_and_run image flag out_var)
  file(REMOVE "${image}")
  if(flag)
    set(env "OSKEL_IR_EMIT=1")
  else()
    set(env "OSKEL_BYTECODE_EMIT=1")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${env} "${OSKEL_EXE}" build -o "${image}" "${fixture}"
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
    RESULT_VARIABLE build_rc)
  if(NOT build_rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the build failed (${build_rc})\n${build_out}${build_err}")
  endif()
  execute_process(
    COMMAND "${image}" ${OSKEL_ARGS}
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the image exited ${rc}\n${err}")
  endif()
  set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

run_reference(reference)
build_and_run("${BUILD_DIR}/${FIXTURE}-bytecode" FALSE bytecode_out)
build_and_run("${BUILD_DIR}/${FIXTURE}-ir" TRUE ir_out)

if(NOT bytecode_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the bytecode image diverged from the VM\n"
                      "--- vm\n${reference}--- image\n${bytecode_out}")
endif()
if(NOT ir_out STREQUAL reference)
  message(FATAL_ERROR "ir_emitter: the IR image diverged from the VM\n"
                      "--- vm\n${reference}--- ir\n${ir_out}")
endif()

# The last row §13.2 recorded as unlowered was the Windows unwind record set:
# the image describes every proto's frame in `.pdata`/`.xdata`, and an IR body
# that published no range there produced an image the system unwinder cannot
# walk -- a fault that only shows while a Windows handler runs. Both emitters
# publish the same records now, so the check is structural and runs on every
# host: build the fixture for `x86_64-windows-win64` with each emitter and read
# the optional header's exception directory (data directory index 3). It has to
# exist, be a whole number of 12-byte `RUNTIME_FUNCTION` entries, and describe
# the same functions the bytecode image does -- the runtime helpers and the
# protos are the same set, so a count that differs means a body went
# unrecorded. Three earlier samples graduated the same way, so this check moves
# with the contract.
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

# The `.pdata` bytes an image carries: data directory 3 of its optional header.
function(read_unwind_bytes image out)
  read_le("${image}" 60 4 lfanew)
  math(EXPR entry "${lfanew} + 24 + 112 + 3 * 8")
  math(EXPR directory "${entry} + 4")
  read_le("${image}" ${directory} 4 size)
  set(${out} ${size} PARENT_SCOPE)
endfunction()

function(build_windows_image ir name)
  set(image "${BUILD_DIR}/${FIXTURE}-windows-${name}.exe")
  file(REMOVE "${image}")
  if(ir)
    set(env "OSKEL_IR_EMIT=1")
  else()
    set(env "OSKEL_BYTECODE_EMIT=1")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${env} "${OSKEL_EXE}" build
            --target x86_64-windows-win64
            -o "${image}" "${fixture}"
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
    RESULT_VARIABLE build_rc)
  if(NOT build_rc EQUAL 0)
    message(FATAL_ERROR "ir_emitter: the ${name} Windows build exited ${build_rc}\n"
                        "${build_out}${build_err}")
  endif()
  read_unwind_bytes("${image}" bytes)
  set(${name} ${bytes} PARENT_SCOPE)
endfunction()

build_windows_image(FALSE bytecode_unwind)
build_windows_image(TRUE ir_unwind)
math(EXPR unwind_entries "${ir_unwind} / 12")
math(EXPR unwind_whole "${unwind_entries} * 12")
if(ir_unwind EQUAL 0 OR ir_unwind LESS 12 OR NOT ir_unwind EQUAL unwind_whole)
  message(FATAL_ERROR
    "ir_emitter: the IR Windows image describes ${ir_unwind} unwind bytes, not whole entries")
endif()
if(NOT ir_unwind EQUAL bytecode_unwind)
  message(FATAL_ERROR
    "ir_emitter: the IR image describes ${ir_unwind} unwind bytes, the bytecode one ${bytecode_unwind}")
endif()
