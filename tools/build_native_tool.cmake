# Builds one of the Oskel-implemented tools (`oskelp`, `oskeldoc`, `bindgen`)
# as a hosted AOT image.
#
# The implementation is the tool's own `main.oskl`; the engine is this build's
# `oskel` and the compiler is this build's `oskelc`. The own linker closes the
# image, so the build does not need a host C compiler or a developer prompt:
# that matters on the Visual Studio generator, where a custom command does not
# inherit the environment `vcvarsall.bat` sets.
#
# CMake passes every path explicitly. A missing input is a configure-level
# contract violation, not a tool that silently falls back to the VM.

foreach(required OSKEL_EXE OSKELC OSKEL_SOURCE OSKEL_MODULE_ROOT OSKEL_OUTPUT)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "build_native_tool: ${required} is not set")
  endif()
endforeach()

if(NOT EXISTS "${OSKEL_EXE}")
  message(FATAL_ERROR "build_native_tool: oskel not found: ${OSKEL_EXE}")
endif()
if(NOT EXISTS "${OSKELC}")
  message(FATAL_ERROR "build_native_tool: oskelc not found: ${OSKELC}")
endif()
if(NOT EXISTS "${OSKEL_SOURCE}")
  message(FATAL_ERROR "build_native_tool: source not found: ${OSKEL_SOURCE}")
endif()

execute_process(
  COMMAND ${CMAKE_COMMAND} -E env
          "OSKEL_MODULE_ROOT=${OSKEL_MODULE_ROOT}"
          "OSKELC=${OSKELC}"
          "${OSKEL_EXE}" build "${OSKEL_SOURCE}"
          --mode hosted --linker own -o "${OSKEL_OUTPUT}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error)
if(NOT result EQUAL 0)
  message(FATAL_ERROR
    "native tool build failed (${result}) for ${OSKEL_SOURCE}\n"
    "${output}${error}")
endif()

if(NOT EXISTS "${OSKEL_OUTPUT}")
  message(FATAL_ERROR
    "native tool build reported success but wrote no image: ${OSKEL_OUTPUT}\n"
    "${output}${error}")
endif()
