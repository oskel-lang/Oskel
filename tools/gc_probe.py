#!/usr/bin/env python3
"""Inspect the arena collector of a running AOT image (BACKLOG §6 #82).

A compiled Oskel program has no symbol table the debugger can read, but every
arena chunk carries a footer at its end and every footer names the chunk's base,
its length and the collector's state block. This walks what is mapped in
`/proc/<pid>/maps`, finds the chunks by their footer, and prints the numbers the
collector keeps -- so a collection that spins, or a chunk that grows without
bound, is visible from outside instead of guessed at.

Usage:
    tools/gc_probe.py <command> [args...]   # run it, sample it, report
    tools/gc_probe.py --pid <pid>           # one sample of a live process
    tools/gc_probe.py --interval 0.05 ...   # sampling period (default 0.5 s)

Every sample prints one line per chunk (size, used, free-top, live blocks, freed
blocks) and the state block's own counters. It is a development tool, not part
of the suite: it needs `ptrace` on Linux and the footer layout of
`include/native/entry.h`.
"""

import argparse
import os
import struct
import sys
import time

PTRACE_ATTACH = 16
PTRACE_DETACH = 17
PTRACE_PEEKDATA = 2

FOOTER_SIZE = 64
(FOOTER_BASE, FOOTER_LENGTH, FOOTER_PREV, FOOTER_LIMIT, FOOTER_FREE_TOP,
 FOOTER_TOP, FOOTER_PAGE_MAP, FOOTER_STATE) = (0, 8, 16, 24, 32, 40, 48, 56)
FIRST_OFFSET = 16
(STATE_HEAD, STATE_STACK_TOP, STATE_LIVE, STATE_THREADS, STATE_COLLECTING,
 STATE_LARGE, STATE_FREED) = (0, 8, 16, 24, 32, 48, 56)


class Probe:
    def __init__(self, pid):
        self.pid = pid
        self.libc = None
        self.copy = None
        try:
            import ctypes
            self.libc = ctypes.CDLL("libc.so.6", use_errno=True)
            # The prototypes matter: without them ctypes passes the address as a
            # 32-bit C int and every read above 4 GiB asks for the wrong word.
            self.libc.ptrace.restype = ctypes.c_long
            self.libc.ptrace.argtypes = [ctypes.c_ulong, ctypes.c_long,
                                         ctypes.c_void_p, ctypes.c_void_p]
            self.ctypes = ctypes

            class Iovec(ctypes.Structure):
                _fields_ = [("iov_base", ctypes.c_void_p), ("iov_len", ctypes.c_size_t)]

            self.Iovec = Iovec
            try:
                self.copy = self.libc.process_vm_readv
                self.copy.restype = ctypes.c_ssize_t
                self.copy.argtypes = [ctypes.c_int, ctypes.POINTER(Iovec), ctypes.c_ulong,
                                      ctypes.POINTER(Iovec), ctypes.c_ulong, ctypes.c_ulong]
            except AttributeError:
                self.copy = None
        except OSError:
            self.libc = None

    def _ptrace(self, request, addr=0, data=0):
        if self.libc is None:
            raise RuntimeError("gc_probe needs libc's ptrace")
        self.ctypes.set_errno(0)
        out = self.libc.ptrace(request, self.pid, addr, data)
        if out == -1 and request in (PTRACE_ATTACH, PTRACE_DETACH):
            err = self.ctypes.get_errno()
            if err:
                raise OSError(err, os.strerror(err))
        return out

    def attach(self):
        self._ptrace(PTRACE_ATTACH)
        os.waitpid(self.pid, 0)

    def detach(self):
        self._ptrace(PTRACE_DETACH)

    def read(self, addr, size):
        """Reads `size` bytes of the tracee's memory.

        `process_vm_readv` copies in bulk; `PTRACE_PEEKDATA` is the per-word
        fallback for a kernel that refuses it. The bulk path matters: a chunk's
        footer is not page-aligned (its length is the *requested* size), so
        finding one means scanning, and word-by-word ptrace over a few megabytes
        is thousands of context switches.
        """
        if self.copy is not None:
            ctypes = self.ctypes
            buffer = ctypes.create_string_buffer(size)
            iov = self.Iovec(ctypes.cast(buffer, ctypes.c_void_p), size)
            remote = self.Iovec(ctypes.c_void_p(addr), size)
            got = self.copy(self.pid, ctypes.byref(iov), 1, ctypes.byref(remote), 1, 0)
            if got == size:
                return buffer.raw
        out = bytearray()
        while size > 0:
            word = self._ptrace(PTRACE_PEEKDATA, addr + len(out))
            if word < 0:
                word += 1 << 64
            chunk = struct.pack("<Q", word)
            take = 8 if size >= 8 else size
            out += chunk[:take]
            size -= take
        return bytes(out)

    def read_u64(self, addr):
        return struct.unpack("<Q", self.read(addr, 8))[0]


def writable_anonymous_regions(pid):
    regions = []
    with open("/proc/%d/maps" % pid) as handle:
        for line in handle:
            parts = line.split()
            if len(parts) < 2 or "rw" not in parts[1]:
                continue
            # An arena chunk is anonymous private memory. A hosted image
            # allocates its chunks with `malloc`, so they live in `[heap]`,
            # which `/proc/maps` names; a file-backed mapping is never one.
            if len(parts) >= 6 and "/" in parts[5]:
                continue
            begin, end = parts[0].split("-")
            regions.append((int(begin, 16), int(end, 16)))
    return regions


