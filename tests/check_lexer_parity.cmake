# The differential gate of the self-hosted lexer (docs/selfhost.md).
#
# `oskelc --dump-tokens` is the C++ lexer's canonical text form and
# `compiler/src/oskelc/main.oskl --dump-tokens` is the self-hosted one. The two
# dumps must be byte-identical over the whole corpus -- tokens, literal
# payloads, string parts, doc comments and the error record of a file that does
# not lex -- and the two processes must exit with the same status.
#
# The corpus is every `.oskl` file the project keeps, the self-hosted sources
# included, split round-robin into `SHARDS` slices so CTest can run them in
# parallel; one process per slice, because a single command line cannot name the
# whole corpus on Windows.
#
# Interface, all from CMakeLists.txt:
#   OSKEL_EXE      the engine (runs the self-hosted program on the VM)
#   OSKELC_EXE     the C++ compiler (writes the reference dump)
#   OSKEL_SOURCE   the repository root, for the corpus and the module root
#   OSKEL_MAIN     the self-hosted entry point, relative to the repository root
#   WORK_DIR       where the two dumps are written
#   SHARD          this slice, 1-based
#   SHARDS         how many slices there are

foreach(required OSKEL_EXE OSKELC_EXE OSKEL_SOURCE OSKEL_MAIN WORK_DIR SHARD SHARDS)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "check_lexer_parity: ${required} is not set")
  endif()
endforeach()

set(module_root "${OSKEL_SOURCE}/compiler/src")
set(entry "${OSKEL_SOURCE}/${OSKEL_MAIN}")
if(NOT EXISTS "${entry}")
  message(FATAL_ERROR "check_lexer_parity: the self-hosted entry point is missing: ${entry}")
endif()

# Every `.oskl` file the project keeps. A new directory of sources belongs here
# in the same change, or the corpus silently stops covering it.
set(corpus)
foreach(root std tests examples tools benchmarks hosts bindings compiler)
  file(GLOB_RECURSE found "${OSKEL_SOURCE}/${root}/*.oskl")
  list(APPEND corpus ${found})
endforeach()
list(SORT corpus)
list(LENGTH corpus corpus_size)
if(corpus_size LESS 1000)
  message(FATAL_ERROR "check_lexer_parity: the corpus matched only ${corpus_size} files")
endif()

# Round-robin, so a shard's cost tracks the corpus instead of a directory.
math(EXPR last_shard "${SHARDS} - 1")
set(files)
set(index 0)
foreach(file IN LISTS corpus)
  math(EXPR bucket "${index} % ${SHARDS}")
  if(bucket EQUAL last_shard)
    list(APPEND files "${file}")
  endif()
  math(EXPR index "${index} + 1")
endforeach()
list(LENGTH files slice_size)
if(slice_size EQUAL 0)
  message(FATAL_ERROR "check_lexer_parity: shard ${SHARD}/${SHARDS} is empty")
endif()

string(TIMESTAMP started "%H:%M:%S")
file(MAKE_DIRECTORY "${WORK_DIR}")
set(reference_dump "${WORK_DIR}/lexer-parity-cxx-${SHARD}.txt")
set(selfhosted_dump "${WORK_DIR}/lexer-parity-osk-${SHARD}.txt")
file(REMOVE "${reference_dump}" "${selfhosted_dump}")

execute_process(
  COMMAND "${OSKELC_EXE}" --dump-tokens ${files} -o "${reference_dump}"
  RESULT_VARIABLE reference_status
  OUTPUT_VARIABLE reference_output
  ERROR_VARIABLE reference_error)
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "OSKEL_MODULE_ROOT=${module_root}"
          "${OSKEL_EXE}" "${entry}" --dump-tokens ${files} -o "${selfhosted_dump}"
  RESULT_VARIABLE selfhosted_status
  OUTPUT_VARIABLE selfhosted_output
  ERROR_VARIABLE selfhosted_error)

if(NOT reference_status EQUAL selfhosted_status)
  message(FATAL_ERROR
    "check_lexer_parity: the exit statuses differ (C++ ${reference_status}, "
    "self-hosted ${selfhosted_status})\n"
    "C++ stderr:\n${reference_error}\nself-hosted stderr:\n${selfhosted_error}")
endif()
if(NOT EXISTS "${reference_dump}" OR NOT EXISTS "${selfhosted_dump}")
  message(FATAL_ERROR
    "check_lexer_parity: a run wrote no dump (C++ '${reference_dump}', "
    "self-hosted '${selfhosted_dump}')\n"
    "C++ stderr:\n${reference_error}\nself-hosted stderr:\n${selfhosted_error}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${reference_dump}" "${selfhosted_dump}"
  RESULT_VARIABLE differ)
if(NOT differ EQUAL 0)
  # Name the file the first difference belongs to: the header line the dump
  # wrote before it.
  file(STRINGS "${reference_dump}" reference_lines)
  file(STRINGS "${selfhosted_dump}" selfhosted_lines)
  list(LENGTH reference_lines reference_count)
  list(LENGTH selfhosted_lines selfhosted_count)
  set(common ${reference_lines})
  if(selfhosted_count LESS reference_count)
    set(common ${selfhosted_lines})
  endif()
  set(at 0)
  set(culprit "unknown")
  # A `foreach` restores its loop variable afterwards, so the differing entries
  # are copied out by hand instead of read from `expected`/`actual` below.
  set(expected "")
  set(actual "")
  foreach(line IN LISTS common)
    list(GET selfhosted_lines ${at} selfhosted_line)
    if(NOT line STREQUAL selfhosted_line)
      set(expected "${line}")
      set(actual "${selfhosted_line}")
      break()
    endif()
    if(line MATCHES "^<<< FILE: ")
      string(SUBSTRING "${line}" 9 -1 culprit)
    endif()
    math(EXPR at "${at} + 1")
  endforeach()
  list(LENGTH common common_count)
  if(at GREATER_EQUAL common_count)
    if(at LESS reference_count)
      list(GET reference_lines ${at} expected)
    endif()
    set(actual "<end of file>")
  endif()
  message(FATAL_ERROR
    "check_lexer_parity: the token dumps differ (shard ${SHARD}/${SHARDS})\n"
    "file:     ${culprit}\n"
    "line:     ${at}\n"
    "C++:      ${expected}\n"
    "Oskel:    ${actual}")
endif()

message(STATUS
  "self-hosted lexer parity: shard ${SHARD}/${SHARDS}, ${slice_size} files, "
  "started ${started}")
