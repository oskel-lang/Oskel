# Fails when a bound method exists in one engine and not the others.
#
# The method vocabulary lives in `include/native/methods.h`. The backends that
# emit a body cannot share code, but they must agree on the *set* of names:
#   * the WebAssembly table (`kMethodEntries` in `src/frontend/native/wasm.cpp`)
#     is pinned at compile time by a `static_assert` in that file;
#   * the x86-64 display tables are generated from the vocabulary, so they
#     cannot drift;
#   * the VM's four binders are hand-written `if (name == "...")` chains, and
#     nothing in C++ can see them. This check reads them and compares the sets,
#     which is how a method added to the vocabulary without a VM binder (or the
#     other way round) is caught;
#   * the x86-64 bound-method binder lists are hand-written too -- the table
#     `oskel_member_get` hands a selector to. A name missing there still binds a
#     closure (the last entry is the fallthrough), so the value path answered
#     another method's body: `repr("12".parseIntAt)` read
#     `<native fn string.parseDoubleAt>` and the call trapped in the unused-method
#     stub, in both engines.
#
# A name may belong to several owners (`contains`, `indexOf`, `clear`, `clone`,
# `reversed`), so the comparison is per owner, not per name.
#
# Usage: cmake -DROOT=<repository root> -P tests/check_method_parity.cmake

# The comparison below asks `if(<name> IN_LIST <list>)`, and a `-P` script sets
# no policy defaults: without CMP0057 the keyword is not an operator and a
# mismatch reported "Unknown arguments specified" instead of the difference.
cmake_policy(SET CMP0057 NEW)

if(NOT DEFINED ROOT)
  get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(vocabulary "${ROOT}/include/native/methods.h")
set(vm_source "${ROOT}/src/runtime/builtins.cpp")
foreach(f IN ITEMS "${vocabulary}" "${vm_source}")
  if(NOT EXISTS "${f}")
    message(FATAL_ERROR "'${f}' does not exist")
  endif()
endforeach()

# --- the vocabulary --------------------------------------------------------
file(READ "${vocabulary}" vocab_text)
string(REGEX MATCHALL "\\{\"[A-Za-z]+\", Owner::(Array|Map|String|Range)," vocab_matches "${vocab_text}")
if(NOT vocab_matches)
  message(FATAL_ERROR "no method entries found in '${vocabulary}'")
endif()

set(vocab_array "")
set(vocab_map "")
set(vocab_string "")
set(vocab_range "")
foreach(m IN LISTS vocab_matches)
  string(REGEX REPLACE "\\{\"([A-Za-z]+)\", Owner::([A-Za-z]+),.*" "\\1;\\2" pair "${m}")
  list(GET pair 0 name)
  list(GET pair 1 owner)
  if(owner STREQUAL "Array")
    list(APPEND vocab_array "${name}")
  elseif(owner STREQUAL "Map")
    list(APPEND vocab_map "${name}")
  elseif(owner STREQUAL "String")
    list(APPEND vocab_string "${name}")
  elseif(owner STREQUAL "Range")
    list(APPEND vocab_range "${name}")
  else()
    message(FATAL_ERROR "unknown owner '${owner}' in '${vocabulary}'")
  endif()
endforeach()
foreach(list IN ITEMS vocab_array vocab_map vocab_string vocab_range)
  list(REMOVE_DUPLICATES ${list})
  list(SORT ${list})
endforeach()

