# Size and parity test for AOT reachability (BACKLOG §6 item 83).
#
# An image carries a proto only when a reachable proto reaches it, a module body
# only when a reachable proto reads one of its exports, and a builtin body only
# when a reachable proto needs the name. This fixture pins the three sizes that
# follow from that, because none of them is visible in the output of a program
# that runs:
#
#   - an import nothing uses costs almost nothing (the `std.math` module body and
#     its twenty functions used to be emitted, and the freestanding libm came
#     with them: 43 KB on a program that printed one line);
#   - using one export of a module does not carry the rest, and using `abs` does
#     not carry the transcendental bodies;
#   - a file beside the entry point that nothing imports is not in the image at
#     all, and a function of an imported module that nothing calls is not either.
#
# Every case also runs on the VM and as an image and the two outputs must match,
# so a size that shrank by dropping code the program needs fails here.
#
# Expects:
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DWORK_DIR=<directory for the temporary sources and images>

if(NOT DEFINED OSKEL_EXE OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "aot_import_size.cmake requires OSKEL_EXE and WORK_DIR")
endif()

set(dir "${WORK_DIR}/aot_import_size")
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}")

# The program every case starts from: one line, no import, no module.
set(baseline_source "print(\"Hola Mundo\");\n")

# Runs `script` on the VM and as a freestanding image, compares the two outputs
# and answers the image size in `${prefix}_size`.
function(build_and_check name script)
  get_filename_component(stem "${script}" NAME_WE)
  set(image "${dir}/${stem}.bin")
  set(vm_out "${dir}/${stem}.vm.out")
  set(image_out "${dir}/${stem}.image.out")
  set(image_err "${dir}/${stem}.image.err")
  file(REMOVE "${image}" "${vm_out}" "${image_out}" "${image_err}")

  execute_process(
    COMMAND "${OSKEL_EXE}" "${script}"
    RESULT_VARIABLE vm_exit
    OUTPUT_FILE "${vm_out}"
    ERROR_VARIABLE vm_err
    TIMEOUT 120)
  if(NOT vm_exit EQUAL 0)
    message(FATAL_ERROR "the VM failed to run ${name} (exit ${vm_exit})\n${vm_err}")
  endif()

  execute_process(
    COMMAND "${OSKEL_EXE}" build "${script}" --mode freestanding -o "${image}"
    RESULT_VARIABLE build_exit
    OUTPUT_VARIABLE build_out
    ERROR_VARIABLE build_err
    TIMEOUT 120)
  if(NOT build_exit EQUAL 0)
    message(FATAL_ERROR
      "the build of ${name} exited ${build_exit}\n--- stdout ---\n${build_out}\n"
      "--- stderr ---\n${build_err}")
  endif()

  execute_process(
    COMMAND "${image}"
    RESULT_VARIABLE image_exit
    OUTPUT_FILE "${image_out}"
    ERROR_FILE "${image_err}"
    TIMEOUT 120)
  file(READ "${vm_out}" vm_text)
  file(READ "${image_out}" image_text)
  file(READ "${image_err}" image_error_text)
  if(NOT image_exit EQUAL 0)
    message(FATAL_ERROR
      "the image of ${name} exited ${image_exit}\n--- stdout ---\n${image_text}\n"
      "--- stderr ---\n${image_error_text}")
  endif()
  if(NOT image_text STREQUAL vm_text)
    message(FATAL_ERROR
      "the image of ${name} disagrees with the VM\n--- vm ---\n${vm_text}\n"
      "--- image ---\n${image_text}")
  endif()

  file(SIZE "${image}" size)
  set(${name}_size "${size}" PARENT_SCOPE)
endfunction()

# --- an import nothing uses ---------------------------------------------------

file(WRITE "${dir}/baseline.oskl" "${baseline_source}")
file(WRITE "${dir}/unused_qualified.oskl" "import std.math;\n${baseline_source}")
file(WRITE "${dir}/unused_wildcard.oskl" "import std.math.*;\n${baseline_source}")
file(WRITE "${dir}/unused_selective.oskl" "import { sqrt } from std.math;\n${baseline_source}")
build_and_check(baseline "${dir}/baseline.oskl")
build_and_check(unused_qualified "${dir}/unused_qualified.oskl")
build_and_check(unused_wildcard "${dir}/unused_wildcard.oskl")
build_and_check(unused_selective "${dir}/unused_selective.oskl")

# --- one export used, the rest not -------------------------------------------

file(WRITE "${dir}/used_abs.oskl" "import std.math.*;\nprint(abs(-3));\n")
file(WRITE "${dir}/used_sin.oskl" "import std.math.*;\nprint(sin(0.0));\n")
build_and_check(used_abs "${dir}/used_abs.oskl")
build_and_check(used_sin "${dir}/used_sin.oskl")

# --- a module beside the entry point, and the functions in it ----------------

