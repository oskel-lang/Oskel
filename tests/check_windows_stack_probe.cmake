# A Windows thread stack grows only when the guard page is touched, so a frame
# larger than one page must touch each page on the way down: a `sub rsp, N` that
# jumps over the guard page makes the body's first store land in an uncommitted
# page and the image dies with `0xC0000005`. The slot form gives every IR value
# its own 16-byte slot, so a fixture's frame reaches tens of kilobytes -- 41 416
# bytes for `67_std_bytes` -- and the Windows job failed twenty-seven fixtures
# with an empty stdout while Linux and macOS ran the same images.
#
# `CodeGen::subRsp` emits `sub rsp, 4096` plus `mov byte [rsp], 0` per page for a
# Windows destination, and one subtraction for every other destination. Both
# halves are asserted here, from the image's own bytes, so no Windows machine and
# no disassembler are needed.
if(NOT OSKEL_EXE)
  message(FATAL_ERROR "OSKEL_EXE not set")
endif()
if(NOT OSKEL_SCRIPT)
  message(FATAL_ERROR "OSKEL_SCRIPT not set")
endif()

# `sub rsp, 4096` (48 81 EC 00 10 00 00) followed by `mov byte [rsp], 0`
# (C6 04 24 00), the sequence the probe writes once per page.
set(probe "4881ec00100000c6042400")

file(REMOVE "stack_probe.exe" "stack_probe.elf")
execute_process(
  COMMAND "${OSKEL_EXE}" build --target x86_64-windows-win64 -o "stack_probe.exe"
          "${OSKEL_SCRIPT}"
  RESULT_VARIABLE win_rc OUTPUT_VARIABLE win_out ERROR_VARIABLE win_err)
if(NOT win_rc EQUAL 0)
  message(FATAL_ERROR "the Windows image did not build (${win_rc}):\n${win_err}")
endif()
file(READ "stack_probe.exe" win_hex HEX)
string(FIND "${win_hex}" "${probe}" win_pos)
if(win_pos EQUAL -1)
  message(FATAL_ERROR
    "the Windows image of ${OSKEL_SCRIPT} has no stack probe: a frame past one "
    "page would jump the guard page and fault with 0xC0000005")
endif()

# The destination has to be named: a bare `oskel build` defaults to the *host*,
# so on the Windows runner the "Linux image" was a second PE image and the probe
# it is supposed to lack was there.
execute_process(
  COMMAND "${OSKEL_EXE}" build --target x86_64-linux-sysv -o "stack_probe.elf"
          "${OSKEL_SCRIPT}"
  RESULT_VARIABLE elf_rc OUTPUT_VARIABLE elf_out ERROR_VARIABLE elf_err)
if(NOT elf_rc EQUAL 0)
  message(FATAL_ERROR "the Linux image did not build (${elf_rc}):\n${elf_err}")
endif()
file(READ "stack_probe.elf" elf_hex HEX)
string(FIND "${elf_hex}" "${probe}" elf_pos)
if(NOT elf_pos EQUAL -1)
  message(FATAL_ERROR
    "the Linux image of ${OSKEL_SCRIPT} carries a stack probe: only a Windows "
    "destination grows its stack on the guard page, and every other image must "
    "keep its bytes")
endif()
