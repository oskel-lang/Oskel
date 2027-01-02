# The differential gate of the self-hosted parser (docs/selfhost.md).
#
# `oskelc --dump-ast` is the C++ parser's canonical text form and
# `compiler/src/oskelc/main.oskl --dump-ast` is the self-hosted one. The two
# dumps must be byte-identical, exit status included, over every file the port
# claims to parse.
#
# The list is `compiler/tests/ast_corpus.txt` and it grows with the grammar: the
# slice ported today (expression statements -- literals, names, the prefix
# operators, the binary chain, the ternary, calls, member access, indexing and
# grouping) matches these files, and a file the parser cannot parse yet is not
# on it. A file on the list that stops matching fails here, which is the whole
# point: a curated list that is *verified* is a claim, and a file list the
# harness derived itself would be a tautology.
#
# Interface, all from CMakeLists.txt:
#   OSKEL_EXE      the engine (runs the self-hosted program on the VM)
#   OSKELC_EXE     the C++ compiler (writes the reference dump)
#   OSKEL_SOURCE   the repository root, for the corpus and the module root
#   OSKEL_MAIN     the self-hosted entry point, relative to the repository root
#   WORK_DIR       where the two dumps are written

foreach(required OSKEL_EXE OSKELC_EXE OSKEL_SOURCE OSKEL_MAIN WORK_DIR)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "check_ast_parity: ${required} is not set")
  endif()
endforeach()

set(entry "${OSKEL_SOURCE}/${OSKEL_MAIN}")
if(NOT EXISTS "${entry}")
  message(FATAL_ERROR "check_ast_parity: the self-hosted entry point is missing: ${entry}")
endif()

file(STRINGS "${OSKEL_SOURCE}/compiler/tests/ast_corpus.txt" listed)
set(files)
foreach(relative IN LISTS listed)
  string(STRIP "${relative}" relative)
  if(relative STREQUAL "")
    continue()
  endif()
  # The list carries a header comment; it is prose, not a file name.
  if(relative MATCHES "^#")
    continue()
  endif()
  if(NOT EXISTS "${OSKEL_SOURCE}/${relative}")
    message(FATAL_ERROR "check_ast_parity: '${relative}' is on the list and does not exist")
  endif()
  list(APPEND files "${OSKEL_SOURCE}/${relative}")
endforeach()
list(LENGTH files file_count)
if(file_count LESS 928)
  message(FATAL_ERROR
    "check_ast_parity: the list holds only ${file_count} files; it grows with the grammar "
    "and never shrinks")
endif()

# A dump of one chunk is a megabyte and the whole list is nineteen, so a
# divergence is reported as the first four thousand characters of the diff: the
# run that produced it already names where to look.
function(oskel_parity_report first_file second_file where)
  execute_process(
    COMMAND diff -u "${first_file}" "${second_file}"
    OUTPUT_VARIABLE difference
    ERROR_QUIET)
  if(difference STREQUAL "")
    set(difference "(the two files differ; run the two dump commands by hand)")
  endif()
  string(LENGTH "${difference}" length)
  if(length GREATER 4000)
    string(SUBSTRING "${difference}" 0 4000 difference)
    string(APPEND difference "\n... (truncated)")
  endif()
  message(FATAL_ERROR "check_ast_parity: the dumps differ on ${where}:\n${difference}")
endfunction()

file(MAKE_DIRECTORY "${WORK_DIR}/${OSKEL_MAIN}")

# Windows caps a command line at 32 767 characters, and 652 absolute paths are
# more than that, so the corpus travels in chunks: each chunk writes its dump to
# a scratch file that is appended to the one the comparison reads. The dump
# carries a `<<< FILE:` header per file and nothing around them, so the
# concatenation is byte-identical to one run over the whole list. The exit
# statuses are compared per chunk, which is stricter than comparing the two
# whole runs.
set(chunk_size 64)
file(REMOVE "${WORK_DIR}/reference.dump" "${WORK_DIR}/selfhost.dump")
set(index 0)
set(batches 0)
while(index LESS file_count)
  math(EXPR last "${index} + ${chunk_size} - 1")
  if(last GREATER_EQUAL file_count)
    math(EXPR last "${file_count} - 1")
  endif()
  set(chunk)
  foreach(position RANGE ${index} ${last})
    list(GET files ${position} one)
    list(APPEND chunk "${one}")
  endforeach()

  execute_process(
    COMMAND "${OSKELC_EXE}" --dump-ast ${chunk}
    OUTPUT_FILE "${WORK_DIR}/reference.chunk"
    ERROR_VARIABLE reference_errors
    RESULT_VARIABLE reference_status)
  if(NOT reference_status EQUAL 0 AND NOT reference_status EQUAL 65)
    message(FATAL_ERROR
      "check_ast_parity: the reference exited ${reference_status} on the chunk "
      "starting at ${one}\n${reference_errors}")
  endif()

  execute_process(
    COMMAND ${CMAKE_COMMAND} -E env
      "OSKEL_MODULE_ROOT=${OSKEL_SOURCE}/compiler/src"
      "${OSKEL_EXE}" "${entry}" --dump-ast ${chunk}
    OUTPUT_FILE "${WORK_DIR}/selfhost.chunk"
    ERROR_VARIABLE selfhost_errors
    RESULT_VARIABLE selfhost_status)
  if(NOT selfhost_status EQUAL 0 AND NOT selfhost_status EQUAL 65)
    message(FATAL_ERROR
      "check_ast_parity: the self-hosted parser exited ${selfhost_status} on the "
      "chunk starting at ${one}\n${selfhost_errors}")
  endif()
  if(NOT reference_status EQUAL selfhost_status)
    message(FATAL_ERROR
      "check_ast_parity: the exit status disagrees on the chunk starting at "
      "${one} (${reference_status} against ${selfhost_status})")
  endif()

  # Compare the chunk as it is produced: the whole-list comparison at the end is
  # what decides, but a divergence is reported here with the file it starts at
  # instead of as one nineteen-megabyte diff.
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E compare_files
      "${WORK_DIR}/reference.chunk" "${WORK_DIR}/selfhost.chunk"
    RESULT_VARIABLE chunk_status)
  if(NOT chunk_status EQUAL 0)
    oskel_parity_report(
      "${WORK_DIR}/reference.chunk" "${WORK_DIR}/selfhost.chunk"
      "the chunk starting at ${one}")
  endif()

  file(READ "${WORK_DIR}/reference.chunk" reference_text)
  file(APPEND "${WORK_DIR}/reference.dump" "${reference_text}")
  file(READ "${WORK_DIR}/selfhost.chunk" selfhost_text)
  file(APPEND "${WORK_DIR}/selfhost.dump" "${selfhost_text}")
  file(REMOVE "${WORK_DIR}/reference.chunk" "${WORK_DIR}/selfhost.chunk")

  math(EXPR index "${last} + 1")
  math(EXPR batches "${batches} + 1")
endwhile()

execute_process(
  COMMAND ${CMAKE_COMMAND} -E compare_files
    "${WORK_DIR}/reference.dump" "${WORK_DIR}/selfhost.dump"
  RESULT_VARIABLE compare_status)
if(NOT compare_status EQUAL 0)
  oskel_parity_report(
    "${WORK_DIR}/reference.dump" "${WORK_DIR}/selfhost.dump" "the whole list")
endif()

message(STATUS "check_ast_parity: ${file_count} files identical in ${batches} chunks")
