#!/usr/bin/env python3
"""Check the argument count of every `runImage`/`runImageFailure` call.

`tests/arm64_runtime_test.cpp` compiles its execution half only on an Apple
Silicon host, so a call that loses its description argument is a build error on
one runner out of eight. That is how a `runImage` call whose `what` string was
glued into the expected-output literal chain shipped: the expected text stayed
right and the call was one argument short. This check reads the source instead
of compiling it, so every platform sees the mistake.

Prints nothing when it passes and names the line when it does not.
"""

import sys

# `runImageFailure` takes an optional fifth argument that makes the expected
# text a prefix instead of a substring (the source-position tests match the
# start of the report), so its accepted counts are a set, not one number.
CALLS = {"runImage": {3}, "runImageFailure": {4, 5}}


def calls(path):
    """Yields (line, name, argument count) for every call outside comments."""
    text = open(path, encoding="utf-8").read()
    i = 0
    line = 1
    in_string = False
    escaped = False
    in_line_comment = False
    in_block_comment = False
    n = len(text)
    while i < n:
        c = text[i]
        if c == "\n":
            line += 1
            in_line_comment = False
            i += 1
            continue
        if in_line_comment:
            i += 1
            continue
        if in_block_comment:
            if text.startswith("*/", i):
                in_block_comment = False
                i += 2
                continue
            i += 1
            continue
        if in_string:
            if escaped:
                escaped = False
            elif c == "\\":
                escaped = True
            elif c == '"':
                in_string = False
            i += 1
            continue
        if text.startswith("//", i):
            in_line_comment = True
            i += 2
            continue
        if text.startswith("/*", i):
            in_block_comment = True
            i += 2
            continue
        if c == '"':
            in_string = True
            i += 1
            continue
        for name in CALLS:
            if not text.startswith(name, i):
                continue
            before = text[i - 1] if i else " "
            if before.isalnum() or before == "_":
                continue
            j = i + len(name)
            while j < n and text[j] in " \t":
                j += 1
            if j >= n or text[j] != "(":
                continue
            start = j
            depth = 0
            commas = 0
            while j < n:
                d = text[j]
                if d == '"':
                    j += 1
                    while j < n:
                        if text[j] == "\\":
                            j += 2
                            continue
                        if text[j] == '"':
                            break
                        j += 1
                elif d == "(":
                    depth += 1
                elif d == ")":
                    depth -= 1
                    if depth == 0:
                        break
                elif d == "," and depth == 1:
                    commas += 1
                j += 1
            yield (line, name, commas + 1, start)
            i = j + 1
            break
        else:
            i += 1


def main(argv):
    path = argv[1] if len(argv) > 1 else "tests/arm64_runtime_test.cpp"
    failures = 0
    found = 0
    for line, name, args, _ in calls(path):
        found += 1
        want = CALLS[name]
        if args not in want:
            print("%s:%d: %s takes %s arguments, got %d"
                  % (path, line, name, " or ".join(str(w) for w in sorted(want)), args))
            failures += 1
    if found == 0:
        print("%s: no runImage call found" % path)
        return 1
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