file(WRITE "${dir}/helpers.oskl"
  "fn helperOne(n: int): int {\n"
  "  var acc = 0;\n"
  "  for (var i = 0; i < n; i = i + 1) {\n"
  "    acc = acc + i * 3 - 1;\n"
  "    if (acc > 1000) { acc = acc - 7; }\n"
  "  }\n"
  "  return acc;\n"
  "}\n"
  "fn helperTwo(n: int): int {\n"
  "  var acc = 1;\n"
  "  for (var i = 0; i < n; i = i + 1) {\n"
  "    acc = acc * 2 + i - 3;\n"
  "    if (acc > 5000) { acc = acc - 11; }\n"
  "  }\n"
  "  return acc;\n"
  "}\n"
  "fn helperThree(n: int): int {\n"
  "  var acc = 2;\n"
  "  for (var i = 0; i < n; i = i + 1) {\n"
  "    acc = acc + i * 5 + 2;\n"
  "    if (acc > 900) { acc = acc - 13; }\n"
  "  }\n"
  "  return acc;\n"
  "}\n")
file(WRITE "${dir}/one.oskl" "import helpers;\nprint(helpers.helperOne(5));\n")
file(WRITE "${dir}/all.oskl"
  "import helpers;\nprint(helpers.helperOne(5));\nprint(helpers.helperTwo(5));\n"
  "print(helpers.helperThree(5));\n")
build_and_check(one "${dir}/one.oskl")
build_and_check(all "${dir}/all.oskl")

# A file beside the entry point that nothing imports must not be in the image at
# all: the same program builds to the same bytes with the file present and
# removed. The path is part of the image (a runtime error names its source), so
# the comparison is between two builds of the *same* entry point, not two files.
file(WRITE "${dir}/sibling.oskl"
  "fn siblingHelper(): int { return 42; }\nprint(\"sibling loaded\");\n")
file(WRITE "${dir}/sibling_main.oskl" "${baseline_source}")
execute_process(
  COMMAND "${OSKEL_EXE}" build "${dir}/sibling_main.oskl" --mode freestanding
          -o "${dir}/with_sibling.bin"
  RESULT_VARIABLE with_exit
  OUTPUT_QUIET
  ERROR_VARIABLE with_err
  TIMEOUT 120)
if(NOT with_exit EQUAL 0)
  message(FATAL_ERROR "the build with an unimported sibling exited ${with_exit}\n${with_err}")
endif()
file(REMOVE "${dir}/sibling.oskl")
execute_process(
  COMMAND "${OSKEL_EXE}" build "${dir}/sibling_main.oskl" --mode freestanding
          -o "${dir}/without_sibling.bin"
  RESULT_VARIABLE without_exit
  OUTPUT_QUIET
  ERROR_VARIABLE without_err
  TIMEOUT 120)
if(NOT without_exit EQUAL 0)
  message(FATAL_ERROR "the build without the sibling exited ${without_exit}\n${without_err}")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${dir}/with_sibling.bin" "${dir}/without_sibling.bin"
  RESULT_VARIABLE compare_exit)
if(NOT compare_exit EQUAL 0)
  message(FATAL_ERROR
    "a module beside the entry point that nothing imports changed the image; "
    "compare with_sibling.bin and without_sibling.bin")
endif()

# --- the budgets --------------------------------------------------------------
#
# The numbers are measured on this tree and carry roughly a third of headroom,
# because the standard library and the message pool grow. What must not happen is
# a return to emitting the module body (a few kilobytes) or the libm (tens of
# kilobytes) for a program that does not use them; re-derive the measurements
# with the same programs when a budget needs raising, and raise it here rather
# than dropping the case.

math(EXPR unused_qualified_cost "${unused_qualified_size} - ${baseline_size}")
math(EXPR unused_wildcard_cost "${unused_wildcard_size} - ${baseline_size}")
math(EXPR unused_selective_cost "${unused_selective_size} - ${baseline_size}")
math(EXPR used_abs_cost "${used_abs_size} - ${unused_wildcard_size}")
math(EXPR transcendental_cost "${used_sin_size} - ${used_abs_size}")
math(EXPR helpers_cost "${all_size} - ${one_size}")

if(unused_qualified_cost GREATER 6144)
  message(FATAL_ERROR
    "`import std.math;` that nothing uses costs ${unused_qualified_cost} bytes "
    "(${unused_qualified_size} against ${baseline_size}); the module body and its "
    "functions were emitted for a program that does not read them")
endif()
if(unused_selective_cost GREATER 6144)
  message(FATAL_ERROR
    "`import { sqrt } from std.math;` that nothing uses costs ${unused_selective_cost} "
    "bytes (${unused_selective_size} against ${baseline_size})")
endif()
if(unused_wildcard_cost GREATER 16384)
  message(FATAL_ERROR
    "`import std.math.*;` that nothing uses costs ${unused_wildcard_cost} bytes "
    "(${unused_wildcard_size} against ${baseline_size}); the wildcard binds every "
    "export, and the bindings are the only cost a dropped module may leave")
endif()
if(used_abs_cost GREATER 16384)
  message(FATAL_ERROR
    "calling `abs` after `import std.math.*;` costs ${used_abs_cost} bytes over the "
    "unused import (${used_abs_size} against ${unused_wildcard_size}); a function "
    "the program does not call was carried in")
endif()
if(transcendental_cost LESS 16384)
  message(FATAL_ERROR
    "`sin` costs only ${transcendental_cost} bytes over `abs` (${used_sin_size} "
    "against ${used_abs_size}); the libm bodies are emitted for a program that "
    "never reads one, or `sin` lost its body")
endif()
if(helpers_cost LESS 512)
  message(FATAL_ERROR
    "calling three functions of a module costs only ${helpers_cost} bytes over "
    "calling one (${all_size} against ${one_size}); the functions nothing calls "
    "were emitted, or the called ones were dropped")
endif()
