"""Cross-check `std.tar` against Python's `tarfile`: our archives must read
there, and its archives must read here."""
import io
import subprocess
import sys
import tarfile

OSKEL, OURS, THEIRS = sys.argv[1], sys.argv[2], sys.argv[3]
TEXT = ("The quick brown fox jumps over the lazy dog. " * 60).encode()


def run(script, stdin=None):
    return subprocess.run([OSKEL, script], input=stdin, capture_output=True, check=True)


ours = {}
for line in run(OURS).stdout.decode().splitlines():
    key, _, payload = line.partition(":")
    ours[key] = bytes.fromhex(payload)

with tarfile.open(fileobj=io.BytesIO(ours["basic"])) as archive:
    members = {m.name: m for m in archive.getmembers()}
    assert set(members) == {"text.txt", "raw.bin", "empty.txt", "dir",
                            "dir/nested.txt"}, sorted(members)
    assert archive.extractfile("text.txt").read() == TEXT
    assert archive.extractfile("raw.bin").read() == bytes([0, 1, 2, 250, 251, 252])
    assert archive.extractfile("empty.txt").read() == b""
    assert archive.extractfile("dir/nested.txt").read() == b"nested"
    assert members["dir"].isdir()

with tarfile.open(fileobj=io.BytesIO(ours["utf8"])) as archive:
    assert archive.getnames() == ["dir/ñandú.txt"], archive.getnames()
    assert archive.extractfile("dir/ñandú.txt").read() == "acentos".encode()

with tarfile.open(fileobj=io.BytesIO(ours["long"])) as archive:
    long_name = "dir/" + "x" * 120 + "/file.txt"
    very_long = "a/" + "y" * 140 + "/" + "z" * 140 + "/deep.txt"
    assert set(archive.getnames()) == {long_name, very_long}, archive.getnames()
    assert archive.extractfile(long_name).read() == b"long path"
    assert archive.extractfile(very_long).read() == b"very long"

with tarfile.open(fileobj=io.BytesIO(ours["empty"])) as archive:
    assert archive.getnames() == []


def build(fmt, entries):
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w", format=fmt) as archive:
        for name, data, kind in entries:
            info = tarfile.TarInfo(name)
            info.mtime = 1700000000
            if kind == "dir":
                info.type = tarfile.DIRTYPE
                info.mode = 0o755
                archive.addfile(info)
            elif kind == "symlink":
                info.type = tarfile.SYMTYPE
                info.linkname = data.decode()
                archive.addfile(info)
            else:
                info.size = len(data)
                info.mode = 0o644
                archive.addfile(info, io.BytesIO(data))
    return buffer.getvalue()


LONG = "dir/" + "q" * 120 + "/long.txt"
cases = {
    "pax": build(tarfile.PAX_FORMAT, [("hello.txt", TEXT, "file"),
                                     ("dir", b"", "dir"),
                                     ("dir/ñandú.txt", "acentos".encode(), "file"),
                                     (LONG, b"long path", "file"),
                                     ("link.txt", b"hello.txt", "symlink"),
                                     ("empty.txt", b"", "file")]),
    "gnu": build(tarfile.GNU_FORMAT, [("g/" + "n" * 130 + "/f.txt", b"gnu!", "file"),
                                      ("plain.txt", b"hi", "file")]),
    "ustar": build(tarfile.USTAR_FORMAT, [("a.txt", b"abc", "file")]),
}
stdin = "".join("%s:%s\n" % (k, v.hex()) for k, v in cases.items())
results = {}
for line in run(THEIRS, stdin.encode()).stdout.decode().splitlines():
    name, _, rest = line.partition(":")
    status, _, payload = rest.partition(":")
    results[name] = (status, payload)

expected = {
    "pax": {"hello.txt": TEXT, "dir/": b"", "dir/ñandú.txt": "acentos".encode(),
            LONG: b"long path", "link.txt": b"", "empty.txt": b""},
    "gnu": {"g/" + "n" * 130 + "/f.txt": b"gnu!", "plain.txt": b"hi"},
    "ustar": {"a.txt": b"abc"},
}
for name, entries in expected.items():
    status, payload = results[name]
    assert status == "ok", (name, results[name])
    got = dict(part.split("=", 1) for part in payload.split(";"))
    assert set(got) == set(entries), (name, sorted(got), sorted(entries))
    for entry, data in entries.items():
        assert bytes.fromhex(got[entry]) == data, (name, entry)
print("tar interop ok")
