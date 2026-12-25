# `oskeldoc` end to end: the hosted image asks `oskel` for the model and the
# compiler renders it. The fixture carries every declaration kind, so a
# renderer that drops a section fails here.

if(NOT DEFINED OSKELDOC_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED WORK_DIR
   OR NOT DEFINED FIXTURE)
  message(FATAL_ERROR
    "OSKELDOC_EXE, OSKEL_EXE, WORK_DIR and FIXTURE are required")
endif()
# A test process does not inherit the engine beside the build tree; name it so
# the image finds the same compiler the build used.
set(ENV{OSKEL} "${OSKEL_EXE}")
if(NOT EXISTS "${FIXTURE}")
  message(FATAL_ERROR "missing fixture ${FIXTURE}")
endif()

# `oskeldoc` is a hosted AOT image, and on the Intel macOS runner it used to
# fault intermittently (BACKLOG §6 item 72). The fault needs a big input, so a
# crash here is unexpected -- but a bare `Segmentation fault` names nothing, and
# `lldb` stops at the fault and prints every frame, which is what names the
# emitted helper and the frame. Retry until the process actually stops and say
# plainly when it never does; the docs tree's own check no longer runs the image
# (it renders with the interpreter), so this is where a crash would show.
function(oskeldoc_crash_trace)
  if(NOT APPLE)
    return()
  endif()
  find_program(LLDB_EXECUTABLE lldb)
  if(NOT LLDB_EXECUTABLE)
    return()
  endif()
  foreach(attempt RANGE 1 3)
    execute_process(
      COMMAND "${LLDB_EXECUTABLE}" -b -o run -o "thread backtrace all" -o quit
              -- ${ARGN}
      RESULT_VARIABLE lldb_rc OUTPUT_VARIABLE lldb_out ERROR_VARIABLE lldb_err)
    if(lldb_out MATCHES "stop reason")
      message(FATAL_ERROR
        "--- lldb, attempt ${attempt} of 3 ---\n${lldb_out}\n${lldb_err}")
    endif()
  endforeach()
  message(FATAL_ERROR
    "the fault did not reproduce in 3 lldb runs; the crash report is the "
    "reliable trace: tail -200 ~/Library/Logs/DiagnosticReports/oskeldoc-*.ips")
endfunction()

file(MAKE_DIRECTORY "${WORK_DIR}")

