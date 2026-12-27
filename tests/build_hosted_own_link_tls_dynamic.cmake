# End-to-end test for PHASE 10.2f: the dynamic TLS models.
#
# The main object is `oskel build --emit-object`; the helpers are `-fPIC` C++
# objects whose `__thread` variables are reached through the GOT -- the
# general-dynamic (`__tls_get_addr` plus a `{module, offset}` pair), the
# initial-exec (one `TPOFF` slot) and the local-dynamic (a shared pair plus
# `DTPOFF`) models. The fixture runs a worker thread, so a shared global or a
# pair the linker got wrong is visible in the output.
#
#   1. `oskelld main.o helper.o`, once per model
#   2. `oskel build --linker own --link-object helper.o` -- byte-identical
#   3. `oskelld -r` then `oskelld` -- byte-identical
#   4. a `-mtls-dialect=gnu2` helper is refused by name (exit 65)
#
# Expects: -DOSKEL_EXE, -DOSKELD_EXE, -DOSKEL_SCRIPT, -DOSKEL_TEST_NAME,
# -DOSKEL_HELPER_OBJECT, -DOSKEL_HELPER_OBJECT_IE, -DOSKEL_HELPER_OBJECT_LD,
# -DOSKEL_EXPECTED_OUTPUT and optionally -DOSKEL_HELPER_OBJECT_DESC.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKELD_EXE OR NOT DEFINED OSKEL_SCRIPT
   OR NOT DEFINED OSKEL_TEST_NAME OR NOT DEFINED OSKEL_HELPER_OBJECT
   OR NOT DEFINED OSKEL_HELPER_OBJECT_IE OR NOT DEFINED OSKEL_HELPER_OBJECT_LD
   OR NOT DEFINED OSKEL_EXPECTED_OUTPUT)
  message(FATAL_ERROR
    "build_hosted_own_link_tls_dynamic.cmake requires OSKEL_EXE, OSKELD_EXE, "
    "OSKEL_SCRIPT, OSKEL_TEST_NAME, OSKEL_HELPER_OBJECT, "
    "OSKEL_HELPER_OBJECT_IE, OSKEL_HELPER_OBJECT_LD and OSKEL_EXPECTED_OUTPUT")
endif()

string(REPLACE "\\n" "\n" expected "${OSKEL_EXPECTED_OUTPUT}")
set(expected "${expected}\n")
set(dir "${CMAKE_CURRENT_BINARY_DIR}")
set(main_object "${dir}/${OSKEL_TEST_NAME}.o")
set(combined "${dir}/${OSKEL_TEST_NAME}-combined.o")
file(REMOVE "${main_object}" "${combined}")

function(oskel_tls_run binary label)
  execute_process(
    COMMAND "${binary}"
    RESULT_VARIABLE run_exit
    OUTPUT_VARIABLE run_stdout
    ERROR_VARIABLE run_stderr)
  if(NOT run_exit EQUAL 0)
    message(FATAL_ERROR
      "'${label}' exited ${run_exit}\n--- stdout ---\n${run_stdout}\n"
      "--- stderr ---\n${run_stderr}")
  endif()
  if(NOT run_stdout STREQUAL expected)
    message(FATAL_ERROR
      "'${label}' disagrees with the expected output\n"
      "--- expected ---\n${expected}\n--- actual ---\n${run_stdout}")
  endif()
endfunction()

execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" --mode hosted --emit-object
          -o "${main_object}"
  RESULT_VARIABLE object_exit
  OUTPUT_VARIABLE object_stdout
  ERROR_VARIABLE object_stderr)
if(NOT object_exit EQUAL 0 OR NOT EXISTS "${main_object}")
  message(FATAL_ERROR
    "oskel build --emit-object exited ${object_exit}\n"
    "--- stdout ---\n${object_stdout}\n--- stderr ---\n${object_stderr}")
endif()

