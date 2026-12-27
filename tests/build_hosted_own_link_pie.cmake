# End-to-end test for PHASE 10.2f: the position-independent image (`--pie`).
#
# The image is `ET_DYN` with a base of 0, so the kernel picks where it lands and
# every absolute word the image wrote is an `R_X86_64_RELATIVE`. The helper
# reports the base the loader chose:
#
#   * `--pie` -- the image reports itself placed and page aligned, and two runs
#     land on different pages (ASLR), which a fixed-address image cannot do;
#   * without `--pie` -- base 0, the historical fixed image;
#   * `oskel build --pie` and `oskelld --pie` produce the same bytes;
#   * a `-fno-pie` object is refused by name (a 32-bit address cannot be
#     re-based), and so is `--pie` on anything but x86-64 Linux.
#
# Expects: -DOSKEL_EXE, -DOSKELC_EXE, -DOSKELD_EXE, -DOSKEL_SCRIPT,
# -DOSKEL_TEST_NAME, -DOSKEL_HELPER_OBJECT, -DOSKEL_ABSOLUTE_OBJECT,
# -DOSKEL_EXPECTED_OUTPUT.

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKELC_EXE OR NOT DEFINED OSKELD_EXE
   OR NOT DEFINED OSKEL_SCRIPT OR NOT DEFINED OSKEL_TEST_NAME
   OR NOT DEFINED OSKEL_HELPER_OBJECT OR NOT DEFINED OSKEL_ABSOLUTE_OBJECT
   OR NOT DEFINED OSKEL_EXPECTED_OUTPUT)
  message(FATAL_ERROR
    "build_hosted_own_link_pie.cmake requires OSKEL_EXE, OSKELC_EXE, "
    "OSKELD_EXE, OSKEL_SCRIPT, OSKEL_TEST_NAME, OSKEL_HELPER_OBJECT, "
    "OSKEL_ABSOLUTE_OBJECT and OSKEL_EXPECTED_OUTPUT")
endif()

string(REPLACE "\\n" "\n" expected "${OSKEL_EXPECTED_OUTPUT}")
set(expected "${expected}\n")
set(dir "${CMAKE_CURRENT_BINARY_DIR}")
set(main_object "${dir}/${OSKEL_TEST_NAME}.o")
set(pie_image "${dir}/${OSKEL_TEST_NAME}-pie")
set(own_image "${dir}/${OSKEL_TEST_NAME}-own")
set(fixed_image "${dir}/${OSKEL_TEST_NAME}-fixed")
file(REMOVE "${main_object}" "${pie_image}" "${own_image}" "${fixed_image}")

# The script prints `slot N` last, so everything the run has to say is one
# prefix of the expected text plus that line.
function(oskel_pie_run binary base_line label)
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
  if(NOT run_stdout MATCHES "slot ([0-9]+)\n$")
    message(FATAL_ERROR
      "'${label}' does not end on a slot line\n--- actual ---\n${run_stdout}")
  endif()
  # `string(REGEX REPLACE)` overwrites `CMAKE_MATCH_*`, so the page is read out
  # before the line is stripped from the output.
  set(page "${CMAKE_MATCH_1}")
  string(REGEX REPLACE "slot [0-9]+\n$" "" actual "${run_stdout}")
  if(NOT actual STREQUAL expected)
    message(FATAL_ERROR
      "'${label}' disagrees with the expected output\n"
      "--- expected ---\n${expected}\n--- actual ---\n${actual}")
  endif()
  set(${base_line} "${page}" PARENT_SCOPE)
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

# 1. `oskelld --pie`, twice: the base is the loader's, so the two runs differ.
foreach(run 1 2)
  execute_process(
    COMMAND "${OSKELD_EXE}" "${main_object}" "${OSKEL_HELPER_OBJECT}" --pie
            -o "${pie_image}"
    RESULT_VARIABLE link_exit
    OUTPUT_VARIABLE link_stdout
    ERROR_VARIABLE link_stderr)
  if(NOT link_exit EQUAL 0 OR NOT EXISTS "${pie_image}")
    message(FATAL_ERROR
      "oskelld --pie exited ${link_exit}\n--- stdout ---\n${link_stdout}\n"
      "--- stderr ---\n${link_stderr}")
  endif()
  oskel_pie_run("${pie_image}" base_${run} "oskelld --pie (run ${run})")
endforeach()

if(base_1 STREQUAL "0")
  message(FATAL_ERROR "a --pie image reports page 0, so it was not placed by the loader")
endif()
# ASLR is a kernel setting; when it is off the base is still non-zero and page
# aligned (a PIE), it just does not move, so only that half is skipped.
set(randomize "")
if(EXISTS "/proc/sys/kernel/randomize_va_space")
  file(READ "/proc/sys/kernel/randomize_va_space" randomize)
  string(STRIP "${randomize}" randomize)
endif()
if(randomize STREQUAL "0")
  message(STATUS "ASLR is disabled on this host; the two bases are allowed to match")
elseif(base_1 STREQUAL base_2)
  message(FATAL_ERROR
    "two runs of the --pie image were loaded at the same page ${base_1}; "
    "randomize_va_space is '${randomize}'")
endif()

# 2. `oskel build --pie` closes the same bytes.
execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" --mode hosted --linker own --pie
          --link-object "${OSKEL_HELPER_OBJECT}" -o "${own_image}"
  RESULT_VARIABLE own_exit
  OUTPUT_VARIABLE own_stdout
  ERROR_VARIABLE own_stderr)
