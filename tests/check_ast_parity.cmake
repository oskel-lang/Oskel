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
if(file_count LESS 652)
  message(FATAL_ERROR
    "check_ast_parity: the list holds only ${file_count} files; it grows with the grammar "
    "and never shrinks")
endif()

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
      "check_ast_parity: the reference exited ${reference_status}\n${reference_errors}")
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
      "check_ast_parity: the self-hosted parser exited ${selfhost_status}\n${selfhost_errors}")
  endif()
  if(NOT reference_status EQUAL selfhost_status)
    message(FATAL_ERROR
      "check_ast_parity: the exit status disagrees on the chunk starting at "
      "${one} (${reference_status} against ${selfhost_status})")
  endif()

  file(READ "${WORK_DIR}/reference.chunk" reference_text)
  file(APPEND "${WORK_DIR}/reference.dump" "${reference_text}")
  file(READ "${WORK_DIR}/selfhost.chunk" selfhost_text)
  file(APPEND "${WORK_DIR}/selfhost.dump" "${selfhost_text}")
  file(REMOVE "${WORK_DIR}/reference.chunk" "${WORK_DIR}/selfhost.chunk")

  math(EXPR index "${last} + 1")
endwhile()

# The chunks were appended to one dump each, so this is the comparison the
# chunk loop's per-chunk status check does not make: the two dumps are the whole
# corpus, byte for byte.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files
    "${WORK_DIR}/reference.dump" "${WORK_DIR}/selfhost.dump"
  RESULT_VARIABLE differ)
if(NOT differ EQUAL 0)
  # Name the file and the line, the way the lexer's check does: a bare
  # "different" over 652 files is not a diagnostic.
  file(STRINGS "${WORK_DIR}/reference.dump" reference_lines)
  file(STRINGS "${WORK_DIR}/selfhost.dump" selfhost_lines)
  list(LENGTH reference_lines reference_count)
  list(LENGTH selfhost_lines selfhost_count)
  set(culprit "<the first file>")
  set(at 0)
  set(expected "<end of file>")
  set(actual "<end of file>")
  foreach(line IN LISTS reference_lines)
    list(GET selfhost_lines ${at} selfhost_line)
    if(line MATCHES "^<<< FILE: ")
      string(SUBSTRING "${line}" 9 -1 culprit)
    endif()
    if(NOT line STREQUAL selfhost_line)
      set(expected "${line}")
      set(actual "${selfhost_line}")
      break()
    endif()
    math(EXPR at "${at} + 1")
    if(at GREATER_EQUAL selfhost_count)
      break()
    endif()
  endforeach()
  if(at GREATER_EQUAL reference_count)
    set(expected "<end of file>")
  elseif(at LESS reference_count)
    list(GET reference_lines ${at} expected)
  endif()
  message(FATAL_ERROR
    "check_ast_parity: the AST dumps differ\n"
    "file:     ${culprit}\n"
    "line:     ${at}\n"
    "C++:      ${expected}\n"
    "Oskel:    ${actual}")
endif()

message(STATUS "check_ast_parity: ${file_count} files identical")
