# Verifies the three engines against the builtin catalogue.
#
# `include/native/builtin_catalogue.h` is the single name list (and the reason each name
# is absent from a destination). Every engine writes those names by hand, so a
# builtin added to one and forgotten in another only fails when a program runs
# on the other engine -- the WebAssembly backend seeds a missing name as a
# trapping closure, which is a run-time failure on Node and WASI alone.
#
#   * the VM registers every catalogued name (`addNative("...")`),
#   * the x86-64 lowerer seeds every catalogued name (the `{"name", rt....}`
#     table, `builtins.emplace("name"` and `builtins["name"] = ...`),
#   * the WebAssembly backend implements exactly the `Core` and `Files`
#     families (the file system arrives through the host's `oskel.fs*`
#     imports; a host without one fails at run time, not at build time),
#
# and no engine has a name the catalogue does not declare.
#
# Usage: cmake -DROOT=<repository root> -P tests/check_builtin_catalogue.cmake

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()
get_filename_component(ROOT "${ROOT}" ABSOLUTE)

set(header "${ROOT}/include/native/builtin_catalogue.h")
set(vm "${ROOT}/src/runtime/builtins.cpp")
set(aot "${ROOT}/src/frontend/native/lower.cpp")
set(wasm "${ROOT}/src/frontend/native/wasm.cpp")
foreach(f IN ITEMS "${header}" "${vm}" "${aot}" "${wasm}")
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "'${f}' does not exist")
  endif()
endforeach()

function(extract out pattern path)
  file(READ "${path}" text)
  string(REGEX MATCHALL "${pattern}" found "${text}")
  list(REMOVE_DUPLICATES found)
  string(REGEX REPLACE "${pattern}" "\\1" found "${found}")
  list(SORT found)
  set(${out} "${found}" PARENT_SCOPE)
endfunction()

# `{"len", Family::Core},`
file(READ "${header}" header_text)
string(REGEX MATCHALL "\\{\"[A-Za-z_][A-Za-z0-9_]*\", Family::[A-Za-z]+\\}" rows "${header_text}")
if(NOT rows)
  message(FATAL_ERROR "no entries found in '${header}'")
endif()
list(LENGTH rows row_count)
if(row_count LESS 90)
  message(FATAL_ERROR "only ${row_count} builtins catalogued; the table is expected to own the whole vocabulary")
endif()
set(catalogued "")
set(core "")
set(files "")
set(errno "")
foreach(row IN LISTS rows)
  string(REGEX MATCH "\"([A-Za-z_][A-Za-z0-9_]*)\"" matched "${row}")
  set(name "${CMAKE_MATCH_1}")
  list(APPEND catalogued "${name}")
  if(row MATCHES "Family::Core")
    list(APPEND core "${name}")
  elseif(row MATCHES "Family::Files")
    list(APPEND files "${name}")
  elseif(row MATCHES "Family::Errno")
    list(APPEND errno "${name}")
  endif()
endforeach()
list(SORT catalogued)
list(SORT core)
list(SORT files)
set(wasm_expected ${core} ${files})
list(SORT wasm_expected)

extract(vm_names "addNative\\(\"([A-Za-z_][A-Za-z0-9_]*)\"" "${vm}")
extract(aot_table "\\{\"([A-Za-z_][A-Za-z0-9_]*)\", rt\\." "${aot}")
extract(aot_emplace "builtins\\.emplace\\(\"([A-Za-z_][A-Za-z0-9_]*)\"" "${aot}")
extract(aot_assign "builtins\\[\"([A-Za-z_][A-Za-z0-9_]*)\"\\]" "${aot}")
set(aot_names ${aot_table} ${aot_emplace} ${aot_assign})
list(REMOVE_DUPLICATES aot_names)
list(SORT aot_names)

extract(wasm_names "name == \"([A-Za-z_][A-Za-z0-9_]*)\"" "${wasm}")
list(REMOVE_ITEM wasm_names "__oskel_alloc" "__oskel_invoke" "_start" "memory")

