"""Cross-check the `std.zstd` encoder against Python's `zstandard`: every frame
must decode there to the exact input, and the compressible inputs must shrink."""
import random
import subprocess
import sys

import zstandard

OSKEL, SCRIPT = sys.argv[1], sys.argv[2]

TEXT = ("The quick brown fox jumps over the lazy dog. Pack my box with five dozen "
        "liquor jugs. " * 60).encode()
random.seed(7)
cases = {
    "text": TEXT,
    "utf8": ("añandú, 日本語, пример, café — " * 40).encode(),
    "empty": b"",
    "one": b"z",
    "short": b"abc",
    "run": b"a" * 5000,
    "four": bytes(random.randrange(4) for _ in range(8000)),
    "skew": b"a" * 4000 + b"b" * 200 + b"c" * 20 + b"d",
    "binary": bytes(range(256)) * 20,
    "block": TEXT + bytes(range(256)) + TEXT,
    "large": TEXT * 6,
}

stdin = "".join("%s:%s\n" % (name, data.hex()) for name, data in cases.items())
out = subprocess.run([OSKEL, SCRIPT], input=stdin.encode(), capture_output=True, check=True)
frames = {}
for line in out.stdout.decode().splitlines():
    name, _, payload = line.partition(":")
    frames[name] = bytes.fromhex(payload)

assert set(frames) == set(cases), sorted(set(cases) ^ set(frames))
for name, data in cases.items():
    frame = frames[name]
    assert frame[:4] == b"\x28\xb5\x2f\xfd", name
    decoded = zstandard.ZstdDecompressor().decompress(frame, max_output_size=max(len(data), 1))
    assert decoded == data, (name, len(decoded), len(data))

for name in ("text", "run", "four", "skew", "large"):
    assert len(frames[name]) < len(cases[name]), (name, len(frames[name]), len(cases[name]))
# The direct weight description names at most 129 symbols, so a literal block
# whose highest byte is above 128 stays raw: UTF-8 text costs the frame header,
# never a wrong byte.
assert len(frames["utf8"]) <= len(cases["utf8"]) + 16, len(frames["utf8"])
# A raw block costs five bytes over the payload: incompressible data must not
# grow by more than that plus the frame header.
for name in ("binary", "one", "short"):
    assert len(frames[name]) <= len(cases[name]) + 16, (name, len(frames[name]))
print("zstd encoder interop ok")
