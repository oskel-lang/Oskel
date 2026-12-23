# Vocabulary test for the Oskel `bindgen`.
#
# It generates from `tests/bindgen/units.h`, checks the exact lines the FFI
# vocabulary calls for, then feeds the module back to `oskel -c`. The
# end-to-end fixture (`run_bindgen_case.cmake`) covers the shapes whose ABI
# support depends on the build; this file pins the parts that are portable:
# literal macros, the macro/function collision, byte pointers, the array
# parameter and the typedef-named anonymous struct.
#
# Registered by CMakeLists.txt. Expects:
#   -DBINDGEN_EXE=<path to the bindgen executable>
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DBINDGEN_DIR=<tests/bindgen directory>

if(NOT DEFINED BINDGEN_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED BINDGEN_DIR)
  message(FATAL_ERROR "check_bindgen_units.cmake requires BINDGEN_EXE, OSKEL_EXE and BINDGEN_DIR")
endif()

set(header "${BINDGEN_DIR}/units.h")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/bindgen_units.oskl")

function(generate output)
  execute_process(
    COMMAND "${BINDGEN_EXE}" ${ARGN} "${header}" -o "${output}"
    RESULT_VARIABLE exit_code
    OUTPUT_VARIABLE stdout_text
    ERROR_VARIABLE stderr_text)
  if(NOT exit_code EQUAL 0)
    message(FATAL_ERROR
      "bindgen ${ARGN} exited ${exit_code}\n--- stdout ---\n${stdout_text}\n"
      "--- stderr ---\n${stderr_text}")
  endif()
  if(NOT stdout_text STREQUAL "")
    message(FATAL_ERROR "bindgen wrote to stdout despite -o")
  endif()
  file(READ "${output}" text)
  set(generated_text "${text}" PARENT_SCOPE)
endfunction()

function(expect text needle)
  string(FIND "${text}" "${needle}" found)
  if(found EQUAL -1)
    message(FATAL_ERROR "the generated module is missing '${needle}'\n--- generated ---\n${text}")
  endif()
endfunction()

function(reject text needle)
  string(FIND "${text}" "${needle}" found)
  if(NOT found EQUAL -1)
    message(FATAL_ERROR "the generated module contains '${needle}'\n--- generated ---\n${text}")
  endif()
endfunction()

function(expect_regex text pattern)
  if(NOT text MATCHES "${pattern}")
    message(FATAL_ERROR
      "the generated module does not match '${pattern}'\n--- generated ---\n${text}")
  endif()
endfunction()

generate("${generated}")
set(text "${generated_text}")

# Object-like literal macros become module constants, in decimal where the
# source wrote another base; a function-like or expression macro does not.
expect("${text}" "let HEX = 255;")
expect("${text}" "let OCT = 493;")
expect("${text}" "let NEG = -7;")
expect("${text}" "let FLOAT = 1.5;")
expect("${text}" "let EXP = 1.0e3;")
expect("${text}" "let STR = \"ok\";")
expect("${text}" "let CH = 65;")
reject("${text}" "let FN")
reject("${text}" "let EXPR")
reject("${text}" "let EMPTY")
reject("${text}" "let for")

# A macro that shares a name with a function yields the function; a reserved
# keyword never becomes a binding.
expect("${text}" "fn ANSWER(): int32;")
reject("${text}" "let ANSWER")

# A typedef-named anonymous struct is declared under the typedef's name, and a
# later bare reference spells it.
expect("${text}" "struct div_t {")
expect("${text}" "fn div(num: int32, denom: int32): div_t;")

# Only a plain `char *` is a NUL-terminated string; the explicit byte forms are
# buffers. An array parameter decays to a pointer.
expect("${text}" "fn text(out: cstring): void;")
expect("${text}" "fn bytes(out: ptr): void;")
expect("${text}" "fn sum(values: ptr, n: int32): int32;")

# A struct by value and a callback are emitted where the destination ABI can
# marshal them, and written commented out where it cannot.
expect_regex("${text}" "(// )?fn make\\(x: int32, y: int32\\): Point;")
expect_regex("${text}" "(// )?fn apply\\(cb: fn\\(int32\\): int32, n: int32\\): int32;")
expect_regex("${text}" "(// )?fn printf\\(fmt: cstring, \\.\\.\\.\\): int32;")

# An enum is an `int` at the ABI; its members are module constants and a
# negative explicit value continues correctly.
expect("${text}" "let RED = 0;")
expect("${text}" "let GREEN = 5;")
expect("${text}" "let BLUE = 6;")
expect("${text}" "let NEGV = -2;")
expect("${text}" "let AFTER = -1;")
expect("${text}" "fn pick(seed: int32): int32;")

# LP64: a 64-bit `long` and a 32-bit `wchar_t`; the typedef is kept as a name.
expect("${text}" "fn a(): int64;")
expect("${text}" "fn b(): uint64;")
expect("${text}" "fn c(): int64;")
expect("${text}" "fn d(): uint64;")
expect("${text}" "fn e(): int32;")
expect("${text}" "fn length(s: cstring): uint64;")

# LLP64 flips `long` and `wchar_t`.
generate("${generated}" --target llp64)
set(text "${generated_text}")
expect("${text}" "fn a(): int32;")
expect("${text}" "fn b(): uint32;")
expect("${text}" "fn e(): uint16;")

# The destination ABI, not the host, decides which optional shapes are
# commented out.
generate("${generated}" --target lp64 --abi aapcs64)
set(text "${generated_text}")
expect("${text}" "// fn make(x: int32, y: int32): Point;")
expect("${text}" "// fn apply(cb: fn(int32): int32, n: int32): int32;")
expect("${text}" "// fn printf(fmt: cstring, ...): int32;")

# The default module is accepted by the compiler.
generate("${generated}")
execute_process(
  COMMAND "${OSKEL_EXE}" -c "${generated}"
  RESULT_VARIABLE check_exit
  OUTPUT_VARIABLE check_stdout
  ERROR_VARIABLE check_stderr)
if(NOT check_exit EQUAL 0)
  message(FATAL_ERROR
    "oskel -c rejected the generated module (exit ${check_exit})\n"
    "--- generated ---\n${generated}\n--- stderr ---\n${check_stderr}")
endif()
