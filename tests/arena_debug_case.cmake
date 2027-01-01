# The `$OSKEL_ARENA_DEBUG` dump (BACKLOG §6 #72 and #82).
#
# The collector has no other observability, so this switch is what makes a
# sweep inspectable. It is read by the *compiler*, so the assertions here are
# three-sided:
#
#   1. a build that does not ask for it prints nothing on stderr and keeps the
#      program's own output -- an image that does not opt in is unchanged;
#   2. a build that does (`OSKEL_ARENA_DEBUG=1` in the compiler's environment)
#      prints one line per collection, with every footer field;
#   3. the two images differ, which is what proves the switch is compile-time
#      and not a branch in the emitted program.
#
# Expects:
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKEL_SCRIPT=<the .oskl file to build>
#   -DOSKEL_EXPECTED_STDOUT=<the exact stdout both runs must print>
#   -DOSKEL_TEST_NAME=<the CTest name, used for unique output paths>

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKEL_SCRIPT OR NOT DEFINED OSKEL_EXPECTED_STDOUT
   OR NOT DEFINED OSKEL_TEST_NAME)
  message(FATAL_ERROR
    "arena_debug_case.cmake requires OSKEL_EXE, OSKEL_SCRIPT, OSKEL_EXPECTED_STDOUT "
    "and OSKEL_TEST_NAME")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(exe_suffix ".exe")
else()
  set(exe_suffix "")
endif()
set(plain "${CMAKE_CURRENT_BINARY_DIR}/${OSKEL_TEST_NAME}${exe_suffix}")
set(debug "${CMAKE_CURRENT_BINARY_DIR}/${OSKEL_TEST_NAME}_debug${exe_suffix}")
file(REMOVE "${plain}" "${debug}")

# 1. The default build: the switch is absent, so the dump must not exist.
execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" -o "${plain}"
  RESULT_VARIABLE plain_build
  OUTPUT_VARIABLE plain_build_out
  ERROR_VARIABLE plain_build_err)
if(NOT plain_build EQUAL 0)
  message(FATAL_ERROR
    "the plain build exited ${plain_build}\n--- stdout ---\n${plain_build_out}\n"
    "--- stderr ---\n${plain_build_err}")
endif()

execute_process(
  COMMAND "${plain}"
  RESULT_VARIABLE plain_run
  OUTPUT_VARIABLE plain_out
  ERROR_VARIABLE plain_err)
if(NOT plain_run EQUAL 0)
  message(FATAL_ERROR "the plain image exited ${plain_run}\n--- stderr ---\n${plain_err}")
endif()
string(STRIP "${plain_out}" plain_trimmed)
if(NOT plain_trimmed STREQUAL OSKEL_EXPECTED_STDOUT)
  message(FATAL_ERROR
    "the plain image printed '${plain_trimmed}', expected '${OSKEL_EXPECTED_STDOUT}'")
endif()
if(NOT plain_err STREQUAL "")
  message(FATAL_ERROR
    "a build without \$OSKEL_ARENA_DEBUG wrote to stderr:\n${plain_err}")
endif()

# 2. The same program with the switch: one well-formed line per collection.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env OSKEL_ARENA_DEBUG=1
          "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" -o "${debug}"
  RESULT_VARIABLE debug_build
  OUTPUT_VARIABLE debug_build_out
  ERROR_VARIABLE debug_build_err)
if(NOT debug_build EQUAL 0)
  message(FATAL_ERROR
    "the debug build exited ${debug_build}\n--- stdout ---\n${debug_build_out}\n"
    "--- stderr ---\n${debug_build_err}")
endif()

execute_process(
  COMMAND "${debug}"
  RESULT_VARIABLE debug_run
  OUTPUT_VARIABLE debug_out
  ERROR_VARIABLE debug_err)
if(NOT debug_run EQUAL 0)
  message(FATAL_ERROR "the debug image exited ${debug_run}\n--- stderr ---\n${debug_err}")
endif()
string(STRIP "${debug_out}" debug_trimmed)
if(NOT debug_trimmed STREQUAL OSKEL_EXPECTED_STDOUT)
  message(FATAL_ERROR
    "the debug image printed '${debug_trimmed}', expected '${OSKEL_EXPECTED_STDOUT}'")
endif()

set(dump_pattern
    "^arena: base=[0-9]+ length=[0-9]+ limit=[0-9]+ freeTop=[0-9]+ top=[0-9]+ prev=[0-9]+ live=[0-9]+ first=[0-9]+$")
string(REPLACE "\n" ";" dump_lines "${debug_err}")
set(dumps 0)
foreach(line IN LISTS dump_lines)
  if(line STREQUAL "")
    continue()
  endif()
  if(NOT line MATCHES "${dump_pattern}")
    message(FATAL_ERROR "the dump line '${line}' does not match the documented fields")
  endif()
  math(EXPR dumps "${dumps} + 1")
endforeach()
if(dumps LESS 1)
  message(FATAL_ERROR
    "\$OSKEL_ARENA_DEBUG was set and the run collected nothing:\n${debug_err}")
endif()

# 3. The switch is a compile-time decision: the two images cannot be the same.
file(SIZE "${plain}" plain_size)
file(SIZE "${debug}" debug_size)
if(plain_size EQUAL debug_size)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E compare_files "${plain}" "${debug}"
    RESULT_VARIABLE same)
  if(same EQUAL 0)
    message(FATAL_ERROR "\$OSKEL_ARENA_DEBUG did not change the image")
  endif()
endif()

message(STATUS "${OSKEL_TEST_NAME}: ${dumps} collection dump(s), image ${debug_size} bytes")
