# Checks that the shipped shell completions exist, parse, register and are
# actually installed by the Linux and macOS packaging scripts. `bash -n` is the
# only syntax check every Unix runner has; zsh and fish are not installed in CI,
# so their files are checked structurally and by the package lists.

find_program(OSKEL_BASH bash)
if(NOT OSKEL_BASH)
  message(STATUS "check_completions: bash is absent, skipping")
  return()
endif()

set(bash_completions
  "packaging/completions/oskel.bash|oskel|_oskel"
  "packaging/completions/oskelp.bash|oskelp|_oskelp"
  "packaging/completions/oskel-fmt.bash|oskel-fmt|_oskel_fmt")

foreach(entry IN LISTS bash_completions)
  string(REPLACE "|" ";" fields "${entry}")
  list(GET fields 0 relative)
  list(GET fields 1 command)
  list(GET fields 2 function)
  set(path "${ROOT}/${relative}")
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "check_completions: missing ${relative}")
  endif()

  execute_process(
    COMMAND "${OSKEL_BASH}" -n "${path}"
    RESULT_VARIABLE syntax_exit
    ERROR_VARIABLE syntax_error)
  if(NOT syntax_exit EQUAL 0)
    message(FATAL_ERROR
      "check_completions: ${relative} does not parse:\n${syntax_error}")
  endif()

  execute_process(
    COMMAND "${OSKEL_BASH}" --noprofile --norc
            -c "source '${path}'; complete -p ${command}"
    RESULT_VARIABLE register_exit
    OUTPUT_VARIABLE registered
    ERROR_VARIABLE register_error)
  if(NOT register_exit EQUAL 0 OR NOT registered MATCHES "${function}")
    message(FATAL_ERROR
      "check_completions: ${relative} did not register ${function} for "
      "${command}\n--- stdout ---\n${registered}\n--- stderr ---\n${register_error}")
  endif()
endforeach()

foreach(shell_file
    packaging/completions/_oskel
    packaging/completions/_oskelp
    packaging/completions/_oskel-fmt
    packaging/completions/oskel.fish
    packaging/completions/oskelp.fish
    packaging/completions/oskel-fmt.fish)
  if(NOT EXISTS "${ROOT}/${shell_file}")
    message(FATAL_ERROR "check_completions: missing ${shell_file}")
  endif()
endforeach()

file(READ "${ROOT}/CMakeLists.txt" cmake_text)
foreach(destination share/bash-completion/completions
                   share/zsh/site-functions
                   share/fish/vendor_completions.d)
  string(FIND "${cmake_text}" "${destination}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR
      "check_completions: CMakeLists.txt does not install ${destination}")
  endif()
endforeach()

foreach(packager
    packaging/linux/package-linux.sh
    packaging/macos/package-macos.sh)
  file(READ "${ROOT}/${packager}" text)
  if(NOT text MATCHES "completion_tools")
    message(FATAL_ERROR
      "check_completions: ${packager} does not name the completion tools")
  endif()
  foreach(pattern [=[completions/${tool}.bash]=] [=[completions/_${tool}]=]
                  [=[completions/${tool}.fish]=])
    string(FIND "${text}" "${pattern}" at)
    if(at EQUAL -1)
      message(FATAL_ERROR
        "check_completions: ${packager} does not install ${pattern}")
    endif()
  endforeach()
  execute_process(
    COMMAND "${OSKEL_BASH}" -n "${ROOT}/${packager}"
    RESULT_VARIABLE package_exit
    ERROR_VARIABLE package_error)
  if(NOT package_exit EQUAL 0)
    message(FATAL_ERROR
      "check_completions: ${packager} does not parse:\n${package_error}")
  endif()
endforeach()

message(STATUS "check_completions: the completions parse, register and ship")