# --- the VM's binders ------------------------------------------------------
# Each binder is `bool bindX(...)`; its body is every `name == "..."` up to the
# next top-level `bool `.
file(READ "${vm_source}" vm_text)
set(binder_names "")
foreach(binder IN ITEMS bindArray bindString bindMap bindRange)
  string(FIND "${vm_text}" "bool ${binder}(" start)
  if(start EQUAL -1)
    message(FATAL_ERROR "'${binder}' not found in '${vm_source}'")
  endif()
  string(SUBSTRING "${vm_text}" ${start} -1 rest)
  string(FIND "${rest}" "\nbool " next_start)
  if(NOT next_start EQUAL -1)
    string(SUBSTRING "${rest}" 0 ${next_start} body)
  else()
    set(body "${rest}")
  endif()
  string(REGEX MATCHALL "name == \"([A-Za-z]+)\"" body_matches "${body}")
  if(NOT body_matches)
    message(FATAL_ERROR "'${binder}' compares no method name")
  endif()
  set(names "")
  foreach(m IN LISTS body_matches)
    string(REGEX REPLACE "name == \"([A-Za-z]+)\"" "\\1" name "${m}")
    list(APPEND names "${name}")
  endforeach()
  list(REMOVE_DUPLICATES names)
  list(SORT names)
  set(binder_names "${names}")
  if(binder STREQUAL "bindArray")
    set(vm_array "${binder_names}")
  elseif(binder STREQUAL "bindString")
    set(vm_string "${binder_names}")
  elseif(binder STREQUAL "bindMap")
    set(vm_map "${binder_names}")
  elseif(binder STREQUAL "bindRange")
    set(vm_range "${binder_names}")
  endif()
endforeach()

set(problems "")
foreach(owner IN ITEMS array map string range)
  if(NOT "${vocab_${owner}}" STREQUAL "${vm_${owner}}")
    set(missing "")
    foreach(name IN LISTS vocab_${owner})
      if(NOT name IN_LIST vm_${owner})
        list(APPEND missing "${name}")
      endif()
    endforeach()
    set(extra "")
    foreach(name IN LISTS vm_${owner})
      if(NOT name IN_LIST vocab_${owner})
        list(APPEND extra "${name}")
      endif()
    endforeach()
    string(REPLACE ";" ", " missing "${missing}")
    string(REPLACE ";" ", " extra "${extra}")
    list(APPEND problems
      "${owner}: in native/methods.h but not bound by the VM: [${missing}]; bound by the VM but not in native/methods.h: [${extra}]")
  endif()
endforeach()

# --- the x86-64 binder lists -----------------------------------------------
# Every bound method reaches its body through `emitBindArrayMethod`, whose
# `methods` argument is a literal `{methodLabel("name", ...), ...}` list in
# selector order. The list is hand-written per family, so it can lose a name the
# vocabulary has -- and because the last entry is the selector fallthrough, a
# missing name does not fail loudly: it answers the *last* method's body.
set(aot_source "${ROOT}/src/frontend/native/runtime.cpp")
if(NOT EXISTS "${aot_source}")
  message(FATAL_ERROR "'${aot_source}' does not exist")
endif()
file(READ "${aot_source}" aot_text)
foreach(owner IN ITEMS array map string range)
  # The table is the second argument of `emitBindArrayMethod`, so the label
  # followed by a comma names the call site and not the `env.bind*` gate.
  set(found FALSE)
  set(names "")
  # `array` -> `Array`, so the label is the `handles.bindXMethod` the call names.
  string(SUBSTRING "${owner}" 0 1 first)
  string(TOUPPER "${first}" first)
  string(LENGTH "${owner}" owner_len)
  math(EXPR tail_len "${owner_len} - 1")
  string(SUBSTRING "${owner}" 1 ${tail_len} tail)
  string(FIND "${aot_text}" "handles.bind${first}${tail}Method," site)
  if(NOT site EQUAL -1)
    string(LENGTH "${aot_text}" total)
    math(EXPR rest "${total} - ${site}")
    string(SUBSTRING "${aot_text}" ${site} ${rest} chunk)
    # The table is the braced list right after the label; no entry nests a brace.
    string(FIND "${chunk}" "{" open)
    if(NOT open EQUAL -1)
      math(EXPR rest "${rest} - ${open}")
      string(SUBSTRING "${chunk}" ${open} ${rest} braced)
      string(FIND "${braced}" "}" close)
      if(NOT close EQUAL -1)
        string(SUBSTRING "${braced}" 0 ${close} call)
        string(REGEX MATCHALL "methodLabel[(]\"[A-Za-z]+\"" matches "${call}")
        if(matches)
          set(found TRUE)
          foreach(m IN LISTS matches)
            string(REGEX REPLACE "methodLabel[(]\"([A-Za-z]+)\"" "\\1" name "${m}")
            list(APPEND names "${name}")
          endforeach()
        endif()
      endif()
    endif()
  endif()
  if(NOT found)
    message(FATAL_ERROR "no bound-method table for '${owner}' in '${aot_source}'")
  endif()
  list(REMOVE_DUPLICATES names)
  list(SORT names)
  if(NOT "${vocab_${owner}}" STREQUAL "${names}")
    set(missing "")
    foreach(name IN LISTS vocab_${owner})
      if(NOT name IN_LIST names)
        list(APPEND missing "${name}")
      endif()
    endforeach()
    set(extra "")
    foreach(name IN LISTS names)
      if(NOT name IN_LIST vocab_${owner})
        list(APPEND extra "${name}")
      endif()
    endforeach()
    string(REPLACE ";" ", " missing "${missing}")
    string(REPLACE ";" ", " extra "${extra}")
    list(APPEND problems
      "x86-64 ${owner} binder: in native/methods.h but not bound: [${missing}]; bound but not in native/methods.h: [${extra}]")
  endif()
