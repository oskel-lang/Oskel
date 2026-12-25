# End-to-end checks for `oskelv` (Level 2, semantic): the real binary over real
# images -- and, in `refuses_asm_body`, the writer that must not produce the one
# image no verifier should have to catch.
#
# The unit half (`tests/unit/verify_test.cpp`) covers byte-level corruption and
# the policy grammar in memory. This half proves the CLI contract a host depends
# on: the exit codes, the manifest on stdout, and a policy file read from disk.
#
# Inputs: OSKELC_EXE, OSKELV_EXE, SOURCE_DIR, WORK_DIR, CASE

file(MAKE_DIRECTORY "${WORK_DIR}")

function(expect_exit label expected)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE code
                  OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${code}" STREQUAL "${expected}")
    message(FATAL_ERROR
      "${label}: expected exit ${expected}, got ${code}\n--- stdout\n${out}\n--- stderr\n${err}")
  endif()
  set("${label}_OUT" "${out}" PARENT_SCOPE)
  set("${label}_ERR" "${err}" PARENT_SCOPE)
endfunction()

function(expect_contains label needle haystack)
  string(FIND "${haystack}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "${label}: expected to find '${needle}' in:\n${haystack}")
  endif()
endfunction()

# Compiles a fixture to an image. A fixture that `oskelc -c` refuses would make
# the case it exists for untestable, so the failure is loud.
function(compile_fixture name)
  set(image "${WORK_DIR}/${name}.oskc")
  execute_process(COMMAND "${OSKELC_EXE}" -c "${SOURCE_DIR}/tests/verify/${name}.oskl"
                          -o "${image}"
                  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${code}" STREQUAL "0")
    message(FATAL_ERROR "oskelc -c ${name}.oskl failed (${code})\n${out}\n${err}")
  endif()
  set("${name}_IMAGE" "${image}" PARENT_SCOPE)
endfunction()

if(CASE STREQUAL "verifies")
  compile_fixture(clean)
  expect_exit(clean_ok 0 "${OSKELV_EXE}" "${clean_IMAGE}")
  expect_exit(clean_noir 0 "${OSKELV_EXE}" "${clean_IMAGE}" --no-ir)

  # The manifest of a program with no host surface. The format version is not
  # pinned to a literal -- it moves with the format -- but it must be a number.
  expect_exit(manifest 0 "${OSKELV_EXE}" "${clean_IMAGE}" --manifest)
  expect_contains(manifest "abi: none" "${manifest_OUT}")
  expect_contains(manifest "needs: none" "${manifest_OUT}")
  string(REGEX MATCH "^version: [0-9]+\n" version_line "${manifest_OUT}")
  if(NOT version_line)
    message(FATAL_ERROR "manifest: no version line in:\n${manifest_OUT}")
  endif()

  expect_exit(json 0 "${OSKELV_EXE}" "${clean_IMAGE}" --manifest --json)
  expect_contains(json "\"abi\": []" "${json_OUT}")
  expect_contains(json "\"needs\": []" "${json_OUT}")
  expect_contains(json "\"externs\": []" "${json_OUT}")

  # `-o` writes byte for byte what stdout would have carried.
  expect_exit(to_file 0 "${OSKELV_EXE}" "${clean_IMAGE}" --manifest
              -o "${WORK_DIR}/manifest.txt")
  file(READ "${WORK_DIR}/manifest.txt" written)
  if(NOT written STREQUAL manifest_OUT)
    message(FATAL_ERROR "manifest: -o and stdout disagree\n${written}")
  endif()

  # `--json` without `--manifest` is a usage error, not a silent no-op.
  expect_exit(json_without_manifest 64 "${OSKELV_EXE}" "${clean_IMAGE}" --json)

elseif(CASE STREQUAL "not_an_image")
  file(WRITE "${WORK_DIR}/not.oskc" "this is not an image\n")
  expect_exit(not_image 65 "${OSKELV_EXE}" "${WORK_DIR}/not.oskc")
  expect_contains(not_image "is not a .oskc image" "${not_image_ERR}")

  expect_exit(missing 66 "${OSKELV_EXE}" "${WORK_DIR}/absent.oskc")
  expect_exit(no_input 64 "${OSKELV_EXE}")
  expect_exit(unknown_option 64 "${OSKELV_EXE}" "--nope")

elseif(CASE STREQUAL "refuses_asm_body")
  # The other half of the body rule, on the writer's side. `oskelc -c` compiles
  # to bytecode and never assembles a body, so it used to accept `ret` and write
  # an image carrying a body the assembler refuses: a file that exits 0 here and
  # fails `oskel build <image>` later. The writer now assembles every body before
  # it writes one, so that artifact cannot exist -- and, like every rejected
  # compile, it leaves no output behind. `oskelv` keeps the check for an image
  # from anywhere else; `tests/unit/verify_test.cpp` covers it over an in-process
  # image, which the writer's refusal no longer lets this file build.
  set(image "${WORK_DIR}/asm_ret.oskc")
  file(REMOVE "${image}")
  expect_exit(asm_refused 65 "${OSKELC_EXE}" -c "${SOURCE_DIR}/tests/verify/asm_ret.oskl"
              -o "${image}")
  expect_contains(asm_refused "the compiler emits the epilogue; omit 'ret'" "${asm_refused_ERR}")
  if(EXISTS "${image}")
    message(FATAL_ERROR "oskelc -c wrote '${image}' despite the rejected body")
  endif()

elseif(CASE STREQUAL "policy")
  compile_fixture(clean)
  compile_fixture(process)
  compile_fixture(extern)

  file(WRITE "${WORK_DIR}/default_allow.policy" "default allow\n")
  file(WRITE "${WORK_DIR}/deny_process.policy" "default allow\ndeny needs Process\n")
  file(WRITE "${WORK_DIR}/deny_strlen.policy" "default allow\ndeny extern strlen\n")
  file(WRITE "${WORK_DIR}/deny_all.policy" "default deny\n")
  file(WRITE "${WORK_DIR}/malformed.policy" "permit needs Process\n")
  file(WRITE "${WORK_DIR}/no_default.policy" "allow needs Process\n")

  # The module the fixture imports records the requirement bit, so the manifest
  # names it and a policy can refuse it.
  expect_exit(manifest_process 0 "${OSKELV_EXE}" "${process_IMAGE}" --manifest)
  expect_contains(manifest_process "needs: Process" "${manifest_process_OUT}")

  expect_exit(allow_process 0 "${OSKELV_EXE}" "${process_IMAGE}"
              --policy "${WORK_DIR}/default_allow.policy")
  expect_exit(deny_process 77 "${OSKELV_EXE}" "${process_IMAGE}"
              --policy "${WORK_DIR}/deny_process.policy")
  expect_contains(deny_process "Process" "${deny_process_ERR}")

  expect_exit(deny_extern 77 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/deny_strlen.policy")
  expect_contains(deny_extern "strlen" "${deny_extern_ERR}")

  # A rule may end in `*`, which matches every name with that prefix: a
  # `default deny` policy that permits one subsystem states it in one line
  # rather than one line per symbol. The precedence is unchanged -- an explicit
  # deny beats an allow -- and a `*` anywhere else is a usage error, so a rule
  # means one of exactly two things.
  file(WRITE "${WORK_DIR}/allow_glob.policy" "default deny\nallow extern str*\n")
  file(WRITE "${WORK_DIR}/deny_glob.policy" "default allow\ndeny extern str*\n")
  file(WRITE "${WORK_DIR}/allow_and_deny_glob.policy"
       "default deny\nallow extern str*\ndeny extern strlen\n")
  file(WRITE "${WORK_DIR}/mid_star.policy" "default deny\nallow extern str*len\n")

  expect_exit(allow_glob 0 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/allow_glob.policy")
  expect_exit(deny_glob 77 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/deny_glob.policy")
  expect_contains(deny_glob "strlen" "${deny_glob_ERR}")
  expect_exit(deny_beats_glob 77 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/allow_and_deny_glob.policy")
  expect_contains(deny_beats_glob "strlen" "${deny_beats_glob_ERR}")
  # A glob that matches nothing refuses nothing, which is why the `default deny`
  # still refuses the symbol the fixture declares.
  file(WRITE "${WORK_DIR}/unrelated_glob.policy" "default deny\nallow extern oskel_*\n")
  expect_exit(unrelated_glob 77 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/unrelated_glob.policy")
  expect_contains(unrelated_glob "strlen" "${unrelated_glob_ERR}")
  expect_exit(mid_star 64 "${OSKELV_EXE}" "${extern_IMAGE}"
              --policy "${WORK_DIR}/mid_star.policy")
  expect_contains(mid_star "middle" "${mid_star_ERR}")

  # A deny-all policy still accepts an image with nothing to deny: the default
  # is a rule about what is declared, not a blanket refusal.
  expect_exit(deny_all_clean 0 "${OSKELV_EXE}" "${clean_IMAGE}"
              --policy "${WORK_DIR}/deny_all.policy")

  expect_exit(malformed 64 "${OSKELV_EXE}" "${clean_IMAGE}"
              --policy "${WORK_DIR}/malformed.policy")
  expect_exit(no_default 64 "${OSKELV_EXE}" "${clean_IMAGE}"
              --policy "${WORK_DIR}/no_default.policy")

elseif(CASE STREQUAL "corpus")
  # Real programs, not synthetic ones: the checks must accept everything the
  # compiler writes, or they are a tax on every artifact. A sweep over all 510
  # `tests/*.oskl` fixtures found no false positive (the only images it rejects
  # are the deliberately-invalid `asm_*` bodies); these are the shapes that
  # exercise the most opcodes, kept here so a check that starts refusing a
  # legitimate program fails a test rather than a user's build.
  foreach(_fixture 102_shared_method_table 125_async_scheduler native_build_json
                   native_build_string_methods 65_async 44_range_length 87_std_thread)
    set(image "${WORK_DIR}/${_fixture}.oskc")
    execute_process(COMMAND "${OSKELC_EXE}" -c "${SOURCE_DIR}/tests/${_fixture}.oskl"
                            -o "${image}"
                    RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${code}" STREQUAL "0")
      message(FATAL_ERROR "oskelc -c ${_fixture}.oskl failed (${code})\n${out}\n${err}")
    endif()
    expect_exit(verify_${_fixture} 0 "${OSKELV_EXE}" "${image}")
    expect_exit(manifest_${_fixture} 0 "${OSKELV_EXE}" "${image}" --manifest)
  endforeach()

else()
  message(FATAL_ERROR "verify_image.cmake: unknown CASE '${CASE}'")
endif()
