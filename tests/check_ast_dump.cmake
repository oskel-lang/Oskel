# The C++ side of the parser seam (docs/selfhost.md, PHASE 17.3).
#
# `oskelc --dump-ast` is the reference the self-hosted parser will be compared
# against, so the reference itself has to be total, deterministic and honest
# before a second implementation exists:
#
#   * every `.oskl` file the project keeps dumps, and a file that does not
#     parse writes one `<<< ERROR:` record and makes the process exit 65 -- the
#     status the C++ compile reports for the same file;
#   * a block never carries a hole. A null statement in a block is a parser
#     defect that the compiler skips silently, and a hole the dump dropped
#     would let a port reproduce a shorter list and still match;
#   * two runs of the same file are byte-identical, because "the output moved"
#     must never be a reason a diff cannot be read.
#
# The corpus is the lexer gate's: every `.oskl` file under `std`, `tests`,
# `examples`, `tools`, `benchmarks`, `hosts`, `bindings` and `compiler`.
# Interface: OSKELC_EXE, OSKEL_SOURCE, WORK_DIR.

foreach(required OSKELC_EXE OSKEL_SOURCE WORK_DIR)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "check_ast_dump: ${required} is not set")
  endif()
endforeach()

set(corpus)
foreach(root std tests examples tools benchmarks hosts bindings compiler)
  file(GLOB_RECURSE found "${OSKEL_SOURCE}/${root}/*.oskl")
  list(APPEND corpus ${found})
endforeach()
list(SORT corpus)
list(LENGTH corpus corpus_size)
if(corpus_size LESS 1000)
  message(FATAL_ERROR "check_ast_dump: the corpus matched only ${corpus_size} files")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

# The whole corpus at once overflows the Windows command line (`CreateProcess`
# caps it at 32 KiB), so it is dumped in batches and the pieces are joined. The
# status is the batch's own: any 65 makes the whole run 65, and any other
# failure is reported with the range of files that reached it.
set(batch_size 128)
set(corpus_offset 0)
set(dump_status 0)
set(dump_errors "")
set(batch_files)
while(corpus_offset LESS corpus_size)
  math(EXPR batch_count "${corpus_size} - ${corpus_offset}")
  if(batch_count GREATER batch_size)
    set(batch_count ${batch_size})
  endif()
  list(SUBLIST corpus ${corpus_offset} ${batch_count} batch)
  math(EXPR batch_index "${corpus_offset} / ${batch_size}")
  set(batch_file "${WORK_DIR}/corpus-${batch_index}.dump")
  execute_process(
    COMMAND "${OSKELC_EXE}" --dump-ast ${batch}
    OUTPUT_FILE "${batch_file}"
    ERROR_VARIABLE batch_errors
    RESULT_VARIABLE batch_status)
  if(batch_status EQUAL 65)
    set(dump_status 65)
  elseif(NOT batch_status EQUAL 0)
    math(EXPR batch_last "${corpus_offset} + ${batch_count} - 1")
    message(FATAL_ERROR
      "check_ast_dump: --dump-ast exited ${batch_status} at files "
      "${corpus_offset}..${batch_last}\n${batch_errors}")
  endif()
  string(APPEND dump_errors "${batch_errors}")
  list(APPEND batch_files "${batch_file}")
  math(EXPR corpus_offset "${corpus_offset} + ${batch_count}")
endwhile()
file(REMOVE "${WORK_DIR}/corpus.dump")
foreach(batch_file IN LISTS batch_files)
  file(READ "${batch_file}" batch_dump)
  file(APPEND "${WORK_DIR}/corpus.dump" "${batch_dump}")
  file(REMOVE "${batch_file}")
endforeach()

file(READ "${WORK_DIR}/corpus.dump" dump)
string(LENGTH "${dump}" dump_size)
if(dump_size LESS 1000000)
  message(FATAL_ERROR "check_ast_dump: the dump is only ${dump_size} bytes")
endif()

# A hole. `\tNull` also matches a type named `NonNull...`, so the check is a
# whole trailing field.
string(REGEX MATCHALL "\n[^\n]*[ \t]Null\n" holes "${dump}\n")
list(LENGTH holes hole_count)
if(hole_count GREATER 0)
  list(GET holes 0 first_hole)
  message(FATAL_ERROR
    "check_ast_dump: ${hole_count} hole(s) in the corpus, the first is:${first_hole}\n"
    "A block holds a null statement: the parser left one behind.")
endif()

# Every file record reaches a node or an error, never an empty list.
string(REGEX MATCHALL "<<< FILE: [^\n]*\n<<< FILE:" empty "${dump}")
list(LENGTH empty empty_count)
if(empty_count GREATER 0)
  list(GET empty 0 first_empty)
  message(FATAL_ERROR "check_ast_dump: a file dumped no line at all:${first_empty}")
endif()

# An error record and the batch status travel together.
string(FIND "${dump}" "<<< ERROR: " error_at)
if(error_at LESS 0 AND dump_status EQUAL 65)
  message(FATAL_ERROR "check_ast_dump: exit 65 without an error record")
endif()
if(NOT error_at LESS 0 AND dump_status EQUAL 0)
  message(FATAL_ERROR "check_ast_dump: an error record with exit 0")
endif()

# Determinism, over a sample large enough to cover every kind of node the
# corpus reaches: the first forty files, dumped twice.
list(LENGTH corpus corpus_size)
set(sample)
foreach(index RANGE 0 39)
  if(index LESS corpus_size)
    list(GET corpus ${index} file)
    list(APPEND sample "${file}")
  endif()
endforeach()
foreach(run first second)
  execute_process(
    COMMAND "${OSKELC_EXE}" --dump-ast ${sample}
    OUTPUT_FILE "${WORK_DIR}/sample-${run}.dump"
    ERROR_QUIET
    RESULT_VARIABLE sample_status)
  if(NOT sample_status EQUAL 0 AND NOT sample_status EQUAL 65)
    message(FATAL_ERROR "check_ast_dump: the ${run} sample run exited ${sample_status}")
  endif()
endforeach()
execute_process(
  COMMAND ${CMAKE_COMMAND} -E compare_files
    "${WORK_DIR}/sample-first.dump" "${WORK_DIR}/sample-second.dump"
  RESULT_VARIABLE compare_status)
if(NOT compare_status EQUAL 0)
  message(FATAL_ERROR "check_ast_dump: two runs of the same input differ")
endif()

message(STATUS "check_ast_dump: ${corpus_size} files, ${dump_size} bytes, no holes")