set(problems "")
function(compare label expected actual)
  set(missing ${${expected}})
  if(missing)
    list(REMOVE_ITEM missing ${${actual}})
  endif()
  set(extra ${${actual}})
  if(extra)
    list(REMOVE_ITEM extra ${${expected}})
  endif()
  if(missing)
    string(REPLACE ";" ", " missing "${missing}")
    set(problems "${problems}\n  ${label} is missing: ${missing}" PARENT_SCOPE)
  endif()
  if(extra)
    string(REPLACE ";" ", " extra "${extra}")
    set(problems "${problems}\n  ${label} has undeclared names: ${extra}" PARENT_SCOPE)
  endif()
endfunction()

compare("the VM" catalogued vm_names)
compare("the x86-64 backend" catalogued aot_names)
compare("the WebAssembly backend" wasm_expected wasm_names)

# The arm64 backend seeds a builtin as a closure in the globals table, one
# `plan.<x>Slot = slotFor("<name>")` per name (plus the `kMathNames` table), and
# it answers the `Core` family only: the hosted surfaces it does not have are a
# build-time message on that destination instead of a seeded stub.
set(arm64 "${ROOT}/src/frontend/native/arm64_lower.cpp")
if(NOT EXISTS "${arm64}")
  message(FATAL_ERROR "'${arm64}' does not exist")
endif()
extract(arm64_slots "plan\\.[A-Za-z]+Slot = slotFor\\(\"([A-Za-z_$][A-Za-z0-9_$]*)\"\\)" "${arm64}")
file(READ "${arm64}" arm64_text)
string(REGEX MATCH "kMathNames\\[\\] = \\{[^}]*\\}" math_block "${arm64_text}")
if(NOT math_block)
  message(FATAL_ERROR "no kMathNames table found in '${arm64}'")
endif()
string(REGEX MATCHALL "\"([a-z]+)\"" arm64_math "${math_block}")
string(REGEX REPLACE "\"([a-z]+)\"" "\\1" arm64_math "${arm64_math}")
set(arm64_names ${arm64_slots} ${arm64_math})
list(REMOVE_DUPLICATES arm64_names)
set(arm64_declared "")
foreach(name IN LISTS arm64_names)
  if(NOT name MATCHES "^\\$")
    list(APPEND arm64_declared "${name}")
  endif()
endforeach()
list(SORT arm64_declared)

# A name listed here is a builtin the destination is expected to answer and does
# not, so the list is a hole and not a licence: a stale entry -- one the backend
# started binding -- is an error below. It is empty now that `random`/`seed`
# landed (BACKLOG section 6 item 75), and a regression that drops one fails here
# by name instead of at run time on an Apple Silicon host.
set(arm64_pending "")
set(arm64_expected ${core} ${errno})
if(arm64_pending)
  list(REMOVE_ITEM arm64_expected ${arm64_pending})
endif()
compare("the arm64 backend" arm64_expected arm64_declared)

set(stale "")
foreach(name IN LISTS arm64_pending)
  list(FIND arm64_declared "${name}" found)
  if(NOT found EQUAL -1)
    list(APPEND stale "${name}")
  endif()
endforeach()
if(stale)
  string(REPLACE ";" ", " stale "${stale}")
  set(problems "${problems}\n  the arm64 backend implements ${stale}; the exception list must shrink" )
endif()

if(problems)
  message(FATAL_ERROR "the builtin catalogue and the engines disagree:${problems}")
endif()

list(LENGTH catalogued catalogued_count)
list(LENGTH core core_count)
list(LENGTH files files_count)
list(LENGTH wasm_names wasm_count)
message(STATUS
  "${catalogued_count} builtins catalogued (${core_count} core, ${files_count} files); "
  "the VM and the x86-64 backend implement all of them, the WebAssembly backend "
  "implements the ${wasm_count} core and file ones, and the arm64 backend the "
  "core and errno ones")
