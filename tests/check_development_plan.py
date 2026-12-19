#!/usr/bin/env python3
"""Checks the numbered slices of DEVELOPMENT.md against themselves.

A slice is written `- **N.M (done) — ...**` under a `### PHASE N` heading. Two
ways the plan has drifted, both of which shipped:

  * an entry pasted at the end of a phase instead of its numeric place, so
    14.15 sat between 14.17 and 14.16 and 14.18 between 14.16 and 14.17;
  * an entry whose number belongs to another phase, which happens when a block
    is moved between chapters.

Every entry under one phase must therefore be numbered for that phase, unique,
and in non-decreasing order. `N.Ma`/`N.Mb` sort after `N.M` in suffix order.

Prints nothing when it passes and names both entries when it does not.

Usage: python3 tests/check_development_plan.py [DEVELOPMENT.md]
"""

import re
import sys

PHASE = re.compile(r"^### PHASE (\d+)\b")
SLICE = re.compile(r"^- \*\*(\d+)\.(\d+)([a-z]?) \(")


def main(argv):
    path = argv[1] if len(argv) > 1 else "DEVELOPMENT.md"
    phase = None
    seen = {}
    previous = None
    failures = 0
    entries = 0
    for line_no, line in enumerate(open(path, encoding="utf-8"), 1):
        match = PHASE.match(line)
        if match:
            phase = int(match.group(1))
            seen = {}
            previous = None
            continue
        match = SLICE.match(line)
        if not match or phase is None:
            continue
        entries += 1
        number, minor, suffix = int(match.group(1)), int(match.group(2)), match.group(3)
        spelling = "%d.%d%s" % (number, minor, suffix)
        if number != phase:
            print("%s:%d: slice %s sits under PHASE %d"
                  % (path, line_no, spelling, phase))
            failures += 1
            continue
        if spelling in seen:
            print("%s:%d: slice %s is also declared at line %d"
                  % (path, line_no, spelling, seen[spelling]))
            failures += 1
            continue
        seen[spelling] = line_no
        order = (number, minor, suffix)
        if previous is not None and order < previous[0]:
            print("%s:%d: slice %s follows %s at line %d"
                  % (path, line_no, spelling, previous[1], previous[2]))
            failures += 1
        previous = (order, spelling, line_no)
    if entries == 0:
        print("%s: no numbered slice found" % path)
        return 1
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
