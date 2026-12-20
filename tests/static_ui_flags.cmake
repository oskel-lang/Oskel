# `--static-ui` is an image-only link choice: it cannot combine with the
# relocatable/shared outputs, and a freestanding or WebAssembly destination has
# no static UI bundle. Each refusal is exit 64 and names the rule, so a user
# does not reach a linker with a half-configured command line.
#
# The positive path needs the static bundle and is exercised by the release
# packaging job; this script pins the argument validation on every host.

if(NOT DEFINED OSKELC_EXE OR NOT DEFINED OSKEL_SCRIPT)
  message(FATAL_ERROR "static_ui_flags.cmake requires OSKELC_EXE and OSKEL_SCRIPT")
endif()

function(expect_refusal name)
  execute_process(
    COMMAND "${OSKELC_EXE}" ${ARGN} "${OSKEL_SCRIPT}" -o "${CMAKE_CURRENT_BINARY_DIR}/${name}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(NOT code EQUAL 64)
    message(FATAL_ERROR
      "${name}: exited ${code}, expected 64\n--- stdout ---\n${out}\n--- stderr ---\n${err}")
  endif()
  if(NOT err MATCHES "static-ui")
    message(FATAL_ERROR "${name}: stderr does not name --static-ui:\n${err}")
  endif()
endfunction()

expect_refusal(static_ui_emit_object --static-ui --mode hosted --emit-object)
expect_refusal(static_ui_emit_shared --static-ui --mode hosted --emit-shared)
expect_refusal(static_ui_freestanding --static-ui --mode freestanding)
expect_refusal(static_ui_wasm --static-ui --target wasm32-freestanding-wasm)