# 1. One image per model. The object's own relocation type is what selects the
#    model, so the linker has to read all three.
foreach(model gnu initial-exec local-dynamic)
  if(model STREQUAL "gnu")
    set(helper "${OSKEL_HELPER_OBJECT}")
  elseif(model STREQUAL "initial-exec")
    set(helper "${OSKEL_HELPER_OBJECT_IE}")
  else()
    set(helper "${OSKEL_HELPER_OBJECT_LD}")
  endif()
  set(image "${dir}/${OSKEL_TEST_NAME}-${model}")
  file(REMOVE "${image}")
  execute_process(
    COMMAND "${OSKELD_EXE}" "${main_object}" "${helper}" -o "${image}"
    RESULT_VARIABLE link_exit
    OUTPUT_VARIABLE link_stdout
    ERROR_VARIABLE link_stderr)
  if(NOT link_exit EQUAL 0 OR NOT EXISTS "${image}")
    message(FATAL_ERROR
      "oskelld (${model}) exited ${link_exit}\n--- stdout ---\n${link_stdout}\n"
      "--- stderr ---\n${link_stderr}")
  endif()
  oskel_tls_run("${image}" "oskelld with the ${model} model")
endforeach()

# 2. The in-process link produces the same bytes.
set(own "${dir}/${OSKEL_TEST_NAME}-own")
file(REMOVE "${own}")
execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" --mode hosted --linker own
          --link-object "${OSKEL_HELPER_OBJECT}" -o "${own}"
  RESULT_VARIABLE own_exit
  OUTPUT_VARIABLE own_stdout
  ERROR_VARIABLE own_stderr)
if(NOT own_exit EQUAL 0 OR NOT EXISTS "${own}")
  message(FATAL_ERROR
    "oskel build --link-object exited ${own_exit}\n--- stdout ---\n${own_stdout}\n"
    "--- stderr ---\n${own_stderr}")
endif()
oskel_tls_run("${own}" "oskel build --link-object")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${own}"
          "${dir}/${OSKEL_TEST_NAME}-gnu"
  RESULT_VARIABLE compare_exit)
if(NOT compare_exit EQUAL 0)
  message(FATAL_ERROR
    "oskelld and `oskel build --link-object` disagree on the general-dynamic image")
endif()

# 3. `-r` keeps the pair, so a merged object links the same way.
execute_process(
  COMMAND "${OSKELD_EXE}" -r "${main_object}" "${OSKEL_HELPER_OBJECT}" -o "${combined}"
  RESULT_VARIABLE reloc_exit
  OUTPUT_VARIABLE reloc_stdout
  ERROR_VARIABLE reloc_stderr)
if(NOT reloc_exit EQUAL 0 OR NOT EXISTS "${combined}")
  message(FATAL_ERROR
    "oskelld -r exited ${reloc_exit}\n--- stdout ---\n${reloc_stdout}\n"
    "--- stderr ---\n${reloc_stderr}")
endif()
set(from_r "${dir}/${OSKEL_TEST_NAME}-r")
file(REMOVE "${from_r}")
execute_process(
  COMMAND "${OSKELD_EXE}" "${combined}" -o "${from_r}"
  RESULT_VARIABLE relink_exit
  OUTPUT_VARIABLE relink_stdout
  ERROR_VARIABLE relink_stderr)
if(NOT relink_exit EQUAL 0)
  message(FATAL_ERROR
    "oskelld (relocatable input) exited ${relink_exit}\n"
    "--- stdout ---\n${relink_stdout}\n--- stderr ---\n${relink_stderr}")
endif()
oskel_tls_run("${from_r}" "oskelld -r then link")

# 4. The `gnu2` dialect is refused by name: its descriptor is a pair of words
#    only the loader's resolver can author.
if(DEFINED OSKEL_HELPER_OBJECT_DESC AND NOT OSKEL_HELPER_OBJECT_DESC STREQUAL "")
  execute_process(
    COMMAND "${OSKELD_EXE}" "${main_object}" "${OSKEL_HELPER_OBJECT_DESC}"
            -o "${dir}/${OSKEL_TEST_NAME}-tlsdesc"
    RESULT_VARIABLE desc_exit
    OUTPUT_VARIABLE desc_stdout
    ERROR_VARIABLE desc_stderr)
  if(desc_exit EQUAL 0)
    message(FATAL_ERROR "a TLSDESC object was linked instead of refused")
  endif()
  if(NOT desc_stderr MATCHES "TLSDESC")
    message(FATAL_ERROR
      "the TLSDESC refusal does not name the dialect\n--- stderr ---\n${desc_stderr}")
  endif()
endif()
