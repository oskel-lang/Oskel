# Merges several static archives into one. Used by the optional static UI
# bundle: the linker then sees a single `libskia_shim.a` / `skia_shim.lib` that
# already carries the Skia objects, while the system libraries stay in
# `ui_static_flags.txt`.
#
# Invoked as:
#   cmake -DARCHIVES="<a>;<b>" -DOUTPUT=<out> -P merge_static_archives.cmake

if(NOT DEFINED ARCHIVES OR NOT DEFINED OUTPUT)
  message(FATAL_ERROR "merge_static_archives: ARCHIVES and OUTPUT are required")
endif()

if(NOT CMAKE_AR)
  set(CMAKE_AR ar)
endif()

if(WIN32)
  # `CMAKE_AR` is `lib.exe` under MSVC; the archive names are positional.
  execute_process(
    COMMAND "${CMAKE_AR}" /NOLOGO "/OUT:${OUTPUT}" ${ARCHIVES}
    RESULT_VARIABLE _status)
elseif(APPLE)
  execute_process(
    COMMAND libtool -static -o "${OUTPUT}" ${ARCHIVES}
    RESULT_VARIABLE _status)
else()
  set(_mri "${OUTPUT}.mri")
  file(WRITE "${_mri}" "CREATE ${OUTPUT}\n")
  foreach(_archive IN LISTS ARCHIVES)
    file(APPEND "${_mri}" "ADDLIB ${_archive}\n")
  endforeach()
  file(APPEND "${_mri}" "SAVE\nEND\n")
  execute_process(
    COMMAND "${CMAKE_AR}" -M
    INPUT_FILE "${_mri}"
    RESULT_VARIABLE _status)
  file(REMOVE "${_mri}")
endif()

if(NOT _status EQUAL 0)
  message(FATAL_ERROR "merge_static_archives: failed to write ${OUTPUT}")
endif()
