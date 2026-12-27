#!/usr/bin/env python3
"""Checks that what the documentation promises exists in the tree.

`docs_sections.py` guards the language reference's numbering; nothing guarded
what the documents *claim*. Five claims drifted at once: the AOT IR document
opened with "design record, no code yet" while the IR had been the default
emitter for weeks, the language reference still taught `--loose-types`, a flag
the compiler no longer accepts, its out-of-scope list still said "No generics"
while §4.6.1 documents them and `tests/92_generics.oskl` runs them, the tools
page listed nine binaries and omitted `oskelv`, and the release checklist still
named 0.6.0 while the tree said 0.7.0. The same two removed flags were also
still offered by the bash, zsh and fish completions, which this check caught.

Each check reads its answer from the file that owns it, so a document cannot
quietly disagree with the code:

  * a document that calls a subsystem unimplemented must not name one whose
    source already exists, and a feature a document lists as out of scope must
    not have a fixture (`UNIMPLEMENTED_CLAIMS`);
  * a removed flag must stay removed: teaching one sends a reader to an option
    the compiler rejects with exit 64 (`REMOVED_FLAGS`). The entry fails from
    the other side too when the flag comes back, so a stale exception cannot
    hide the next gap -- the shape `check_builtin_parity.cmake` uses. The
    backlog, the closed backlog and the changelog are records and are skipped:
    they describe a removal, they do not teach the flag;
  * every long option a fenced code block passes to an Oskel tool must be
    spelled somewhere in the tree, which is what makes a renamed or deleted
    flag visible (`documented_flags`);
  * the tools table in `docs/tools.md` must name exactly the executables the
    build installs to `bin`, and the sentence's count must match the table;
  * a release document must not hard-code a version: `include/version.h` and
    `CMakeLists.txt` own it, and a checklist that names one goes stale on the
    next bump.

Usage: python3 tests/docs_claims.py <repository root> <project version>
"""

import glob
import os
import re
import sys

# A claim of "not implemented" and the file that would make it false. The
# phrase is matched case-insensitively in the document; the marker is a path
# that exists only when the feature does.
UNIMPLEMENTED_CLAIMS = [
    ("docs/aot-ir.md", "no code yet", "src/frontend/native/ir.cpp",
     "the IR emitter is the default backend"),
    ("docs/language.md", "No generics", "tests/92_generics.oskl",
     "generics are documented in §4.6.1 and tested"),
]

# A flag that was removed, and the reason. It must appear neither in a document
# nor in the sources; if it comes back the entry is stale and has to go, which
# is what makes the list fail from both sides.
REMOVED_FLAGS = [
    ("--loose-types", "the signature rule is unconditional"),
    ("--strict-types", "the signature rule is unconditional"),
    ("// oskel: loose-types", "the signature rule is unconditional"),
]

# A target installed to `bin` that is not a tool: a shared library's Windows DLL
# lands there, and `docs/tools.md` is about executables.
LIBRARY_TARGETS = {"oskel_frontend_c"}

NUMBER_WORDS = {
    "one": 1, "two": 2, "three": 3, "four": 4, "five": 5, "six": 6,
    "seven": 7, "eight": 8, "nine": 9, "ten": 10, "eleven": 11, "twelve": 12,
}

# A fenced block's command line stops at these: everything after them belongs
# to another command, to a file the tool reads, or to the program being run.
SHELL_BREAK = {"|", "||", "&&", ";", ">", ">>", "<", "#"}
SOURCE_SUFFIXES = (".oskl", ".oskc", ".oskpkg", ".o", ".obj", ".h", ".c", ".cpp")
# Directories the test suite writes into while another test may be reading the
# tree: a fixture's `target/` is not a source file, and scanning it races with
# the test that deletes it.
GENERATED_DIRS = {"target", ".oskel", "build", "build-web", "_site", "node_modules"}

# Documents that record what happened rather than teach how to use the tree: a
# removal is described there, so a flag named in one is history, not a claim.
RECORDS = {"BACKLOG.md", "BACKLOG_CLOSED.md", "CHANGELOG.md"}

# A line that says the flag is gone is a removal note, not a lesson: a reader
# arriving from an old tutorial needs to be told the option no longer exists.
REMOVAL_MARKERS = ("removed", "no longer", "is gone", "were gone", "dropped")


def read(root, relative):
    with open(os.path.join(root, relative), encoding="utf-8") as handle:
        return handle.read()


def documents(root):
    for path in sorted(glob.glob(os.path.join(root, "docs", "**", "*.md"), recursive=True)):
        yield os.path.relpath(path, root), read(root, os.path.relpath(path, root))


