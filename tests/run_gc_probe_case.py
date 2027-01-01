#!/usr/bin/env python3
"""The collector's outside view: `tools/gc_probe.py` finds a live image's chunks.

The tool reads the arena footer of `include/native/entry.h` through `ptrace`, so
it is the only way to see the collector's own numbers -- a compiled image has no
symbol table and no debugger view. The case builds the sample image, samples it
while it runs, and fails when the tool cannot describe the arena: a footer
layout change that the tool did not follow shows up here instead of as a silent
"no chunks found" during a debugging session.
"""

import argparse
import os
import subprocess
import sys
import tempfile


def run(command, **kwargs):
    result = subprocess.run(command, capture_output=True, text=True, **kwargs)
    if result.returncode != 0:
        sys.stderr.write(result.stdout)
        sys.stderr.write(result.stderr)
        raise SystemExit("command failed: %s" % " ".join(command))
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oskel", required=True, help="the engine")
    parser.add_argument("--source", required=True, help="the sample program")
    parser.add_argument("--probe", required=True, help="tools/gc_probe.py")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as work:
        image = os.path.join(work, "gc_probe_sample")
        run([args.oskel, "build", args.source, "--mode", "hosted",
             "--linker", "own", "-o", image])
        output = run([sys.executable, args.probe, "--interval", "0.05",
                      "--samples", "3", image])
    print(output, end="")
    if "chunk 0" not in output:
        raise SystemExit("gc_probe: no arena chunk was found in the sample image")
    if "state live=" not in output:
        raise SystemExit("gc_probe: the collector's state block was not read")
    if "size=" not in output:
        raise SystemExit("gc_probe: a chunk line carries no size")
    return 0


if __name__ == "__main__":
    sys.exit(main())