def footer_at(probe, addr):
    """Reads a footer candidate and keeps it if it describes a chunk ending here."""
    try:
        values = struct.unpack("<8Q", probe.read(addr, FOOTER_SIZE))
    except OSError:
        return None
    base, length, prev, limit, freeTop, top, pageMap, state = values
    # A hosted image's chunk comes from `malloc`, whose large requests are their
    # own mapping with a 16-byte header, so `base` is only eight-byte aligned.
    if base % 8 or length % 8 or length < 4096:
        return None
    if base + length != addr + FOOTER_SIZE:
        return None
    return {
        "footer": addr,
        "base": base,
        "length": length,
        "prev": prev,
        "limit": limit,
        "freeTop": freeTop,
        "top": top,
        "pageMap": pageMap,
        "state": state,
    }


def scan_for_footer(probe, begin, end, limit_bytes=64 << 20):
    """Scans a region for a chunk footer, eight bytes at a time."""
    size = min(end - begin, limit_bytes)
    try:
        blob = probe.read(begin, size)
    except OSError:
        return None
    for at in range(0, size - FOOTER_SIZE, 8):
        base, length = struct.unpack_from("<2Q", blob, at)
        if base % 8 or length % 8 or length < 4096:
            continue
        if base + length != begin + at + FOOTER_SIZE:
            continue
        return footer_at(probe, begin + at)
    return None


def find_chunk(probe, begin, end):
    return scan_for_footer(probe, begin, end)


def chunk_chain(probe, state, limit=256):
    """The collector's chunk list: `head` at `state`, chained through `prev`."""
    chunks = []
    node = probe.read_u64(state + STATE_HEAD)
    seen = set()
    while node and node not in seen and len(chunks) < limit:
        seen.add(node)
        found = footer_at(probe, node)
        if not found:
            break
        chunks.append(found)
        node = found["prev"]
    return chunks


def walk_blocks(probe, chunk, limit_bytes=4 << 20):
    """Counts the blocks in `chunk` between the first offset and its high-water.

    The walk is the collector's own: a block header is `size | mark`, the block
    runs `8 + size` bytes, and a broken header ends the walk -- which is what the
    sweep does, so the numbers agree with the collector's.
    """
    live = 0
    freed = 0
    first = chunk["base"] + FIRST_OFFSET
    at = first
    top = chunk["top"]
    while at < top and at - first < limit_bytes:
        header = probe.read_u64(at)
        size = header & ~7
        if size < 8:
            break
        end = at + 8 + size
        if end > top:
            break
        if header & 1:
            live += 1
        else:
            freed += 1
        at = end
    return live, freed


def sample(probe, pid, blocks, walk_bytes=4 << 20):
    chunks = []
    states = []
    for begin, end in writable_anonymous_regions(pid):
        found = find_chunk(probe, begin, end)
        if not found or not found["state"] or found["state"] in states:
            continue
        states.append(found["state"])
        chunks += chunk_chain(probe, found["state"])
    lines = []
    for index, chunk in enumerate(chunks):
        live, freed = walk_blocks(probe, chunk, walk_bytes) if blocks else (0, 0)
        lines.append(
            "chunk %d base=%#x size=%d used=%d limit=%d freeTop=%d%s"
            % (
                index,
                chunk["base"],
                chunk["length"],
                max(0, chunk["top"] - chunk["base"]),
                max(0, chunk["pageMap"] - chunk["base"]),
                max(0, chunk["freeTop"] - chunk["base"]),
                (" blocks=%d/%d" % (live, freed)) if blocks else "",
            )
        )
    for state in states:
        try:
            values = probe.read(state, 64)
        except OSError:
            continue
        (head, stackTop, liveBytes, threads, collecting, _pad, large,
         freed) = struct.unpack("<8Q", values)
        lines.append(
            "state live=%d freed=%d large=%d threads=%d collecting=%d chunks=%d"
            % (liveBytes, freed, large, threads, collecting, len(chunks))
        )
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", nargs=argparse.REMAINDER, help="the image to run")
    parser.add_argument("--pid", type=int, help="sample a live process instead")
    parser.add_argument("--interval", type=float, default=0.5,
                        help="seconds between samples (default 0.5)")
    parser.add_argument("--samples", type=int, default=0,
                        help="stop after N samples (default: until the program exits)")
    parser.add_argument("--blocks", action="store_true",
                        help="walk each chunk's blocks (slower, and the walk is the "
                             "collector's own)")
    parser.add_argument("--walk-mb", type=int, default=4,
                        help="megabytes of each chunk the block walk covers (default 4)")
    args = parser.parse_args()

    if args.pid:
        probe = Probe(args.pid)
        probe.attach()
        try:
            for line in sample(probe, args.pid, args.blocks, args.walk_mb << 20):
                print(line)
        finally:
            probe.detach()
        return 0

    if not args.command:
        parser.error("a command or --pid is required")
    pid = os.fork()
    if pid == 0:
        try:
            os.execvp(args.command[0], args.command)
        finally:
            os._exit(127)
    status = 0
    taken = 0
    while True:
        done, wait_status = os.waitpid(pid, os.WNOHANG)
        if done:
            status = os.waitstatus_to_exitcode(wait_status)
            break
        probe = Probe(pid)
        try:
            probe.attach()
        except OSError:
            time.sleep(args.interval / 10)
            continue
        try:
            lines = sample(probe, pid, args.blocks, args.walk_mb << 20)
        finally:
            probe.detach()
        taken += 1
        print("--- sample %d" % taken)
        for line in lines:
            print(line)
        sys.stdout.flush()
        if args.samples and taken >= args.samples:
            break
        time.sleep(args.interval)
    return status


if __name__ == "__main__":
    sys.exit(main())