def installed_tools(root):
    """Every executable the build installs to `bin`, read out of CMakeLists."""
    cmake = read(root, "CMakeLists.txt")
    names = set()
    for match in re.finditer(r"install\(\s*TARGETS\s+([^)]*)\)", cmake, re.S):
        block = match.group(1)
        if "DESTINATION bin" not in block:
            continue
        for token in block.split():
            if token in {"RUNTIME", "LIBRARY", "ARCHIVE", "DESTINATION",
                         "CONFIGURATIONS", "COMPONENT", "PERMISSIONS"}:
                break
            if "$" in token:
                # `install(TARGETS ${target} ...)` inside a helper: the call
                # sites below name the real targets.
                continue
            names.add(token)
    # An Oskel-implemented tool is installed by the helper, which takes the
    # target name as its first argument.
    for match in re.finditer(r"oskel_add_oskel_tool\(\s*(\S+)", cmake):
        names.add(match.group(1))
    # The language server's Oskel image is installed with a RENAME whose value
    # ends in `${CMAKE_EXECUTABLE_SUFFIX}`.
    for match in re.finditer(r'install\(PROGRAMS\s+[^)]*?RENAME\s+"([^"]+)"', cmake, re.S):
        names.add(re.split(r"\$\{", match.group(1))[0])
    return {name for name in names if name and name not in LIBRARY_TARGETS}


def source_text(root):
    """Every source file the tools are implemented in, as one string."""
    text = []
    for directory in ("src", "include", "tools", "packaging"):
        for path in glob.glob(os.path.join(root, directory, "**", "*"), recursive=True):
            relative = os.path.relpath(path, root)
            if any(part in GENERATED_DIRS for part in relative.split(os.sep)):
                continue
            try:
                if os.path.isdir(path) or os.path.getsize(path) > 4 * 1024 * 1024:
                    continue
                with open(path, encoding="utf-8") as handle:
                    text.append(handle.read())
            except (UnicodeDecodeError, OSError):
                continue
    return "\n".join(text)


def documented_flags(root, tools):
    """Long options a fenced block passes to an Oskel tool, with their file."""
    claims = []
    for relative, text in documents(root):
        for block in re.finditer(r"^```(\w*)\n(.*?)^```", text, re.S | re.M):
            for line in block.group(2).split("\n"):
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                tokens = line.lstrip("$ ").split()
                if not tokens:
                    continue
                tool = os.path.basename(tokens[0].lstrip("./"))
                if tool not in tools:
                    continue
                for token in tokens[1:]:
                    if token in SHELL_BREAK or token.endswith(SOURCE_SUFFIXES) or "/" in token:
                        break
                    flag = token.strip("()[]`,;.:").split("=", 1)[0]
                    if flag.startswith("--") and flag != "--":
                        claims.append((relative, tool, flag))
    return claims


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "."
    version = sys.argv[2] if len(sys.argv) > 2 else ""
    problems = []

    for relative, phrase, marker, why in UNIMPLEMENTED_CLAIMS:
        text = read(root, relative)
        if phrase.lower() in text.lower() and os.path.exists(os.path.join(root, marker)):
            problems.append(f"{relative}: says '{phrase}', but {marker} exists ({why})")

    sources = source_text(root)
    for flag, why in REMOVED_FLAGS:
        for relative, text in documents(root):
            if os.path.basename(relative) in RECORDS:
                continue
            lines = text.split("\n")
            for number, line in enumerate(lines, 1):
                if flag not in line:
                    continue
                # A wrapped sentence carries its removal note onto the next
                # line, so the window is the line and the one after it.
                window = " ".join(lines[number - 1:number + 1]).lower()
                if any(marker in window for marker in REMOVAL_MARKERS):
                    continue
                problems.append(f"{relative}:{number}: teaches '{flag}', "
                                f"which was removed ({why})")
        if flag in sources:
            problems.append(f"'{flag}' is back in the sources; drop its REMOVED_FLAGS entry ({why})")

    tools = installed_tools(root)
    if not tools:
        problems.append("CMakeLists.txt: no executable is installed to bin")
    else:
        missing = set()
        for relative, tool, flag in documented_flags(root, tools):
            if flag not in sources and flag not in missing:
                missing.add(flag)
                problems.append(f"{relative}: {tool} is shown with '{flag}', "
                                f"which no source spells")

        table = read(root, "docs/tools.md")
        listed = set(re.findall(r"^\|\s*`([^`]+)`\s*\|", table, re.M))
        for name in sorted(tools - listed):
            problems.append(f"docs/tools.md: the build installs '{name}' and the table omits it")
        for name in sorted(listed - tools):
            problems.append(f"docs/tools.md: the table lists '{name}', which the build does not install")
        sentence = re.search(r"ships (\w+) binaries", table)
        if sentence:
            word = sentence.group(1).lower()
            count = NUMBER_WORDS.get(word, -1)
            if count != len(listed):
                problems.append(f"docs/tools.md: the page says {sentence.group(1)} binaries "
                                f"and the table lists {len(listed)}")

    release = read(root, "docs/RELEASING.md")
    for match in sorted(set(re.findall(r"\b\d+\.\d+\.\d+\b", release))):
        if version and match != version:
            problems.append(f"docs/RELEASING.md: names version {match} and the tree is {version}")

    if problems:
        print("\n".join(problems))
        print(f"docs_claims: {len(problems)} problem(s)")
        return 1
    print(f"docs_claims: {len(tools)} tools, {len(UNIMPLEMENTED_CLAIMS)} completed-claim pairs, "
          f"{len(REMOVED_FLAGS)} removed flags, version {version}, all consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main())
