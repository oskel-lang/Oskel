# The registry clone stays small as the registry grows.
#
# `run_oskelp_sparse_case.cmake` pins the six behaviours a sparse clone has to
# keep. This one pins the *cost* of them, because a fixture of fifty packages
# cannot see a regression that only shows at scale: a clone that stops being
# blob-filtered still passes every behavioural check at fifty and downloads
# forty megabytes at a thousand.
#
# It is deliberately not in the pull-request gate. It generates a registry of
# 300 packages x 3 versions, and the assertion is a size *ratio*, not a
# duration, so it is stable on a shared runner -- but it writes tens of
# megabytes and belongs in the weekly job (`.github/workflows/scale.yml`).
#
# Registered by CMakeLists.txt as `oskelp.scale` (label `scale-slow`). Expects:
#   -DOSKELP_EXE=<path to the oskelp executable>
#   -DOSKEL_EXE=<path to the oskel executable>
#   -DOSKELC_EXE=<path to the oskelc executable>
#   -DWORK_DIR=<scratch directory>
#   [-DPACKAGES=<count, default 300>]

if(NOT DEFINED OSKELP_EXE OR NOT DEFINED OSKEL_EXE OR NOT DEFINED OSKELC_EXE
   OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR
    "run_oskelp_scale_case.cmake requires OSKELP_EXE, OSKEL_EXE, OSKELC_EXE "
    "and WORK_DIR")
endif()
if(NOT DEFINED PACKAGES)
  set(PACKAGES 300)
endif()

if(NOT EXISTS "${OSKELP_EXE}")
  message(FATAL_ERROR "oskelp executable not found: ${OSKELP_EXE}")
endif()

set(ENV{OSKEL} "${OSKEL_EXE}")
set(ENV{OSKELC} "${OSKELC_EXE}")

find_program(GIT_EXECUTABLE git)
if(NOT GIT_EXECUTABLE)
  message(STATUS "skipping the registry scale fixture: git is not on PATH")
  return()
endif()
set(ENV{GIT} "${GIT_EXECUTABLE}")

execute_process(COMMAND "${GIT_EXECUTABLE}" --version
  RESULT_VARIABLE git_probe_exit OUTPUT_VARIABLE git_version ERROR_QUIET)
string(REGEX MATCH "([0-9]+)\\.([0-9]+)" git_version_match "${git_version}")
if(NOT git_version_match OR CMAKE_MATCH_1 LESS 2
   OR (CMAKE_MATCH_1 EQUAL 2 AND CMAKE_MATCH_2 LESS 25))
  message(STATUS "skipping the registry scale fixture: git ${git_version} has no sparse-checkout")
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

function(git_in directory)
  execute_process(COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${directory}"
    RESULT_VARIABLE git_exit OUTPUT_VARIABLE git_out ERROR_VARIABLE git_err)
  if(NOT git_exit EQUAL 0)
    message(FATAL_ERROR "git ${ARGN} failed in ${directory} (exit ${git_exit})\n${git_err}")
  endif()
endfunction()

function(git_out_of directory out_var)
  execute_process(COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${directory}"
    RESULT_VARIABLE git_exit OUTPUT_VARIABLE git_out ERROR_QUIET)
  if(NOT git_exit EQUAL 0)
    message(FATAL_ERROR "git ${ARGN} failed in ${directory}")
  endif()
  string(STRIP "${git_out}" git_out)
  set(${out_var} "${git_out}" PARENT_SCOPE)
endfunction()

# The packed size of a checkout, in KiB, and how many objects it holds.
function(pack_size directory out_var)
  git_out_of("${directory}" counts count-objects -v)
  if(NOT counts MATCHES "size-pack: ([0-9]+)")
    message(FATAL_ERROR "cannot read the pack size of ${directory}:\n${counts}")
  endif()
  set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

function(object_count directory out_var)
  git_out_of("${directory}" counts count-objects -v)
  if(NOT counts MATCHES "in-pack: ([0-9]+)")
    message(FATAL_ERROR "cannot read the object count of ${directory}:\n${counts}")
  endif()
  set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# The bytes of a working tree. `file(GLOB_RECURSE)` does not descend into a
