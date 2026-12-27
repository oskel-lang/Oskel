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

# The corpus travels in batches, and the parts are concatenated. Windows caps a
# process command line at 32767 characters and the corpus is past it, so one
# `--dump-ast` over every file failed there with "name too long" while every
# other platform was green. A batch is a slice of the same sorted list, so the
# concatenation is the bytes one process writes for the same files in the same
# order -- 256 files, about 18 KB of command line, under half of that cap.
set(batch_size 256)
# `file(APPEND)` does not truncate, and the parts are the whole dump: a second
# run would otherwise concatenate onto the first one's output and every check
# below would read two copies of the corpus.
file(WRITE "${WORK_DIR}/corpus.dump" "")
set(batch_from 0)
set(batch_index 0)
set(dump_status 0)
while(batch_from LESS corpus_size)
  math(EXPR remaining "${corpus_size} - ${batch_from}")
  if(remaining GREATER batch_size)
    set(batch_count ${batch_size})
  else()
    set(batch_count ${remaining})
  endif()
  list(SUBLIST corpus ${batch_from} ${batch_count} batch)
  execute_process(
    COMMAND "${OSKELC_EXE}" --dump-ast ${batch}
    OUTPUT_FILE "${WORK_DIR}/corpus-${batch_index}.dump"
    ERROR_VARIABLE batch_errors
    RESULT_VARIABLE batch_status)
  if(NOT batch_status EQUAL 0 AND NOT batch_status EQUAL 65)
    message(FATAL_ERROR "check_ast_dump: --dump-ast exited ${batch_status}\n${batch_errors}")
  endif()
  if(batch_status EQUAL 65)
    set(dump_status 65)
  endif()
  file(READ "${WORK_DIR}/corpus-${batch_index}.dump" batch_dump)
  file(APPEND "${WORK_DIR}/corpus.dump" "${batch_dump}")
  math(EXPR batch_from "${batch_from} + ${batch_count}")
  math(EXPR batch_index "${batch_index} + 1")
endwhile()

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
