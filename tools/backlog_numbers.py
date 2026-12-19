#!/usr/bin/env python3
"""Guard the backlog's `§N #M` numbering.

`docs/BACKLOG.md` is the active list and `docs/BACKLOG_CLOSED.md` the closed
one, and a `§N #M` reference in the tree resolves in the active list first and
in the closed index after it. That rule only holds while no number is answered
twice, so this check fails on three things:

  * a number that a section uses in both files -- the reference would resolve in
    the active list and silently point at a different closed item for whoever
    meant the closed one;
  * a number repeated *inside* one section of one file, in the same item shape
    (a closed item may legitimately have one full write-up and one index bullet);
  * a `§N #M` (or `§N item M`, `§N items A/B`) reference naming an item neither
    file has, which a renumbering sweep leaves behind.

`CHANGELOG.md` is history and is not scanned: its references are the record of
what the numbers meant when the release was cut.

Usage::

    python3 tools/backlog_numbers.py          # report and exit 1 on a problem
    python3 tools/backlog_numbers.py --check  # the same, for CTest
"""

import os
import re
import sys

ACTIVE = "docs/BACKLOG.md"
CLOSED = "docs/BACKLOG_CLOSED.md"

SECTION = re.compile(r"^#{2,3} (\d+)\.")
FULL_SHAPE = re.compile(r"^(\d+)\. \*\*")
INDEX_SHAPE = re.compile(r"^- #(\d+) \u2014")

REFERENCE = re.compile(r"\u00a7(\d+)\s+(?:items?\s*|#)(\d+(?:\s*(?:/|and|,)\s*\d+)*)")
BARE_REFERENCE = re.compile(r"BACKLOG\s+(?:section\s+(\d+)\s+)?item\s+(\d+)")

SCAN_EXTENSIONS = {".md", ".h", ".cpp", ".cmake", ".oskl", ".py", ".yml", ".yaml", ".txt"}
SKIP_DIRECTORIES = {"build", ".git", ".openhands", "node_modules", "target", ".oskel"}
SKIP_FILES = {"CHANGELOG.md"}


def read_items(path):
    """Return {section: {"full": {n: [lines]}, "index": {n: [lines]}}}."""
    sections = {}
    section = None
    with open(path, encoding="utf-8") as handle:
        for number, line in enumerate(handle, 1):
            match = SECTION.match(line)
            if match:
                section = match.group(1)
                sections.setdefault(section, {"full": {}, "index": {}})
                continue
            if line.startswith("## "):
                section = None
                continue
            if section is None:
                continue
            for shape, pattern in (("full", FULL_SHAPE), ("index", INDEX_SHAPE)):
                match = pattern.match(line)
                if match:
                    bucket = sections[section][shape]
                    bucket.setdefault(match.group(1), []).append(number)
    return sections


def numbers_of(sections):
    """Every (section, number) a file answers, in either item shape."""
    return {(section, number) for section, shapes in sections.items()
            for bucket in shapes.values() for number in bucket}


def check_shape_duplicates(path, sections, failures):
    for section, shapes in sorted(sections.items(), key=lambda item: (len(item[0]), item[0])):
        for shape, bucket in shapes.items():
            for number, lines in sorted(bucket.items(), key=lambda item: int(item[0])):
                if len(lines) > 1:
                    where = ", ".join(f"{path}:{line}" for line in lines)
                    failures.append(f"§{section} #{number} is used twice in the {shape} entries ({where})")


def scan_references(root, active, closed, failures):
    known = numbers_of(active) | numbers_of(closed)
    sections = {section for section, _ in known}
    checked = 0
    for directory, subdirectories, files in os.walk(root):
        subdirectories[:] = [name for name in subdirectories if name not in SKIP_DIRECTORIES]
        for name in files:
            if name in SKIP_FILES or os.path.splitext(name)[1] not in SCAN_EXTENSIONS:
                continue
            path = os.path.join(directory, name)
            relative = os.path.relpath(path, root)
            try:
                with open(path, encoding="utf-8") as handle:
                    lines = handle.readlines()
            except (OSError, UnicodeDecodeError):
                continue
            for number, line in enumerate(lines, 1):
                for match in REFERENCE.finditer(line):
                    section = match.group(1)
                    for target in re.split(r"\s*(?:/|and|,)\s*", match.group(2)):
                        checked += 1
                        if (section, target) not in known:
                            failures.append(f"{relative}:{number}: §{section} #{target} names no item")
                for match in BARE_REFERENCE.finditer(line):
                    section = match.group(1) or "6"
                    target = match.group(2)
                    checked += 1
                    if section not in sections:
                        failures.append(f"{relative}:{number}: §{section} #{target} names no section")
                    elif (section, target) not in known:
                        failures.append(f"{relative}:{number}: §{section} #{target} names no item")
    return checked


def main(argv):
    if argv and argv[0] not in ("--check",):
        return "backlog_numbers: unknown argument '%s'" % argv[0], 2
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.chdir(root)
    for path in (ACTIVE, CLOSED):
        if not os.path.exists(path):
            return f"backlog_numbers: {path} is missing", 2

    active = read_items(ACTIVE)
    closed = read_items(CLOSED)
    failures = []

    check_shape_duplicates(ACTIVE, active, failures)
    check_shape_duplicates(CLOSED, closed, failures)

    collisions = sorted(numbers_of(active) & numbers_of(closed),
                        key=lambda item: (int(item[0]), int(item[1])))
    for section, number in collisions:
        failures.append(f"§{section} #{number} is answered by both {ACTIVE} and {CLOSED}")

    checked = scan_references(root, active, closed, failures)

    if failures:
        for failure in failures:
            print("backlog_numbers: " + failure)
        return f"backlog_numbers: {len(failures)} problem(s)", 1

    print(f"backlog_numbers: {len(numbers_of(active))} active, "
          f"{len(numbers_of(closed))} closed, {checked} references, no collision")
    return None, 0


if __name__ == "__main__":
    message, status = main(sys.argv[1:])
    if message:
        print(message, file=sys.stderr if status else sys.stdout)
    sys.exit(status)
