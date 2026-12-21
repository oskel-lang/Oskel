# Drives `oskel -c --json` end to end: the document a tool reads must carry the
# file, the position, the severity and the stable code of every diagnostic, and
# the exit code must stay the one the text mode uses (0 clean, 65 compile
# error) so a caller that only reads the status keeps working.
#
# The codes pinned here are part of the tooling contract (`diag::` in
# `src/core/errors.h`): a rename breaks an editor's suppression list, so the
# change has to be deliberate.

if(NOT DEFINED OSKEL OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "run_check_json_case.cmake: OSKEL and WORK_DIR are required")
endif()

file(MAKE_DIRECTORY "${WORK_DIR}")

function(check_json name source expected_status)
  set(path "${WORK_DIR}/${name}.oskl")
  file(WRITE "${path}" "${source}")
  execute_process(
    COMMAND "${OSKEL}" -c --json "${path}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(NOT status EQUAL ${expected_status})
    message(FATAL_ERROR
      "${name}: exited ${status}, expected ${expected_status}\nstdout: ${out}\nstderr: ${err}")
  endif()
  set(CHECK_JSON_OUT "${out}" PARENT_SCOPE)
endfunction()

function(expect_in name haystack needle)
  string(FIND "${haystack}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "${name}: the document does not contain ${needle}\n${haystack}")
  endif()
endfunction()

# A parse error: the default code, because the parser is where it is born.
check_json(syntax "fn main(): void {\n  let x = ;\n}\n" 65)
expect_in(syntax "${CHECK_JSON_OUT}" "\"ok\":false")
expect_in(syntax "${CHECK_JSON_OUT}" "\"file\":\"${WORK_DIR}/syntax.oskl\"")
expect_in(syntax "${CHECK_JSON_OUT}" "\"severity\":\"error\"")
expect_in(syntax "${CHECK_JSON_OUT}" "\"code\":\"syntax\"")
expect_in(syntax "${CHECK_JSON_OUT}" "\"line\":")

# A compile error whose family the compiler names.
check_json(unknown_type "fn main(): void {\n  let x: Missing = 1;\n}\n" 65)
expect_in(unknown_type "${CHECK_JSON_OUT}" "\"code\":\"unknown-type\"")

# A warning: exit 0, and the code a suppression selects on.
check_json(warning "@Deprecated\nfn old(): int { return 1; }\nfn main(): void {\n  print(old());\n}\n" 0)
expect_in(warning "${CHECK_JSON_OUT}" "\"ok\":true")
expect_in(warning "${CHECK_JSON_OUT}" "\"severity\":\"warning\"")
expect_in(warning "${CHECK_JSON_OUT}" "\"code\":\"deprecated\"")

# A renamed builtin (docs/design-decisions.md D7): the deprecated spelling still
# compiles and names its replacement, so an editor can offer the quick fix.
check_json(alias "fn main(): void {\n  print(loadByte(0, 0));\n}\n" 0)
expect_in(alias "${CHECK_JSON_OUT}" "\"severity\":\"warning\"")
expect_in(alias "${CHECK_JSON_OUT}" "\"code\":\"deprecated\"")
expect_in(alias "${CHECK_JSON_OUT}" "use 'byteLoad'")

# The canonical spelling is silent: an alias must not make every use noisy.
check_json(alias_clean "fn main(): void {\n  print(byteLoad(0, 0));\n}\n" 0)
expect_in(alias_clean "${CHECK_JSON_OUT}" "\"diagnostics\":[]")

# A clean file: an empty list, not a missing one.
check_json(clean "fn main(): void {\n  print(\"hi\");\n}\n" 0)
expect_in(clean "${CHECK_JSON_OUT}" "\"ok\":true")
expect_in(clean "${CHECK_JSON_OUT}" "\"diagnostics\":[]")

# A message with a quote in it must stay valid JSON: the escape is the reason
# `jsonEscape` exists, and a broken document would make an editor drop every
# diagnostic of the file.
check_json(quoted "fn main(): void {\n  let x: int = \"no\";\n}\n" 65)
expect_in(quoted "${CHECK_JSON_OUT}" "cannot assign 'string' to 'int'")

# `--json` without `--check` is a usage error, not a silent text run.
execute_process(
  COMMAND "${OSKEL}" --json "${WORK_DIR}/clean.oskl"
  RESULT_VARIABLE usage
  ERROR_VARIABLE usageErr)
if(NOT usage EQUAL 64)
  message(FATAL_ERROR "--json without --check exited ${usage}, expected 64")
endif()
string(FIND "${usageErr}" "option '--json' requires '--check'" at)
if(at EQUAL -1)
  message(FATAL_ERROR "--json without --check printed: ${usageErr}")
endif()