endforeach()

# --- the arm64 chains ------------------------------------------------------
# The arm64 lowering answers a member call from four consecutive arms of one
# fused dispatch, each a hand-written `if (name == "...")` chain entered from
# the tag comparison above it. A name in the wrong arm is *not* refused: the
# arm runs that family's body on the other receiver's payload, so a `split`
# copy that strayed into the array chain answered an array with wild memory
# instead of the VM's `type 'array' has no member 'split'`. Nothing in C++
# compares the arms with the vocabulary, which is why this reads them.
set(arm64_source "${ROOT}/src/frontend/native/arm64_lower.cpp")
if(NOT EXISTS "${arm64_source}")
  message(FATAL_ERROR "'${arm64_source}' does not exist")
endif()
file(READ "${arm64_source}" arm64_text)

# `length` and `byteLength` are *members*, not methods: the receiver answers
# the value and the call then fails, which is why they sit inside a chain.
set(member_values length byteLength message code)

# The fused dispatch's own label bounds the arm that answers a name before the
# tag dispatch: `clone` tests the receiver itself, above every chain.
string(FIND "${arm64_text}" "Encoder::Label genericCall = e.newLabel();" dispatch)
string(FIND "${arm64_text}" "e.bind(rangeReceiver);" first_chain)
if(dispatch EQUAL -1 OR first_chain EQUAL -1 OR NOT dispatch LESS first_chain)
  message(FATAL_ERROR "the arm64 chains are not below the fused dispatch")
endif()
math(EXPR preamble_len "${first_chain} - ${dispatch}")
string(SUBSTRING "${arm64_text}" ${dispatch} ${preamble_len} preamble_text)
string(REGEX MATCHALL "name == \"([A-Za-z]+)\"" preamble_matches "${preamble_text}")
set(preamble_names "")
foreach(m IN LISTS preamble_matches)
  string(REGEX REPLACE "name == \"([A-Za-z]+)\"" "\\1" name "${m}")
  list(APPEND preamble_names "${name}")
endforeach()