# name beginning with a dot, so `.git` is excluded and the count is the content
# a checkout wrote.
function(tree_bytes root out_var)
  file(GLOB_RECURSE entries "${root}/*")
  set(total 0)
  foreach(entry IN LISTS entries)
    if(NOT IS_DIRECTORY "${entry}")
      file(SIZE "${entry}" bytes)
      math(EXPR total "${total} + ${bytes}")
    endif()
  endforeach()
  set(${out_var} ${total} PARENT_SCOPE)
endfunction()

set(git_identity -c user.name=oskel -c user.email=oskel@example.com)

if(WIN32)
  set(REGISTRY_URL "file:///${WORK_DIR}/registry")
else()
  set(REGISTRY_URL "file://${WORK_DIR}/registry")
endif()

# --- A registry of PACKAGES packages x 3 versions ------------------------------
set(REGISTRY "${WORK_DIR}/registry")
string(REPEAT "fn pad(): int {\n  return 0;\n}\n" 2000 padding)
foreach(index RANGE 1 ${PACKAGES})
  if(index LESS 10)
    set(name "pkg00${index}")
  elseif(index LESS 100)
    set(name "pkg0${index}")
  else()
    set(name "pkg${index}")
  endif()
  foreach(version 1.0.0 1.1.0 2.0.0)
    file(MAKE_DIRECTORY "${REGISTRY}/${name}/${version}/src/${name}")
    file(WRITE "${REGISTRY}/${name}/${version}/oskel.toml"
"[package]
name = \"${name}\"
version = \"${version}\"
entry = \"src/${name}/main.oskl\"

[dependencies]
")
    file(WRITE "${REGISTRY}/${name}/${version}/src/${name}/main.oskl"
"fn label(): string {
  return \"${name} ${version}\";
}

${padding}
fn main(): void {
  print(label());
}
")
  endforeach()
endforeach()

git_in("${REGISTRY}" init --quiet)
# A local `file://` server ignores `--filter` unless it is told to serve it, and
# refuses an unadvertised commit unless it is told to allow it. GitHub does both,
# so the fixture configures its own server to behave like the one a user clones.
git_in("${REGISTRY}" config uploadpack.allowFilter true)
git_in("${REGISTRY}" config uploadpack.allowAnySHA1InWant true)
git_in("${REGISTRY}" add -A)
git_in("${REGISTRY}" ${git_identity} commit --quiet -m "publish the registry")

# The baseline is what the old clone downloaded: the packed size of the whole
# tree, and the size of the working tree it wrote. A clone that loses the filter
# downloads the pack; one that loses the sparse checkout writes the tree.
git_in("${REGISTRY}" gc --quiet)
pack_size("${REGISTRY}" baseline_pack)
object_count("${REGISTRY}" baseline_objects)
tree_bytes("${REGISTRY}" baseline_bytes)

# --- The sparse clone ----------------------------------------------------------
run_oskelp("${WORK_DIR}" new consumer)
require_success("oskelp new consumer")
set(PROJECT "${WORK_DIR}/consumer")
set(ENV{OSKEL_REGISTRY} "${REGISTRY_URL}")

string(TIMESTAMP sparse_start "%s")
run_oskelp("${PROJECT}" search)
require_success("oskelp search")
string(TIMESTAMP sparse_end "%s")
math(EXPR sparse_seconds "${sparse_end} - ${sparse_start}")

set(search_lines "${run_out}")
string(STRIP "${search_lines}" search_lines)
string(REPLACE "\n" ";" search_lines "${search_lines}")
list(LENGTH search_lines listed_count)
if(NOT listed_count EQUAL PACKAGES)
  message(FATAL_ERROR "search listed ${listed_count} packages, expected ${PACKAGES}")
endif()

file(GLOB clone_entries "${PROJECT}/.oskel/registry/*")
set(CLONE "")
foreach(entry IN LISTS clone_entries)
  if(IS_DIRECTORY "${entry}" AND entry MATCHES "/[0-9a-f]+$")
    set(CLONE "${entry}")
  endif()
endforeach()
if(CLONE STREQUAL "")
  message(FATAL_ERROR "search did not clone the registry under .oskel/registry")
endif()

file(GLOB_RECURSE materialised "${CLONE}/*.oskl")
if(materialised)
  list(LENGTH materialised materialised_count)
  message(FATAL_ERROR
    "search materialised ${materialised_count} sources: the index must come "
    "from the tree, not the working tree")
endif()

pack_size("${CLONE}" clone_pack)
file(GLOB manifests "${CLONE}/*/*/oskel.toml")
list(LENGTH manifests manifest_count)
math(EXPR expected_manifests "${PACKAGES} * 3")
if(NOT manifest_count EQUAL expected_manifests)
  message(FATAL_ERROR
    "the sparse clone materialised ${manifest_count} manifests, expected ${expected_manifests}")
endif()

# Two assertions, because there are two halves and each can regress alone.
#
# The object count is the exact one: a blob-filtered clone holds every tree and
# manifest of the registry and *not* one source blob, so its object count is the
# full count minus one blob per published version. It does not depend on how
# well the content compresses -- a synthetic registry of repetitive files packs
# to almost nothing and would make a byte ratio meaningless.
object_count("${CLONE}" clone_objects)
math(EXPR object_ceiling "${baseline_objects} - ${expected_manifests}")
if(clone_objects GREATER object_ceiling)
  message(FATAL_ERROR
    "the sparse clone holds ${clone_objects} objects against a full "
    "${baseline_objects}, and ${expected_manifests} sources should be missing: "
    "the clone fetched package content it does not read")
endif()

# The working tree is the other half: `--sparse` is what keeps the sources off
# disk, and a clone that keeps the filter but loses the sparse checkout writes
# every package it never reads.
tree_bytes("${CLONE}" clone_bytes)
math(EXPR tree_budget "${baseline_bytes} / 4")
if(clone_bytes GREATER tree_budget)
  message(FATAL_ERROR
    "the sparse clone wrote ${clone_bytes} bytes of working tree against "
    "${baseline_bytes} for the whole registry, over the ${tree_budget} byte "
    "budget: the checkout is materialising package sources")
endif()

message(STATUS "registry:     ${PACKAGES} packages x 3 versions, ${baseline_objects} objects, ${baseline_pack} KiB, ${baseline_bytes} bytes")
message(STATUS "sparse clone: ${clone_objects} objects, ${clone_pack} KiB, ${clone_bytes} bytes, ${manifest_count} manifests, 0 sources, ${sparse_seconds}s")

# --- `add` fetches one package -------------------------------------------------
string(TIMESTAMP add_start "%s")
run_oskelp("${PROJECT}" add pkg150)
require_success("oskelp add pkg150")
string(TIMESTAMP add_end "%s")
math(EXPR add_seconds "${add_end} - ${add_start}")

file(GLOB_RECURSE added "${CLONE}/*.oskl")
if(NOT added)
  message(FATAL_ERROR "add did not materialise any source")
endif()
foreach(source IN LISTS added)
  if(NOT source MATCHES "pkg150/2\\.0\\.0/")
    message(FATAL_ERROR "add materialised '${source}', which it did not select")
  endif()
endforeach()
list(LENGTH added added_count)
message(STATUS "add pkg150:   ${added_count} sources in ${add_seconds}s")

# --- `update` refreshes incrementally ------------------------------------------
file(MAKE_DIRECTORY "${REGISTRY}/pkg150/2.1.0/src/pkg150")
file(WRITE "${REGISTRY}/pkg150/2.1.0/oskel.toml"
"[package]
name = \"pkg150\"
version = \"2.1.0\"
entry = \"src/pkg150/main.oskl\"

[dependencies]
")
file(WRITE "${REGISTRY}/pkg150/2.1.0/src/pkg150/main.oskl"
"fn main(): void {
  print(\"pkg150 2.1.0\");
}
")
git_in("${REGISTRY}" add -A)
git_in("${REGISTRY}" ${git_identity} commit --quiet -m "publish pkg150 2.1.0")

file(WRITE "${CLONE}/.git/oskel-marker" "the clone was reused\n")
string(TIMESTAMP update_start "%s")
run_oskelp("${PROJECT}" update)
require_success("oskelp update")
string(TIMESTAMP update_end "%s")
math(EXPR update_seconds "${update_end} - ${update_start}")
if(NOT EXISTS "${CLONE}/.git/oskel-marker")
  message(FATAL_ERROR "update recloned the registry instead of fetching it")
endif()
file(READ "${PROJECT}/oskel.lock" scale_lock)
if(NOT scale_lock MATCHES "registry\\+pkg150@2\\.1\\.0")
  message(FATAL_ERROR "update did not see the new version\n${scale_lock}")
endif()
pack_size("${CLONE}" updated_pack)
message(STATUS "update:       ${update_seconds}s, pack ${clone_pack} -> ${updated_pack} KiB")
