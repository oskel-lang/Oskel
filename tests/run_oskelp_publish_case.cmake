# A registry write is one command: copy, commit, push.
#
# `oskelp publish` writes into a local directory, and a registry is a Git
# repository, so publishing was four commands -- copy, `git add`, `git commit`,
# `git push`. `--commit` and `--push` close the loop without inventing an
# authentication model: the credentials are Git's, so the tool never asks for
# or stores a token, and it succeeds exactly where `git push` in the same
# checkout would.
#
# Five properties, each failing with the message of the property it breaks.
# The remote is a bare repository this test owns, so the push is exercised for
# real and nothing leaves the machine.
#
# Registered by CMakeLists.txt. Expects:
#   -DOSKELP_EXE=<path to the oskelp executable>
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKELC_EXE=<path to the oskelc executable>
#   -DWORK_DIR=<scratch directory>

if(NOT DEFINED OSKELP_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKELC_EXE
   OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR
    "run_oskelp_publish_case.cmake requires OSKELP_EXE, OSKEL_EXE, OSKELC_EXE "
    "and WORK_DIR")
endif()

if(NOT EXISTS "${OSKELP_EXE}")
  message(FATAL_ERROR "oskelp executable not found: ${OSKELP_EXE}")
endif()

set(ENV{OSKEL} "${OSKEL_EXE}")
set(ENV{OSKELC} "${OSKELC_EXE}")
# The tool must never block on a credential prompt, and a fixture must not
# inherit one from the host that runs it.
set(ENV{GIT_TERMINAL_PROMPT} "0")

find_program(GIT_EXECUTABLE git)
if(NOT GIT_EXECUTABLE)
  message(STATUS "skipping the publish fixture: git is not on PATH")
  return()
endif()
set(ENV{GIT} "${GIT_EXECUTABLE}")

execute_process(COMMAND "${GIT_EXECUTABLE}" --version
  RESULT_VARIABLE git_probe_exit OUTPUT_VARIABLE git_version ERROR_QUIET)
if(NOT git_probe_exit EQUAL 0)
  message(STATUS "skipping the publish fixture: git does not run")
  return()
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

macro(run_oskelp working_dir)
  execute_process(
    COMMAND "${OSKELP_EXE}" ${ARGN}
    WORKING_DIRECTORY "${working_dir}"
    RESULT_VARIABLE run_exit
    OUTPUT_VARIABLE run_out
    ERROR_VARIABLE run_err)
endmacro()

macro(require_success label)
  if(NOT run_exit EQUAL 0)
    message(FATAL_ERROR
      "${label} failed (exit ${run_exit})\n"
      "--- stdout ---\n${run_out}\n--- stderr ---\n${run_err}")
  endif()
endmacro()

macro(require_failure label expected)
  if(run_exit EQUAL 0)
    message(FATAL_ERROR
      "${label} unexpectedly succeeded\n"
      "--- stdout ---\n${run_out}\n--- stderr ---\n${run_err}")
  endif()
  if(NOT "${expected}" STREQUAL "" AND NOT run_exit EQUAL "${expected}")
    message(FATAL_ERROR
      "${label} exited ${run_exit}, expected ${expected}\n"
      "--- stderr ---\n${run_err}")
  endif()
endmacro()

# A function, not a macro: a Windows path in the output reaches `string(FIND)`
# as an escape sequence when the arguments are substituted textually.
function(require_contains label haystack needle)
  string(FIND "${haystack}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR
      "${label}: '${needle}' is missing\n--- output ---\n${haystack}")
  endif()
endfunction()

function(git_in directory)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${directory}"
    RESULT_VARIABLE git_exit
    OUTPUT_VARIABLE git_out
    ERROR_VARIABLE git_err)
  if(NOT git_exit EQUAL 0)
    message(FATAL_ERROR
      "git ${ARGN} failed in ${directory} (exit ${git_exit})\n${git_err}")
  endif()
endfunction()

function(git_out_of directory out_var)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${directory}"
    RESULT_VARIABLE git_exit
    OUTPUT_VARIABLE git_out
    ERROR_QUIET)
  if(NOT git_exit EQUAL 0)
    message(FATAL_ERROR "git ${ARGN} failed in ${directory}")
  endif()
  string(STRIP "${git_out}" git_out)
  set(${out_var} "${git_out}" PARENT_SCOPE)
endfunction()

set(git_identity -c user.name=oskel -c user.email=oskel@example.com)

set(REMOTE "${WORK_DIR}/remote.git")
set(REGISTRY "${WORK_DIR}/registry")

# A bare remote with one commit, and a full clone of it as the registry: a
# publisher's checkout, which is what `--commit` writes into.
git_in("${WORK_DIR}" init --quiet --bare "${REMOTE}")
git_in("${REMOTE}" symbolic-ref HEAD refs/heads/main)
git_in("${WORK_DIR}" clone --quiet "${REMOTE}" seed)
file(WRITE "${WORK_DIR}/seed/README.md" "# registry\n")
git_in("${WORK_DIR}/seed" ${git_identity} add README.md)
git_in("${WORK_DIR}/seed" ${git_identity} commit --quiet -m "seed")
git_in("${WORK_DIR}/seed" push --quiet origin main)
git_in("${WORK_DIR}" clone --quiet "${REMOTE}" registry)
git_in("${REGISTRY}" config user.name publisher)
git_in("${REGISTRY}" config user.email publisher@example.com)

run_oskelp("${WORK_DIR}" new pkg --name demo)
require_success("oskelp new")

