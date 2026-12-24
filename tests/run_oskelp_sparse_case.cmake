# The registry clone is sparse, and these are the properties that justify it.
#
# A registry grows with every package published, and `oskelp` used to clone the
# whole tree to read one manifest. The clone is now shallow, blob-filtered and
# sparse, and the index it reads is the Git tree itself: package and version
# names are tree objects, so listing them downloads no package content, and the
# sources of a version are fetched only when a resolution picks it.
#
# Six properties, one per step, each failing with the message of the property it
# breaks. The registry is generated here so the test owns every byte of it.
#
# Registered by CMakeLists.txt. Expects:
#   -DOSKELP_EXE=<path to the oskelp executable>
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKELC_EXE=<path to the oskelc executable>
#   -DWORK_DIR=<scratch directory>

if(NOT DEFINED OSKELP_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKELC_EXE
   OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR
    "run_oskelp_sparse_case.cmake requires OSKELP_EXE, OSKEL_EXE, OSKELC_EXE "
    "and WORK_DIR")
endif()

if(NOT EXISTS "${OSKELP_EXE}")
  message(FATAL_ERROR "oskelp executable not found: ${OSKELP_EXE}")
endif()

set(ENV{OSKEL} "${OSKEL_EXE}")
set(ENV{OSKELC} "${OSKELC_EXE}")

# A registry is a Git repository by definition here, and a sparse checkout needs
# Git 2.25. A host without one skips rather than fails: `oskelp` itself reports
# the missing Git when a project actually uses a repository URL.
find_program(GIT_EXECUTABLE git)
if(NOT GIT_EXECUTABLE)
  message(STATUS "skipping the sparse registry fixture: git is not on PATH")
  return()
endif()
set(ENV{GIT} "${GIT_EXECUTABLE}")

execute_process(COMMAND "${GIT_EXECUTABLE}" --version
  RESULT_VARIABLE git_probe_exit OUTPUT_VARIABLE git_version ERROR_QUIET)
if(NOT git_probe_exit EQUAL 0)
  message(STATUS "skipping the sparse registry fixture: git does not run")
  return()
endif()
string(REGEX MATCH "([0-9]+)\\.([0-9]+)" git_version_match "${git_version}")
if(NOT git_version_match)
  message(STATUS "skipping the sparse registry fixture: unknown git version '${git_version}'")
  return()
endif()
set(git_major "${CMAKE_MATCH_1}")
set(git_minor "${CMAKE_MATCH_2}")
if(git_major LESS 2 OR (git_major EQUAL 2 AND git_minor LESS 25))
  message(STATUS "skipping the sparse registry fixture: git ${git_version_match} predates sparse-checkout")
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

# `git clone file://` is the only form that makes `oskelp` treat the registry as
# a remote one; a bare directory is read in place, with no clone to be sparse.
if(WIN32)
  set(REGISTRY_URL "file:///${WORK_DIR}/registry")
  set(DEP_URL "file:///${WORK_DIR}/dep")
else()
  set(REGISTRY_URL "file://${WORK_DIR}/registry")
  set(DEP_URL "file://${WORK_DIR}/dep")
endif()

