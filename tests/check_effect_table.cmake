# Fails when the builtin effect table names something that is not a builtin.
#
# `include/effects.h` owns the vocabulary and `src/frontend/effects.cpp` the
# table, and a name there that the runtime never registers is a silent miss: the
# entry does nothing, `builtinEffects` answers "no effect" for the real builtin,
# and a `@Pure` function calling it is accepted. A rename in
# `src/runtime/builtins.cpp` therefore has to reach the table, and the table has
# to stay free of duplicates and typos.
#
# Usage: cmake -DROOT=<repository root> -P tests/check_effect_table.cmake

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(registry "${ROOT}/src/runtime/builtins.cpp")
set(table "${ROOT}/src/frontend/effects.cpp")
foreach(f IN ITEMS "${registry}" "${table}")
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "check_effect_table: '${f}' does not exist")
  endif()
endforeach()

# The names `addNative` registers: one per `in.addNative("name", ...)`.
file(STRINGS "${registry}" registry_lines REGEX "addNative\\(\"")
set(builtins "")
foreach(line IN LISTS registry_lines)
  string(REGEX MATCHALL "addNative\\(\"([^\"]+)\"" matched "${line}")
  foreach(entry IN LISTS matched)
    string(REGEX REPLACE "addNative\\(\"([^\"]+)\".*" "\\1" name "${entry}")
    list(APPEND builtins "${name}")
  endforeach()
endforeach()
list(LENGTH builtins builtin_count)
# A vacuous pass is worse than no check: the registry is ~90 names and the
# pattern that reads it is the thing most likely to break.
if(builtin_count LESS 80)
  message(FATAL_ERROR
    "check_effect_table: read only ${builtin_count} builtins from '${registry}'; "
    "the scan is broken, not the table")
endif()

# The rows of `kRows`: one per `{"name", ...}` inside it.
file(STRINGS "${table}" table_lines REGEX "^ *\\{\\\"")
set(rows "")
foreach(line IN LISTS table_lines)
  string(REGEX MATCHALL "\\{\\\"([^\\\"]+)\\\"" matched "${line}")
  foreach(entry IN LISTS matched)
    string(REGEX REPLACE "\\{\\\"([^\\\"]+)\\\".*" "\\1" name "${entry}")
    list(APPEND rows "${name}")
  endforeach()
endforeach()
list(LENGTH rows row_count)
if(row_count LESS 20)
  message(FATAL_ERROR
    "check_effect_table: read only ${row_count} effect rows from '${table}'; "
    "the scan is broken, not the table")
endif()

set(problems "")
set(seen "")
foreach(name IN LISTS rows)
  if(name IN_LIST seen)
    list(APPEND problems "'${name}' is listed twice")
  else()
    list(APPEND seen "${name}")
  endif()
  if(NOT name IN_LIST builtins)
    list(APPEND problems "'${name}' is not a builtin '${registry}' registers")
  endif()
endforeach()

# The check has to be able to see a real entry, or a broken scan would report a
# clean table.
if(NOT "print" IN_LIST seen)
  list(APPEND problems "'print' is missing from the table, so the scan proves nothing")
endif()

# `include/builtin_purity.h` owns the other half of the same question: it names
# the builtins the AOT backend may drop a call to because the call is a
# computation of its arguments. A name there that is also an effect row is a
# contradiction -- one list promises the call changes nothing and the other says
# it reaches outside the program -- and both are read by an analysis, so neither
# side can be "the wrong one".
set(purity "${ROOT}/include/builtin_purity.h")
if(NOT EXISTS "${purity}")
  message(FATAL_ERROR "check_effect_table: '${purity}' does not exist")
endif()
# Only `builtinHasNoSideEffects` answers that question; the other function in
# the header (`builtinKeepsNoArguments`) is about the arena and lists `print`,
# `exit` and `random`, which are effects by definition.
file(STRINGS "${purity}" purity_lines)
set(side_effect_free "")
set(in_side_effect_free FALSE)
set(saw_function FALSE)
foreach(line IN LISTS purity_lines)
  if(line MATCHES "inline bool builtinHasNoSideEffects")
    set(in_side_effect_free TRUE)
    set(saw_function TRUE)
  elseif(in_side_effect_free AND line MATCHES "^}")
    set(in_side_effect_free FALSE)
  elseif(in_side_effect_free)
    string(REGEX MATCHALL "\"([^\"]+)\"" matched "${line}")
    foreach(entry IN LISTS matched)
      string(REGEX REPLACE "\"([^\"]+)\".*" "\\1" name "${entry}")
      list(APPEND side_effect_free "${name}")
    endforeach()
  endif()
endforeach()
if(NOT saw_function)
  message(FATAL_ERROR
    "check_effect_table: '${purity}' has no 'builtinHasNoSideEffects' to compare against")
endif()
list(LENGTH side_effect_free purity_count)
if(purity_count LESS 20)
  message(FATAL_ERROR
    "check_effect_table: read only ${purity_count} names from '${purity}'; the scan is broken")
endif()
foreach(name IN LISTS rows)
  if(name IN_LIST side_effect_free)
    list(APPEND problems
      "'${name}' is an effect row and also listed as free of side effects in '${purity}'")
  endif()
endforeach()

if(problems)
  string(REPLACE ";" "\n  " detail "${problems}")
  message(FATAL_ERROR "check_effect_table: the effect table disagrees with the runtime\n  ${detail}")
endif()
message(STATUS "check_effect_table: ${row_count} builtin effects match the registry")