foreach(owner IN ITEMS range map string array)
  string(FIND "${arm64_text}" "e.bind(${owner}Receiver);" start)
  if(start EQUAL -1)
    message(FATAL_ERROR "no arm64 '${owner}' chain in '${arm64_source}'")
  endif()
  # The arm ends where the next one is bound; the array arm, last, ends at the
  # refusal its tail branches to.
  set(stop -1)
  foreach(other IN ITEMS range map string array)
    if(NOT other STREQUAL owner)
      string(FIND "${arm64_text}" "e.bind(${other}Receiver);" other_start)
      if(NOT other_start EQUAL -1 AND other_start GREATER start)
        if(stop EQUAL -1 OR other_start LESS stop)
          set(stop "${other_start}")
        endif()
      endif()
    endif()
  endforeach()
  # The last arm ends at the refusal its tail branches to -- the first one
  # below it, since an earlier family may end at the same label.
  string(LENGTH "${arm64_text}" arm64_len)
  math(EXPR tail_len "${arm64_len} - ${start}")
  string(SUBSTRING "${arm64_text}" ${start} ${tail_len} tail)
  string(FIND "${tail}" "e.bind(unsupported);" refusal_rel)
  if(NOT refusal_rel EQUAL -1)
    math(EXPR refusal_start "${start} + ${refusal_rel}")
    if(stop EQUAL -1 OR refusal_start LESS stop)
      set(stop "${refusal_start}")
    endif()
  endif()
  if(stop EQUAL -1)
    message(FATAL_ERROR "the arm64 '${owner}' chain has no end")
  endif()
  math(EXPR body_len "${stop} - ${start}")
  string(SUBSTRING "${arm64_text}" ${start} ${body_len} body)
  # An arm that has been extracted into its own emitter (`emitRangeMethodArm`)
  # keeps its names there, because the fused site now calls the function. The
  # check follows the code instead of pinning a shape: the function's own body
  # is read too when it exists.
  string(TOUPPER "${owner}" owner_upper)
  string(SUBSTRING "${owner}" 0 1 owner_head)
  string(SUBSTRING "${owner}" 1 -1 owner_tail)
  string(TOUPPER "${owner_head}" owner_head_upper)
  set(arm_fn "void emit${owner_head_upper}${owner_tail}MethodArm(")
  string(FIND "${arm64_text}" "${arm_fn}" arm_start)
  if(NOT arm_start EQUAL -1)
    string(LENGTH "${arm64_text}" arm64_total)
    math(EXPR arm_rest_len "${arm64_total} - ${arm_start}")
    string(SUBSTRING "${arm64_text}" ${arm_start} ${arm_rest_len} arm_rest)
    string(FIND "${arm_rest}" "\n}\n" arm_rel)
    if(arm_rel EQUAL -1)
      message(FATAL_ERROR "the arm64 '${owner}' emitter has no end")
    endif()
    string(SUBSTRING "${arm_rest}" 0 ${arm_rel} arm_body)
    string(APPEND body "${arm_body}")
  endif()
  string(REGEX MATCHALL "name == \"([A-Za-z]+)\"" body_matches "${body}")
  set(names "")
  foreach(m IN LISTS body_matches)
    string(REGEX REPLACE "name == \"([A-Za-z]+)\"" "\\1" name "${m}")
    list(APPEND names "${name}")
  endforeach()
  if(owner STREQUAL "map")
    # A name answered before the dispatch belongs to this arm.
    foreach(name IN LISTS preamble_names)
      list(APPEND names "${name}")
    endforeach()
  endif()
  foreach(name IN LISTS member_values)
    list(REMOVE_ITEM names "${name}")
  endforeach()
  list(REMOVE_DUPLICATES names)
  list(SORT names)
  if(NOT "${vocab_${owner}}" STREQUAL "${names}")
    set(missing "")
    foreach(name IN LISTS vocab_${owner})
      if(NOT name IN_LIST names)
        list(APPEND missing "${name}")
      endif()
    endforeach()
    set(extra "")
    foreach(name IN LISTS names)
      if(NOT name IN_LIST vocab_${owner})
        list(APPEND extra "${name}")
      endif()
    endforeach()
    string(REPLACE ";" ", " missing "${missing}")
    string(REPLACE ";" ", " extra "${extra}")
    list(APPEND problems
      "arm64 ${owner} chain: in native/methods.h but not answered: [${missing}]; answered but not in native/methods.h: [${extra}]")
  endif()
endforeach()

if(problems)
  string(REPLACE ";" "\n  " problems "${problems}")
  message(FATAL_ERROR
    "the method vocabulary and the engine binders disagree:\n  ${problems}")
endif()

message(STATUS "method vocabulary, VM binders, x86-64 binder tables and arm64 chains agree")
