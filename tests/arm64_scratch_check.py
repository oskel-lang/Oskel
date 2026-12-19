#!/usr/bin/env python3
"""Fails when an emitted arm64 helper reads x9-x17 after a call wrote them away.

`x9`-`x17` are the scratch registers the lowering uses for temporaries, and they
are caller-saved: a `bl` into the host C library (`malloc`, `snprintf`, the
runtime helpers) may clobber every one of them. A value that must survive a call
belongs in a callee-saved register (`x19`-`x28`), which each helper pushes in its
prologue.

That rule is invisible on the host that develops the backend: glibc 2.41 left
`x11` alone across `malloc`, so `emitStringIndex`/`emitStringStep` keeping a code
point's byte length there worked, and glibc 2.43 turned the same image into a
SIGSEGV on the first `s[i]`. A disassembly check is the only place the pattern
can be caught on an x86-64 runner, before the one macOS job that executes an
arm64 image.

The input is `aarch64-linux-gnu-objdump -d --no-show-raw-insn` over an object the
arm64 lowering emitted. Only the straight-line instructions after a call are
examined: control flow ends the window, so a register redefined on one branch is
not assumed redefined on another.
"""

import re
import sys

# Registers x9-x17, normalised to their 64-bit spelling.
SCRATCH = {f"x{i}" for i in range(9, 18)}

# Mnemonics whose first operand is written (and, for `ldp`, whose first two
# are). Everything else the lowering emits only reads its register operands,
# so a register it names is live.
WRITES_FIRST = {
    "abs", "adrp", "add", "adds", "and", "ands", "asr", "bic", "cinc", "cneg",
    "csel", "cset", "csinc", "csinv", "csneg", "extr", "fcvtzu", "fcvtzs",
    "fmov", "ldp", "ldpsw", "ldr", "ldrb", "ldrh", "ldrsw", "ldur", "ldurb",
    "ldurh", "ldursb", "lsl", "lsr", "madd", "mov", "movk", "movn", "movz",
    "msub", "mul", "mvn", "neg", "orr", "rev", "sdiv", "scvtf", "sub", "subs",
    "sxtb", "sxth", "sxtw", "ucvtf", "udiv", "uxtb", "uxth", "uxtw",
}

LINE = re.compile(r"^\s*([0-9a-f]+):\t(\S+)\s*(.*)$")
REGISTER = re.compile(r"\b([wx](?:[0-9]|[12][0-9]|30))\b")


def normalise(register):
    return "x" + register[1:]


def destinations(mnemonic, operands):
    if mnemonic not in WRITES_FIRST:
        return []
    parts = [normalise(part.strip()) for part in operands.split(",")]
    if mnemonic in ("ldp", "ldpsw"):
        return parts[:2]
    return parts[:1]


def check(path):
    findings = []
    call = None
    written = set()
    reported = set()
    for raw in open(path):
        match = LINE.match(raw)
        if not match:
            continue
        address, mnemonic, operands = match.group(1), match.group(2), match.group(3)
        operands = operands.split("//")[0].strip()
        registers = [normalise(register) for register in REGISTER.findall(operands)]
        writes = destinations(mnemonic, operands)
        if call is not None:
            if mnemonic in ("bl", "blr", "b", "br", "ret") or mnemonic.startswith("b."):
                call = None
            else:
                for register in registers:
                    if register in writes:
                        continue
                    if register in SCRATCH and register not in written and register not in reported:
                        reported.add(register)
                        findings.append((call, address, mnemonic, operands, register))
                written |= set(writes)
        if mnemonic in ("bl", "blr"):
            call, written, reported = address, set(), set()
    return findings


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: arm64_scratch_check.py <objdump-output>")
    findings = check(sys.argv[1])
    for call, address, mnemonic, operands, register in findings:
        print(
            f"{address}: `{mnemonic} {operands}` reads {register}, which the call at "
            f"{call} may have clobbered; keep it in a callee-saved register (x19-x28)"
        )
    if findings:
        print(f"arm64 scratch check: {len(findings)} register(s) live across a call")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