if(NOT own_exit EQUAL 0 OR NOT EXISTS "${own_image}")
  message(FATAL_ERROR
    "oskel build --pie exited ${own_exit}\n--- stdout ---\n${own_stdout}\n"
    "--- stderr ---\n${own_stderr}")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${own_image}" "${pie_image}"
  RESULT_VARIABLE compare_exit)
if(NOT compare_exit EQUAL 0)
  message(FATAL_ERROR "oskelld --pie and `oskel build --pie` disagree on the image")
endif()

# 2b. `oskelc` is the same compiler, so the same flag closes the same bytes.
set(from_compiler "${dir}/${OSKEL_TEST_NAME}-oskelc")
file(REMOVE "${from_compiler}")
execute_process(
  COMMAND "${OSKELC_EXE}" "${OSKEL_SCRIPT}" --mode hosted --linker own --pie
          --link-object "${OSKEL_HELPER_OBJECT}" -o "${from_compiler}"
  RESULT_VARIABLE compiler_exit
  OUTPUT_VARIABLE compiler_stdout
  ERROR_VARIABLE compiler_stderr)
if(NOT compiler_exit EQUAL 0 OR NOT EXISTS "${from_compiler}")
  message(FATAL_ERROR
    "oskelc --pie exited ${compiler_exit}\n--- stdout ---\n${compiler_stdout}\n"
    "--- stderr ---\n${compiler_stderr}")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${from_compiler}" "${pie_image}"
  RESULT_VARIABLE compiler_compare_exit)
if(NOT compiler_compare_exit EQUAL 0)
  message(FATAL_ERROR "oskelc --pie and oskelld --pie disagree on the image")
endif()

# 3. Without `--pie` the image keeps the fixed base, and the base reads as 0.
execute_process(
  COMMAND "${OSKELD_EXE}" "${main_object}" "${OSKEL_HELPER_OBJECT}" -o "${fixed_image}"
  RESULT_VARIABLE fixed_exit
  OUTPUT_VARIABLE fixed_stdout
  ERROR_VARIABLE fixed_stderr)
if(NOT fixed_exit EQUAL 0)
  message(FATAL_ERROR
    "oskelld (fixed) exited ${fixed_exit}\n--- stdout ---\n${fixed_stdout}\n"
    "--- stderr ---\n${fixed_stderr}")
endif()
execute_process(
  COMMAND "${fixed_image}"
  RESULT_VARIABLE fixed_run_exit
  OUTPUT_VARIABLE fixed_run_stdout
  ERROR_VARIABLE fixed_run_stderr)
if(NOT fixed_run_exit EQUAL 0)
  message(FATAL_ERROR
    "the fixed image exited ${fixed_run_exit}\n--- stdout ---\n${fixed_run_stdout}\n"
    "--- stderr ---\n${fixed_run_stderr}")
endif()
if(NOT fixed_run_stdout MATCHES "pie false\n" OR NOT fixed_run_stdout MATCHES "slot 0\n")
  message(FATAL_ERROR
    "the fixed image does not report `pie false` and slot 0\n"
    "--- actual ---\n${fixed_run_stdout}")
endif()

# 4. A 32-bit absolute address cannot be re-based: `-fno-pie` writes one. The
#    helper comes along so the fixture's own imports resolve and the refusal is
#    the one this case is about.
execute_process(
  COMMAND "${OSKELD_EXE}" "${main_object}" "${OSKEL_HELPER_OBJECT}"
          "${OSKEL_ABSOLUTE_OBJECT}" --pie
          -o "${dir}/${OSKEL_TEST_NAME}-absolute"
  RESULT_VARIABLE absolute_exit
  OUTPUT_VARIABLE absolute_stdout
  ERROR_VARIABLE absolute_stderr)
if(absolute_exit EQUAL 0)
  message(FATAL_ERROR "a `-fno-pie` object was linked into a position-independent image")
endif()
if(NOT absolute_stderr MATCHES "position-independent image cannot re-base")
  message(FATAL_ERROR
    "the 32-bit absolute refusal does not explain itself\n"
    "--- stderr ---\n${absolute_stderr}")
endif()

# 5. `--pie` is an executable for the own linker on x86-64 Linux only.
execute_process(
  COMMAND "${OSKEL_EXE}" build "${OSKEL_SCRIPT}" --mode hosted --pie
          -o "${dir}/${OSKEL_TEST_NAME}-nolinker"
  RESULT_VARIABLE host_exit
  ERROR_VARIABLE host_stderr)
if(NOT host_exit EQUAL 64 OR NOT host_stderr MATCHES "--pie")
  message(FATAL_ERROR
    "'--pie' without '--linker own' was not a usage error (exit ${host_exit})\n"
    "--- stderr ---\n${host_stderr}")
endif()
execute_process(
  COMMAND "${OSKELD_EXE}" "${main_object}" --pie --target windows-x64
          -o "${dir}/${OSKEL_TEST_NAME}-windows"
  RESULT_VARIABLE windows_exit
  ERROR_VARIABLE windows_stderr)
if(NOT windows_exit EQUAL 64 OR NOT windows_stderr MATCHES "--pie")
  message(FATAL_ERROR
    "'oskelld --pie --target windows-x64' was not a usage error (exit ${windows_exit})\n"
    "--- stderr ---\n${windows_stderr}")
endif()
