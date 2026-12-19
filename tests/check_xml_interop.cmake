# Runs `std.xml` against Python's `xml.etree`: the same document must produce
# the same tree, and our serialisation must parse back to it. Skipped when
# Python is absent.
find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
  message(STATUS "check_xml_interop: Python3 is absent; skipping")
  return()
endif()
execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${OSKEL_CHECK}" "${OSKEL_EXE}" "${OSKEL_SCRIPT}"
  RESULT_VARIABLE status)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "check_xml_interop: the cross-check failed")
endif()