# --- A registry of 50 packages, generated here ---------------------------------
set(REGISTRY "${WORK_DIR}/registry")
foreach(index RANGE 0 49)
  if(index LESS 10)
    set(name "pkg00${index}")
  else()
    set(name "pkg0${index}")
  endif()
  file(MAKE_DIRECTORY "${REGISTRY}/${name}/1.0.0/src/${name}")
  file(WRITE "${REGISTRY}/${name}/1.0.0/oskel.toml"
"[package]
name = \"${name}\"
version = \"1.0.0\"
entry = \"src/${name}/main.oskl\"

[dependencies]
")
  file(WRITE "${REGISTRY}/${name}/1.0.0/src/${name}/main.oskl"
"fn label(): string {
  return \"${name}\";
}

fn main(): void {
  print(label());
}
")
endforeach()

git_in("${REGISTRY}" init --quiet)
# A local `file://` server ignores `--filter` unless it is told to serve it, and
# refuses an unadvertised commit unless it is told to allow it. GitHub does both,
# so the fixture configures its own server to behave like the one a user clones.
git_in("${REGISTRY}" config uploadpack.allowFilter true)
git_in("${REGISTRY}" config uploadpack.allowAnySHA1InWant true)
git_in("${REGISTRY}" add -A)
git_in("${REGISTRY}" ${git_identity} commit --quiet -m "publish fifty packages")

run_oskelp("${WORK_DIR}" new consumer)
require_success("oskelp new consumer")
set(PROJECT "${WORK_DIR}/consumer")
set(ENV{OSKEL_REGISTRY} "${REGISTRY_URL}")

# --- Property 1: `search` reads the index without materialising the tree -------
# The cache is found after the command, because `oskelp` names it after a hash
# of the URL and the test must not assume the hash function.
run_oskelp("${PROJECT}" search)
require_success("oskelp search")
set(search_lines "${run_out}")
string(STRIP "${search_lines}" search_lines)
string(REPLACE "\n" ";" search_lines "${search_lines}")
list(LENGTH search_lines listed_count)
if(NOT listed_count EQUAL 50)
  message(FATAL_ERROR
    "search listed ${listed_count} packages, expected 50\n${run_out}")
endif()

file(GLOB cache_entries "${PROJECT}/.oskel/registry/*")
set(CLONE "")
foreach(entry IN LISTS cache_entries)
  if(IS_DIRECTORY "${entry}" AND entry MATCHES "/[0-9a-f]+$")
    set(CLONE "${entry}")
  endif()
endforeach()
if(CLONE STREQUAL "")
  message(FATAL_ERROR
    "search did not clone the registry under .oskel/registry: ${cache_entries}")
endif()

git_out_of("${CLONE}" sparse_flag config --bool core.sparseCheckout)
if(NOT sparse_flag STREQUAL "true")
  message(FATAL_ERROR
    "the registry clone is not sparse (core.sparseCheckout = '${sparse_flag}')")
endif()

file(GLOB_RECURSE materialised_sources "${CLONE}/*.oskl")
if(materialised_sources)
  list(LENGTH materialised_sources materialised_count)
  message(FATAL_ERROR
    "search materialised ${materialised_count} package sources; the clone is "
    "downloading content it does not read:\n${materialised_sources}")
endif()

file(GLOB manifests "${CLONE}/*/*/oskel.toml")
list(LENGTH manifests manifest_count)
if(NOT manifest_count EQUAL 50)
  message(FATAL_ERROR
    "search materialised ${manifest_count} manifests, expected 50: the index "
    "must be readable without the package sources")
endif()

# --- Property 2: `add` fetches the sources of the package it picked, and no
# other -------------------------------------------------------------------------
run_oskelp("${PROJECT}" add pkg042)
require_success("oskelp add pkg042")

file(GLOB_RECURSE added_sources "${CLONE}/*.oskl")
if(NOT added_sources)
  message(FATAL_ERROR "add did not materialise the sources of 'pkg042'")
endif()
foreach(source IN LISTS added_sources)
  if(NOT source MATCHES "pkg042/1\\.0\\.0/")
    message(FATAL_ERROR
      "add materialised '${source}', which is not the package it selected")
  endif()
endforeach()
if(NOT EXISTS "${PROJECT}/.oskel/deps/pkg042/main.oskl")
  message(FATAL_ERROR "add did not copy 'pkg042' into .oskel/deps")
endif()
file(READ "${PROJECT}/oskel.lock" sparse_lock)
if(NOT sparse_lock MATCHES "registry\\+pkg042@1\\.0\\.0")
  message(FATAL_ERROR "the lock does not record 'registry+pkg042@1.0.0'\n${sparse_lock}")
endif()

# The checksum is the package's content, so a sparse clone must record exactly
# what a full one records: same files, same hash, same lock.
string(REGEX MATCH "checksum = \"[^\"]*\"" sparse_checksum "${sparse_lock}")
run_oskelp("${WORK_DIR}" new local)
require_success("oskelp new local")
set(LOCAL "${WORK_DIR}/local")
set(ENV{OSKEL_REGISTRY} "${REGISTRY}")
run_oskelp("${LOCAL}" add pkg042)
require_success("oskelp add pkg042 against the directory")
file(READ "${LOCAL}/oskel.lock" full_lock)
string(REGEX MATCH "checksum = \"[^\"]*\"" full_checksum "${full_lock}")
if(NOT sparse_checksum STREQUAL full_checksum)
  message(FATAL_ERROR
    "a sparse clone and a full tree disagree on the checksum: "
    "${sparse_checksum} against ${full_checksum}")
endif()
set(ENV{OSKEL_REGISTRY} "${REGISTRY_URL}")

# --- Property 3: `update` refreshes without recloning --------------------------
file(MAKE_DIRECTORY "${REGISTRY}/pkg042/1.1.0/src/pkg042")
file(WRITE "${REGISTRY}/pkg042/1.1.0/oskel.toml"
"[package]
name = \"pkg042\"
version = \"1.1.0\"
entry = \"src/pkg042/main.oskl\"

[dependencies]
")
file(WRITE "${REGISTRY}/pkg042/1.1.0/src/pkg042/main.oskl"
"fn label(): string {
  return \"pkg042 1.1.0\";
}

fn main(): void {
  print(label());
}
")
git_in("${REGISTRY}" add -A)
git_in("${REGISTRY}" ${git_identity} commit --quiet -m "publish pkg042 1.1.0")

# A marker inside `.git` is the only thing a reclone cannot keep.
file(WRITE "${CLONE}/.git/oskel-marker" "the clone was reused\n")
run_oskelp("${PROJECT}" update)
require_success("oskelp update")
if(NOT EXISTS "${CLONE}/.git/oskel-marker")
  message(FATAL_ERROR "update recloned the registry instead of fetching it")
endif()
file(READ "${PROJECT}/oskel.lock" updated_lock)
if(NOT updated_lock MATCHES "registry\\+pkg042@1\\.1\\.0")
  message(FATAL_ERROR "update did not move the lock to 1.1.0\n${updated_lock}")
endif()

# --- Property 4: a pin to an old commit resolves on a shallow clone ------------
# `oskel.lock` may name a commit that is not the tip, and a `--depth 1` clone
# does not hold it. Asking for that one commit is the deepen-on-demand path.
set(DEP "${WORK_DIR}/dep")
file(MAKE_DIRECTORY "${DEP}/src/gitdep")
file(WRITE "${DEP}/oskel.toml"
"[package]
name = \"gitdep\"
version = \"0.1.0\"
entry = \"src/gitdep/main.oskl\"

[dependencies]
")
file(WRITE "${DEP}/src/gitdep/main.oskl"
"fn v(): int {
  return 1;
}
")
git_in("${DEP}" init --quiet)
git_in("${DEP}" add -A)
git_in("${DEP}" ${git_identity} commit --quiet -m "the first version")
git_out_of("${DEP}" old_commit rev-parse HEAD)

file(WRITE "${DEP}/src/gitdep/main.oskl"
"fn v(): int {
  return 2;
}
")
git_in("${DEP}" add -A)
git_in("${DEP}" ${git_identity} commit --quiet -m "the second version")

run_oskelp("${WORK_DIR}" new pin)
require_success("oskelp new pin")
set(PIN "${WORK_DIR}/pin")
file(WRITE "${PIN}/oskel.toml"
"[package]
name = \"pin\"
version = \"0.1.0\"
entry = \"src/pin/main.oskl\"

[dependencies]
gitdep = { git = \"${DEP_URL}\", rev = \"${old_commit}\" }
")
file(WRITE "${PIN}/src/pin/main.oskl"
"import gitdep.main as dep;

fn main(): void {
  print(dep.v());
}
")
run_oskelp("${PIN}" run)
require_success("oskelp run with a pinned old commit")
require_contains("the pinned commit is the one that ran" "${run_out}" "1")
if(run_out MATCHES "2")
  message(FATAL_ERROR
    "the run used the tip of the branch instead of the pinned commit\n${run_out}")
endif()
git_out_of("${PIN}/.oskel/git/gitdep" dep_shallow rev-parse --is-shallow-repository)
if(NOT dep_shallow STREQUAL "true")
  message(FATAL_ERROR "the dependency clone is not shallow, so the pin was never deepened")
endif()

# --- Property 5: a write refuses a sparse clone --------------------------------
# The rule is "readers are sparse, publishers are full": a write into a clone
# that carries manifests only would land beside a tree that is not there.
run_oskelp("${PROJECT}" publish --registry "${CLONE}")
require_failure("publish from a sparse clone" "1")
require_contains("publish names the clone" "${run_err}" "needs a full registry clone")

run_oskelp("${PROJECT}" yank pkg042 --version 1.0.0 --registry "${CLONE}")
require_failure("yank from a sparse clone" "1")
require_contains("yank names the clone" "${run_err}" "needs a full registry clone")

# The other half of the rule: a full clone still publishes.
set(FULL "${WORK_DIR}/full")
execute_process(COMMAND "${GIT_EXECUTABLE}" clone --quiet "${REGISTRY_URL}" "${FULL}"
  RESULT_VARIABLE clone_exit ERROR_VARIABLE clone_err)
if(NOT clone_exit EQUAL 0)
  message(FATAL_ERROR "cannot clone the registry for the publishing half: ${clone_err}")
endif()
run_oskelp("${PROJECT}" publish --registry "${FULL}")
require_success("publish into a full clone")
if(NOT EXISTS "${FULL}/consumer/0.1.0/oskel.toml")
  message(FATAL_ERROR "publish did not write 'consumer' into the full clone")
endif()