# 1. `--commit` records the published files in one commit, and only them.
run_oskelp("${WORK_DIR}/pkg" publish --registry "${REGISTRY}" --commit)
require_success("oskelp publish --commit")
require_contains("publish --commit reports the commit" "${run_out}"
                 "committed 'publish demo 0.1.0'")
git_out_of("${REGISTRY}" subject log -1 --format=%s)
if(NOT subject STREQUAL "publish demo 0.1.0")
  message(FATAL_ERROR "the published commit is subject '${subject}'")
endif()
git_out_of("${REGISTRY}" published_files show --name-only --format= HEAD)
require_contains("the commit carries the manifest" "${published_files}"
                 "demo/0.1.0/oskel.toml")
require_contains("the commit carries the sources" "${published_files}"
                 "demo/0.1.0/src/demo/main.oskl")
git_out_of("${REGISTRY}" registry_status status --porcelain)
if(NOT registry_status STREQUAL "")
  message(FATAL_ERROR
    "the registry checkout is dirty after --commit:\n${registry_status}")
endif()

# 2. `--commit` alone stays local: the remote still has only the seed.
git_out_of("${REMOTE}" remote_subject log -1 --format=%s)
if(NOT remote_subject STREQUAL "seed")
  message(FATAL_ERROR
    "publish --commit pushed without --push ('${remote_subject}')")
endif()

# 3. An unrelated change in the checkout never rides along. A yank is a write
#    of one file, and it is the natural second half of the publish contract.
file(WRITE "${REGISTRY}/NOTES.md" "local notes\n")
file(APPEND "${REGISTRY}/README.md" "\nedited by the publisher\n")
run_oskelp("${WORK_DIR}" yank demo --version 0.1.0 --registry "${REGISTRY}"
           --commit --push --message "yank demo 0.1.0 (broken build)")
require_success("oskelp yank --commit --push")
require_contains("yank --commit reports the commit" "${run_out}"
                 "committed 'yank demo 0.1.0 (broken build)'")
require_contains("yank --push reports the push" "${run_out}" "pushed ${REGISTRY}")
git_out_of("${REGISTRY}" yank_files show --name-only --format= HEAD)
require_contains("the yank commit carries the marker" "${yank_files}"
                 "demo/0.1.0/.yanked")
if(yank_files MATCHES "README[.]md")
  message(FATAL_ERROR
    "the yank commit carried an unrelated edit:\n${yank_files}")
endif()
git_out_of("${REGISTRY}" dirty_status status --porcelain)
require_contains("the unrelated edit survives uncommitted" "${dirty_status}"
                 "README.md")
require_contains("the unrelated file survives uncommitted" "${dirty_status}"
                 "NOTES.md")
git_out_of("${REMOTE}" pushed_subject log -1 --format=%s)
if(NOT pushed_subject STREQUAL "yank demo 0.1.0 (broken build)")
  message(FATAL_ERROR "the remote tip is '${pushed_subject}', not the yank")
endif()

# 4. A write that changes nothing makes no commit: `git commit` of nothing
#    would fail, so the marker's own change is what decides.
git_out_of("${REGISTRY}" count_before rev-list --count HEAD)
run_oskelp("${WORK_DIR}" yank demo --version 0.1.0 --registry "${REGISTRY}" --commit)
require_success("a repeated yank")
require_contains("a repeated yank says so" "${run_out}" "already yanked")
git_out_of("${REGISTRY}" count_after rev-list --count HEAD)
if(NOT count_after STREQUAL count_before)
  message(FATAL_ERROR
    "a no-op yank committed (${count_before} -> ${count_after})")
endif()

# 5. `--push` implies `--commit`, and the two flags refuse where they cannot
#    work -- before the copy, so a refused registry is left untouched.
file(READ "${WORK_DIR}/pkg/oskel.toml" publish_manifest)
string(REPLACE "version = \"0.1.0\"" "version = \"0.2.0\"" publish_manifest
       "${publish_manifest}")
file(WRITE "${WORK_DIR}/pkg/oskel.toml" "${publish_manifest}")
run_oskelp("${WORK_DIR}/pkg" publish --registry "${REGISTRY}" --push)
require_success("oskelp publish --push")
require_contains("--push commits on its own" "${run_out}"
                 "committed 'publish demo 0.2.0'")
git_out_of("${REMOTE}" implied_subject log -1 --format=%s)
if(NOT implied_subject STREQUAL "publish demo 0.2.0")
  message(FATAL_ERROR "--push did not reach the remote ('${implied_subject}')")
endif()

run_oskelp("${WORK_DIR}/pkg" publish --registry "${REGISTRY}" --message "x")
require_failure("--message without --commit" 64)
require_contains("--message names the flag it needs" "${run_err}"
                 "--message needs --commit")

file(MAKE_DIRECTORY "${WORK_DIR}/plain")
run_oskelp("${WORK_DIR}/pkg" publish --registry "${WORK_DIR}/plain" --commit)
require_failure("--commit on a directory that is not a checkout" 64)
require_contains("--commit names the reason" "${run_err}" "needs a Git checkout")
file(GLOB plain_entries "${WORK_DIR}/plain/*")
if(plain_entries)
  message(FATAL_ERROR
    "--commit wrote into a registry it then refused: ${plain_entries}")
endif()

run_oskelp("${WORK_DIR}" yank demo --version 0.1.0 --registry "${REGISTRY}" --message "x")
require_failure("yank --message without --commit" 64)

message(STATUS "oskelp publish --commit/--push: ok")