execute_process(COMMAND "${OSKELDOC_EXE}" "${FIXTURE}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  oskeldoc_crash_trace("${OSKELDOC_EXE}" "${FIXTURE}")
  message(FATAL_ERROR "oskeldoc failed (${rc}): ${err}")
endif()

# `--verbose` names each module on stderr before rendering it, which is how a
# render that dies tells a reader where it died (BACKLOG §6 item 72). stdout
# must stay the page: a progress line that leaked into it would corrupt every
# comparison the rest of this script makes.
execute_process(COMMAND "${OSKELDOC_EXE}" --verbose "${FIXTURE}"
  RESULT_VARIABLE rc_verbose OUTPUT_VARIABLE out_verbose
  ERROR_VARIABLE err_verbose)
if(NOT rc_verbose EQUAL 0)
  message(FATAL_ERROR "oskeldoc --verbose failed (${rc_verbose}): ${err_verbose}")
endif()
if(NOT err_verbose MATCHES "oskeldoc: rendering tests.docs.docs_sample")
  message(FATAL_ERROR
    "--verbose did not name the module on stderr: ${err_verbose}")
endif()
if(NOT out_verbose STREQUAL out)
  message(FATAL_ERROR "--verbose changed stdout; the page must stay clean")
endif()

foreach(needle
    "# tests.docs.docs_sample"
    "## Classes"
    "### `Point`"
    "**Since** 0.6.0"
    "**See also**"
    "- `x: int` — The horizontal coordinate."
    "**Methods**"
    "#### `distance(other: Point): double`"
    "- `other` — the point to measure against"
    "**Returns** — the distance, never negative"
    "## Structs"
    "## Enums"
    "- `GREEN` = 5"
    "## Annotations"
    "### `@Route`"
    "## Interfaces"
    "#### `area(): double`"
    "## Functions"
    "### `add(a: int, b: int): int`"
    "## Constants and variables"
    "const")
  string(FIND "${out}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "markdown output is missing ${needle}")
  endif()
endforeach()

# An absolute path names the module by its base name: the directories above a
# file on this machine are not part of the module.
execute_process(COMMAND "${OSKELDOC_EXE}" "${CMAKE_CURRENT_LIST_DIR}/docs/docs_sample.oskl"
  RESULT_VARIABLE rc_abs OUTPUT_VARIABLE out_abs ERROR_VARIABLE err_abs)
if(NOT rc_abs EQUAL 0)
  message(FATAL_ERROR "oskeldoc on an absolute path failed (${rc_abs}): ${err_abs}")
endif()
string(FIND "${out_abs}" "# docs_sample" pos_abs)
if(pos_abs EQUAL -1)
  message(FATAL_ERROR "an absolute input should name the module by its base name")
endif()

# `--format json` re-emits the compiler's model.
execute_process(COMMAND "${OSKELDOC_EXE}" --format json "${FIXTURE}"
  RESULT_VARIABLE rc_json OUTPUT_VARIABLE json ERROR_VARIABLE err_json)
if(NOT rc_json EQUAL 0)
  message(FATAL_ERROR "oskeldoc --format json failed (${rc_json}): ${err_json}")
endif()
foreach(needle
    "\"formatVersion\": 1"
    "\"kind\": \"class\""
    "\"kind\": \"function\""
    "\"name\": \"distance\""
    "\"doc\": \"The color red.\"")
  string(FIND "${json}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "json output is missing ${needle}")
  endif()
endforeach()

# `--format html` renders a semantic page: a section per kind, the tags as a
# definition list and every signature in `<code>`. The prose is escaped, and
# the inline subset (code, bold, links) is converted.
execute_process(COMMAND "${OSKELDOC_EXE}" --format html "${FIXTURE}"
  RESULT_VARIABLE rc_html OUTPUT_VARIABLE out_html ERROR_VARIABLE err_html)
if(NOT rc_html EQUAL 0)
  message(FATAL_ERROR "oskeldoc --format html failed (${rc_html}): ${err_html}")
endif()
foreach(needle
    "<!DOCTYPE html>"
    "<h1>tests.docs.docs_sample</h1>"
    "<section class=\"class\">"
    "<h3><code>Point</code></h3>"
    "<h4>Parameters</h4>"
    "<dl class=\"parameters\">"
    "<h3><code>add(a: int, b: int): int</code></h3>")
  string(FIND "${out_html}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "html output is missing ${needle}")
  endif()
endforeach()

# Backticks need no escape inside a quoted CMake argument, and `\`` is not a
# valid escape at all: CMake leaves the whole argument unparsed, so the fixture
# used to be written with literal backslashes and the assertions below failed.
file(WRITE "${WORK_DIR}/escape.oskl"
  "/// A <script> & `code` **bold**.\nfn f(): void {}\n")
execute_process(COMMAND "${OSKELDOC_EXE}" --format html "${WORK_DIR}/escape.oskl"
  RESULT_VARIABLE rc_escape OUTPUT_VARIABLE out_escape ERROR_VARIABLE err_escape)
if(NOT rc_escape EQUAL 0)
  message(FATAL_ERROR "oskeldoc on the escape fixture failed (${rc_escape}): ${err_escape}")
endif()
string(FIND "${out_escape}" "&lt;script&gt; &amp; <code>code</code> <strong>bold</strong>" pos)
if(pos EQUAL -1)
  message(FATAL_ERROR "html output did not escape the prose")
endif()

# The HTML body renders the two block constructs a longer doc comment uses: a
# pipe table and a list nested by indentation. Both used to stay plain text.
file(WRITE "${WORK_DIR}/blocks.oskl"
  "/// Steps.\n///\n/// | Name | Kind |\n/// | --- | --- |\n/// | `a` | int |\n///\n/// - first\n///   - nested\n/// - second\nfn f(): void {}\n")
execute_process(COMMAND "${OSKELDOC_EXE}" --format html "${WORK_DIR}/blocks.oskl"
  RESULT_VARIABLE rc_blocks OUTPUT_VARIABLE out_blocks ERROR_VARIABLE err_blocks)
if(NOT rc_blocks EQUAL 0)
  message(FATAL_ERROR "oskeldoc on the blocks fixture failed (${rc_blocks}): ${err_blocks}")
endif()
foreach(needle
    "<table>"
    "<th>Name</th>"
    "<td><code>a</code></td>"
    "<li>first"
    "<li>nested</li>"
    "<li>second</li>")
  string(FIND "${out_blocks}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "html output is missing ${needle}")
  endif()
endforeach()
string(REGEX MATCHALL "<ul>" lists "${out_blocks}")
list(LENGTH lists list_count)
if(NOT list_count EQUAL 2)
  message(FATAL_ERROR "a nested list should emit two <ul>, got ${list_count}")
endif()

# The index summary is the module doc's first sentence: a doc comment is
# wrapped, so taking the first line would cut it mid-sentence.
file(WRITE "${WORK_DIR}/summary.oskl"
  "/// First sentence ends here. The rest of the paragraph\n/// continues on the second line.\n\nfn g(): void {}\n")
execute_process(COMMAND "${OSKELDOC_EXE}" --out "${WORK_DIR}/summary-out"
    "${WORK_DIR}/summary.oskl" "${WORK_DIR}/escape.oskl"
  RESULT_VARIABLE rc_summary ERROR_VARIABLE err_summary)
if(NOT rc_summary EQUAL 0)
  message(FATAL_ERROR "oskeldoc --out for the summary failed (${rc_summary}): ${err_summary}")
endif()
file(READ "${WORK_DIR}/summary-out/index.md" summary_index)
string(FIND "${summary_index}" "— First sentence ends here." pos_summary)
if(pos_summary EQUAL -1)
  message(FATAL_ERROR "the index summary is not the first sentence: ${summary_index}")
endif()
string(FIND "${summary_index}" "continues on the second line" pos_rest)
if(NOT pos_rest EQUAL -1)
  message(FATAL_ERROR "the index summary should stop at the first sentence")
endif()

# An image compiled with `--emit-docs` carries the model, so the tool renders it
# without the source; a plain image carries none and the compiler says so.
if(DEFINED OSKELC_EXE)
  execute_process(COMMAND "${OSKELC_EXE}" -c "${WORK_DIR}/escape.oskl" --emit-docs
      -o "${WORK_DIR}/escape.oskc"
    RESULT_VARIABLE rc_image ERROR_VARIABLE err_image)
  if(NOT rc_image EQUAL 0)
    message(FATAL_ERROR "oskelc --emit-docs failed (${rc_image}): ${err_image}")
  endif()
  execute_process(COMMAND "${OSKELDOC_EXE}" --format json "${WORK_DIR}/escape.oskc"
    RESULT_VARIABLE rc_image_json OUTPUT_VARIABLE image_json ERROR_VARIABLE err_image_json)
  if(NOT rc_image_json EQUAL 0)
    message(FATAL_ERROR "oskeldoc on an image failed (${rc_image_json}): ${err_image_json}")
  endif()
  execute_process(COMMAND "${OSKELDOC_EXE}" --format json "${WORK_DIR}/escape.oskl"
    RESULT_VARIABLE rc_source_json OUTPUT_VARIABLE source_json ERROR_VARIABLE err_source_json)
  if(NOT rc_source_json EQUAL 0)
    message(FATAL_ERROR "oskeldoc on the source failed (${rc_source_json}): ${err_source_json}")
  endif()
  if(NOT image_json STREQUAL source_json)
    message(FATAL_ERROR "the image model differs from the source model")
  endif()

  execute_process(COMMAND "${OSKELC_EXE}" -c "${WORK_DIR}/escape.oskl"
      -o "${WORK_DIR}/plain.oskc"
    RESULT_VARIABLE rc_plain_image ERROR_VARIABLE err_plain_image)
  if(NOT rc_plain_image EQUAL 0)
    message(FATAL_ERROR "oskelc -c failed (${rc_plain_image}): ${err_plain_image}")
  endif()
  execute_process(COMMAND "${OSKELDOC_EXE}" "${WORK_DIR}/plain.oskc"
    RESULT_VARIABLE rc_plain OUTPUT_QUIET ERROR_VARIABLE err_plain)
  if(NOT rc_plain EQUAL 65)
    message(FATAL_ERROR "a plain image should exit 65, got ${rc_plain}")
  endif()
  string(FIND "${err_plain}" "compile it with --emit-docs" pos_plain)
  if(pos_plain EQUAL -1)
    message(FATAL_ERROR "the plain-image refusal does not name --emit-docs: ${err_plain}")
  endif()
endif()

# `--out <dir>` writes one page per module; a single input gets no index.
execute_process(COMMAND "${OSKELDOC_EXE}" --out "${WORK_DIR}/out" "${FIXTURE}"
  RESULT_VARIABLE rc_out ERROR_VARIABLE err_out)
if(NOT rc_out EQUAL 0)
  message(FATAL_ERROR "oskeldoc --out failed (${rc_out}): ${err_out}")
endif()
if(NOT EXISTS "${WORK_DIR}/out/tests.docs.docs_sample.md")
  message(FATAL_ERROR "--out did not write the module page")
endif()

# The HTML tree writes `.html` pages and an `index.html` for several modules.
execute_process(COMMAND "${OSKELDOC_EXE}" --format html --out "${WORK_DIR}/html"
    "${FIXTURE}" "${WORK_DIR}/escape.oskl"
  RESULT_VARIABLE rc_html_out ERROR_VARIABLE err_html_out)
if(NOT rc_html_out EQUAL 0)
  message(FATAL_ERROR "oskeldoc --format html --out failed (${rc_html_out}): ${err_html_out}")
endif()
foreach(page tests.docs.docs_sample.html escape.html index.html)
  if(NOT EXISTS "${WORK_DIR}/html/${page}")
    message(FATAL_ERROR "--format html --out did not write ${page}")
  endif()
endforeach()

# A tag that names no parameter is a warning, and `--strict` turns it into a
# failure with exit 1.
file(WRITE "${WORK_DIR}/bad.oskl"
  "/// @param nope not a parameter\n/// @return nothing\nfn f(a: int): void {}\n")
execute_process(COMMAND "${OSKELDOC_EXE}" --strict "${WORK_DIR}/bad.oskl"
  RESULT_VARIABLE rc_bad OUTPUT_QUIET ERROR_VARIABLE err_bad)
if(NOT rc_bad EQUAL 1)
  message(FATAL_ERROR "--strict should exit 1, got ${rc_bad}")
endif()
foreach(needle
    "'@param nope' names no parameter of 'f'"
    "'@return' on 'f', which returns nothing")
  string(FIND "${err_bad}" "${needle}" pos)
  if(pos EQUAL -1)
    message(FATAL_ERROR "--strict did not report ${needle}: ${err_bad}")
  endif()
endforeach()

# Usage errors are 64, and `--version` reports the engine version.
execute_process(COMMAND "${OSKELDOC_EXE}" --bogus "${FIXTURE}"
  RESULT_VARIABLE rc_usage OUTPUT_QUIET ERROR_QUIET)
if(NOT rc_usage EQUAL 64)
  message(FATAL_ERROR "an unknown option should exit 64, got ${rc_usage}")
endif()

if(DEFINED OSKEL_EXPECTED_VERSION)
  execute_process(COMMAND "${OSKELDOC_EXE}" --version
    RESULT_VARIABLE rc_version OUTPUT_VARIABLE version_out ERROR_QUIET)
  if(NOT rc_version EQUAL 0)
    message(FATAL_ERROR "oskeldoc --version failed (${rc_version})")
  endif()
  string(STRIP "${version_out}" version_out)
  if(NOT version_out STREQUAL "Oskel ${OSKEL_EXPECTED_VERSION}")
    message(FATAL_ERROR
      "`oskeldoc --version` printed '${version_out}', expected "
      "'Oskel ${OSKEL_EXPECTED_VERSION}'")
  endif()
endif()
