# The Windows AOT image carries a `.pdata`/`.xdata` for the chunk, its
# functions, the `main` wrapper and every runtime helper that uses the shared
# `prologue`/`epilogue`. A program with one function still records far more
# than its source functions, so a shrunken directory means the runtime helpers
# stopped being recorded.
#
# Both body emitters are checked, because the records are the one part of the
# image a body emitter has to publish itself: `--emit-ir` walks the IR instead
# of the opcodes, and an image it wrote without the ranges would fault only
# while a Windows handler unwinds through it.
if(NOT OSKEL_EXE)
  message(FATAL_ERROR "OSKEL_EXE not set")
endif()

file(WRITE "aot_unwind.oskl" "fn f(x: int): int {\n  return x;\n}\nprint(f(1));\n")

function(check_unwind tag ir)
  set(image "aot_unwind-${tag}.exe")
  file(REMOVE "${image}")
  if(ir)
    set(env "OSKEL_IR_EMIT=1")
  else()
    # The bytecode emitter is the escape hatch (docs/aot-ir.md §13.2); the IR
    # one is the default, so this half names the escape to keep covering it.
    set(env "OSKEL_BYTECODE_EMIT=1")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${env} "${OSKEL_EXE}" build
            --target x86_64-windows-win64 -o "${image}" "aot_unwind.oskl"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "oskel build (${tag}) failed (${rc}): ${err}")
  endif()
  file(READ "${image}" ALL HEX)
  # PE32+ optional header at 0x58; the exception directory (index 3) size at
  # 0x58 + 112 + 24 + 4, little endian.
  math(EXPR off "2 * (0x58 + 112 + 24 + 4)")
  string(SUBSTRING "${ALL}" ${off} 8 size_hex)
  string(SUBSTRING "${size_hex}" 6 2 b3)
  string(SUBSTRING "${size_hex}" 4 2 b2)
  string(SUBSTRING "${size_hex}" 2 2 b1)
  string(SUBSTRING "${size_hex}" 0 2 b0)
  math(EXPR size "0x${b3}${b2}${b1}${b0}" OUTPUT_FORMAT DECIMAL)
  if(size LESS 1200)
    message(FATAL_ERROR
      "the ${tag} AOT image records only ${size} bytes of exception data; "
      "the runtime helpers are missing")
  endif()
  math(EXPR entries "${size} / 12")
  math(EXPR whole "${entries} * 12")
  if(NOT size EQUAL whole)
    message(FATAL_ERROR
      "the ${tag} AOT image records ${size} bytes, not whole RUNTIME_FUNCTION entries")
  endif()
  message(STATUS "${tag} AOT exception data: ${size} bytes (${entries} entries)")
endfunction()

check_unwind(bytecode FALSE)
check_unwind(ir TRUE)
