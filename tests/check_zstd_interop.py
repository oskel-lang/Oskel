"""Cross-check `std.zstd` against Python's `zstandard`, the reference
implementation: our frames must decode there, and its frames must decode here
(or be refused by name while compressed blocks are not implemented)."""
import os
import subprocess
import sys
import zstandard

OSKEL, OURS, THEIRS = sys.argv[1], sys.argv[2], sys.argv[3]
TEXT = ("The quick brown fox jumps over the lazy dog. " * 60).encode()


def run(script, stdin=None):
    return subprocess.run([OSKEL, script], input=stdin, capture_output=True, check=True)


ours = {}
for line in run(OURS).stdout.decode().splitlines():
    key, _, payload = line.partition(":")
    ours[key] = bytes.fromhex(payload)

d = zstandard.ZstdDecompressor()
assert d.decompress(ours["text"]) == TEXT
assert d.decompress(ours["empty"]) == b""
assert d.decompress(ours["zeros"]) == b"\x07" * 5000
assert d.decompress(ours["bytes"]) == bytes(range(256))

# A tree whose alphabet runs past symbol 128 is described by FSE-coded
# weights, the path no level-1 frame below reaches. The skewed payload is the
# one that exposed a reader assembling the weights' bits low-first.
import random

WIDE = bytes(random.Random(7).choices(range(256), weights=[200] * 20 + [1] * 236, k=6000))

# A uniform alphabet just past 128 symbols is the shape whose weight walk runs
# off the end of its stream: the decoder used to stop at the buffer start and
# build a tree short by seven symbols, which decoded wrong bytes silently.
WIDE_N = {}
for _n in (128, 129, 130, 135, 140, 150):
    random.seed(11)
    WIDE_N[_n] = bytes(random.randrange(_n) for _ in range(4000))

c = zstandard.ZstdCompressor(level=1, write_checksum=True, write_content_size=True)
random = os.urandom(8192)
other = os.urandom(4096)
cases = {
    "raw": c.compress(random),
    "skip": b"\x50\x2a\x4d\x18" + (3).to_bytes(4, "little") + b"abc" + c.compress(other),
    "concat": c.compress(random) + c.compress(other),
}
compressed = c.compress(TEXT)
wide = zstandard.ZstdCompressor(level=19).compress(WIDE)
stdin = "".join("%s:%s\n" % (k, v.hex()) for k, v in cases.items())
stdin += "text:%s\n" % compressed.hex()
stdin += "wide:%s\n" % wide.hex()
for n, payload in WIDE_N.items():
    stdin += "n%d:%s\n" % (n, zstandard.ZstdCompressor(level=19).compress(payload).hex())
out = run(THEIRS, stdin.encode()).stdout.decode().splitlines()
results = {}
for line in out:
    name, _, rest = line.partition(":")
    status, _, payload = rest.partition(":")
    results[name] = (status, payload)

expected = {
    "raw": random,
    "skip": other,
    "concat": random + other,
}
for name, payload in expected.items():
    status, value = results[name]
    assert status == "ok", (name, results[name])
    assert bytes.fromhex(value) == payload, name
status, value = results["text"]
assert status == "ok", results["text"]
assert bytes.fromhex(value) == TEXT
status, value = results["wide"]
assert status == "ok", results["wide"]
assert bytes.fromhex(value) == WIDE
for n, payload in WIDE_N.items():
    status, value = results["n%d" % n]
    assert status == "ok", ("n%d" % n, results["n%d" % n])
    assert bytes.fromhex(value) == payload, "n%d" % n
print("zstd interop ok")
