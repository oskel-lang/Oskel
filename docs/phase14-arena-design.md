# PHASE 14 design — the AOT arena and its collector

Status: **implemented on Linux, Windows and hosted macOS.** The frame rewind,
the implicit loop mark, the explicit `arenaMark()`/`arenaRelease()` pair and the
mark-and-sweep collector all ship and are pinned by fixtures; the collector is
enabled on every target (`extras.gcStateSlot`). This page is the design record
for that work: why the arena is what it is, the rules each slice had to obey,
and the limits that are deliberate.

The code comments call the frame rewind 14.1 and the collector 14.2.
`DEVELOPMENT.md`'s PHASE 14 is the `std.mem` layer (`Buffer`/`Span`/`CString`,
the bit-cast builtins, the borrowed pointer), so this page carries the numbers
the emitted runtime uses and `DEVELOPMENT.md` remains the status of `std.mem`.

## Atomic follow-ups

Nothing in this slice is open. What a contributor may still want is a policy
decision rather than a fix:

- **Compaction.** The arena never compacts, so a program whose live set is
  large *and* whose garbage is fragmented keeps the peak of the sum of its
  chunks. Compacting would move values, and the generated code holds interior
  pointers in registers across allocations; nothing today asks for it.
- **A second root set.** The collector scans the saved registers, the stack
  down to the frame recorded at init, and the global table. A value reachable
  only from a host structure (a C callback that stored a pointer) is retained
  by the callback's own context, not by the arena, so it is out of scope.

Everything else below is the record of what landed and why.

## 1. Why a bump arena

A compiled Oskel image has no writable data segment and no allocator to call:
`_start` maps one region and the allocator is a cursor. Two registers are the
whole state (`include/native/entry.h`):

- `kAotArenaCursor` (`r13`) — the next free address, growing upward;
- `kAotArenaEnd` (`r14`) — one past the last usable byte of the *current
  chunk*.

They are callee-saved registers no helper touches, so a value survives from
`_start` through the chunk to the allocator without a global word. `r15` is the
global table base and is never written.

A chunk is not a fixed region. When an allocation no longer fits, `oskel_alloc`
calls `oskel_arena_grow`, which maps a fresh chunk (`mmap` freestanding Linux,
`VirtualAlloc` freestanding Windows, `malloc` hosted), repoints the cursor/end
pair at it and retries. A chunk is `max(request + reserve, 1 MiB, 2 * the chunk
it follows)`, so a workload that keeps outgrowing one chunk converges on a
chunk large enough for it instead of mapping the same size forever. The chunk
it leaves is abandoned — a bump region has no free — so peak memory is the sum
of the chunks, but no region size caps a program. Reserving *virtual* headroom
(`3 * request`) so that a doubling block can stay in its chunk was tried and
rejected: untouched pages cost no resident memory, but they do count against an
address-space limit, and the `oskel.build_binary_arena_release_limit` fixture —
an image run under `ulimit -v` — failed with "out of memory", with no way to
give the reservation back once it is mapped. Peak memory is the sum of the
chunks, so the fix for it is unmapping a chunk the sweep finds empty
(BACKLOG §9 item 12), not a larger reservation.

A container's block grows where it stands when it is the arena's most recent
allocation (PHASE 14.19). `oskel_block_ensure` checks three things before it
copies: the block's end is the cursor (`block + capacity * itemSize`), the size
word at `block - 8` is the block's own payload size (an array literal's items
ride in its header's allocation, where `block - 8` is the header's `items`
field), and the larger block fits the chunk. When all three hold it rewrites
the size word, bumps the cursor and answers the same pointer — no copy, and the
old block is not abandoned. Measured on `benchmarks/arrays.oskl` (200 000
`push` of an `int`): peak RSS 7.6 -> 7.1 MiB, and 14.6 -> 14.2 MiB at 400 000 —
the win is real but small, because with the tight chunk a block that doubles
usually no longer fits the chunk it is in, so the next growth still copies. The
chunk that growth abandons is what the peak is made of; unmapping it is
BACKLOG §9 item 12, and a 4-byte element is item 11.
The copy path stays for every other shape, so the two must keep agreeing: the
fixture `tests/native_build_array_growth.oskl` grows through `push`, `unshift`,
`insert`, a map's entries block and a literal whose items ride its header, and
compares the VM, the bytecode image and the IR image byte for byte. The arm64
lowering grows an array through its own `oskel_array_set`, so it keeps the copy
path; the numbers above are the x86-64 helper's.

Every chunk carries a footer at `[kAotArenaEnd]` (64 bytes the allocator never
hands out): base, mapped length, previous chunk, block limit, free-list
high-water, high-water cursor, page table and collector state. The base is what
lets a rewinding frame tell whether its mark still lies in the current chunk.

Bare metal has no page allocator and binds the grow handle to a thunk that
returns 0, so its `.bss` region stays the hard ceiling and the allocator reports
"out of memory" there, never a pointer past the segment.

## 2. The frame rewind (14.1)

A proto rewinds the cursor to its entry mark on return when nothing it
allocates can outlive the frame: it has no `SETGLOBAL`/`SETUPVAL`/`CLOSURE`/
`SETTABLE`, and every `CALL` targets a builtin that does not retain its
arguments (`kPureBuiltins` in `protoReleasesArena`). The returned value is not
part of the static decision — the epilogue compares its tag against
`AotTag::Double` and skips the rewind for a string, array, map, closure, range,
error or pointer, so a `return` of a frame-built value is never freed.

A new pure builtin belongs in that list; a builtin that stores its argument must
never be added to it, or the caller frees memory the callee still holds. A proto
that does not qualify emits byte-for-byte the same code as before: no frame
slot, no mark.

A frame that outgrows its chunk must not rewind to a mark the end register no
longer describes, or the cursor would be paired with a foreign chunk's end and
the next allocation would hand out memory past that mapping. The epilogue
therefore range-checks the mark against the **current** chunk's `[base, end)` —
read from the footer — and, when the mark is outside, keeps the chunk the frame
grew into and restarts it from its base. Never compare two chunks' bases to
decide this: `mmap` hands addresses out *downward*, so a later chunk usually
sits below the one it replaced, and a `mark >= base` test rewound into the old
chunk and mapped a fresh one on every call (a 200-call `str(bigArray)` loop
reached ~1 GB and then failed to map).

## 3. The implicit loop mark

`Compiler::arenaLoopIsEligible` wraps a `while`/`do`/`for`/`for-in` whose body
provably keeps its allocations to itself in `ARENA_MARK`/`ARENA_RELEASE`, and
emits the release at the back edge *and* once after the loop, so a `break`, the
final condition's temporaries and the exit path are handed back too.

Three rules, each a real mis-compile first:

- **Only a plain variable may be assigned, and only a scalar.** A write into a
  container can reallocate its storage above the mark while the container still
  points at it (`out[len(out)] = 0` on an array declared outside the loop), and
  an interpolated key is stored in the map (`m["k${i}"] = v`), so both escaped.
- **A loop that provably allocates nothing gets no pair.** The interpreter would
  pay two instructions per turn for garbage that does not exist, and `arith`'s
  `(acc + i) % 1000` must stay untouched.
- **The release goes after the `continue` target.** Skipping it keeps garbage
  alive; releasing *at* the target frees a value the next turn reads.

The pair is two opcodes, not calls to `arenaMark()`/`arenaRelease()`: the JIT
refuses a proto that calls anything, so calls would cost every loop its
compilation, and the interpreter would pay two global lookups per turn. The VM
answers the mark with `0` and ignores the release (it reclaims through the cycle
collector), which is why the value is never observable and the three engines
stay comparable. The AOT's mark is the real cursor and its release is one call
to `oskel_arena_rewind`, which shares the clamp with the builtin.

The analysis reads the *type* of a local (`arenaShapeOf`), so a `var` whose
initializer is a scalar is scalar; an unannotated parameter, a member read, a
ternary of two unknowns and every string are not. An **assignment** answers the
shape of the value it stores (`s = s + i * 2` is scalar), and that case is what
keeps a loop like `arith`'s free of the pair: without it every loop that
assigned anything looked like it allocated, and the `oskel_arena_rewind` call at
the back edge cost 175 ms against 12 ms for the same 20 000 000-iteration loop.
A compound operator combines both sides (`s += 1` on a string stays unknown) and
`++`/`--` answer the target.

`tests/native_build_arena_loop_scope.oskl` pairs an eligible streaming loop with
the refused shapes (a string into an outer variable, a `for` step that keeps its
value in the loop variable, an interpolated map key, a `defer`, a `push`) and
asserts the VM/AOT/WASM output is identical;
`compiler_test::testScalarAssignmentLoopHasNoArenaScope` pins the absence of the
opcodes.

## 4. The explicit scope

`arenaMark()`/`arenaRelease(mark)` and `std.mem.scoped(body)` let a block hand
its temporaries back in one store. `arenaMark` answers the cursor as an `int`,
`arenaRelease` rewinds it, and a mark outside the current chunk restarts that
chunk from its base — the epilogue's fallback, so any integer is safe to pass
and a forged mark costs a wasted chunk, never a crash.

The pair is seeded on every target and every engine: the AOT pair is two `mov`s
on `r13` with the arity/type guards, the module's cursor is its one mutable
global, and the VM has no arena at all, so its mark is `0` and its release is a
no-op. A mark is therefore **not** comparable across engines: never print one.

`std.mem.scoped` releases only when the body answered a scalar (`nil`, `bool`,
`int`, `float`, `double`), because a string or a container built inside the
block lives in the memory the release hands back; a body that raises leaves its
block unreleased, and there is no `defer` in the wrapper because WebAssembly has
no such statement.

Fixtures: `tests/native_build_arena_release.oskl` (VM/AOT parity plus the 48 MiB
ceiling, 258.8 MB → 5.2 MB on the same loop) and
`tests/native_build_wasm_arena_release.oskl` (the module, same shapes and sizes).

## 5. The collector (14.2)

The rewind is static: it frees what a frame or a loop provably drops. A value
that reaches a global, a caller's array or a later frame is beyond it, and a
streaming program that keeps one value per line grew without bound — 1M JSON
lines peaked at ~1.08 GB under `oskel build` where the VM stayed near 11 MB.

The collector is a mark-and-sweep over every chunk, reached from the existing
`oskel_alloc` failure path. That choice is the design: no new opcode, no new
token, and the JIT still compiles every proto, because a call site would have
made the allocator a `CALL` the JIT refuses.

### 5.1 Layout

- A block carries an 8-byte header: `size | mark`.
- The chunk footer holds the base, the mapped length, the previous chunk, the
  block limit (the page table starts above it), the free-list high-water, the
  high-water cursor, the page table and the state block.
- The page table maps **every page a block spans**, 8 bytes per 4 KiB page, so a
  pointer into the middle of a megabyte block resolves without a backward
  search; a page above the high-water keeps the zero that says "nothing here".
- The state block holds the chunk list, the mark-stack top, the reentrancy
  guard, the retry flag, 256 size-class heads (8-byte steps up to
  `kGcMaxSmall = 2048`, plus one large list) and the freed count.

### 5.2 The cycle

1. Dump the whole register file, scan the stack up to the root frame's
   high-water, scan the globals table, mark the state block through its own
   header and never scan it (its free lists are metadata).
2. Drain a worklist that scans each block's words conservatively.
3. Sweep: rebuild a free list per size class plus one list for the large blocks.

`oskel_alloc` retries once after a collection that freed something, and maps a
chunk otherwise, so a request larger than every freed block cannot sweep
forever. It runs only when an allocation no longer fits.

### 5.2.1 What `valgrind` reports, and why it is not a bug

The scan in step 1 is **conservative**: it reads every stack word a frame left
below the high-water and asks whether the value points into a block. A frame
does not write every slot it reserves, so the scan reads words the program never
wrote, and memcheck reports each conditional jump that range-checks one of them
as `Conditional jump or move depends on uninitialised value(s)`, with the origin
`created by a stack allocation`. A twelve-line program whose loop only allocates
reproduces it, so the record count says nothing about the program under test —
`tests/170_std_http_server.oskl` reported 36 885 of them from 8 contexts on an
image that exits 0 forty times out of forty.

So the count is not a signal, but the **origin line is**. A record whose origin
is `created by a heap allocation` at `malloc` inside the image is a real read of
never-written arena memory, and that is exactly what the AOT `Mutex`/`Channel`
64-slot table was before `b1f5847` zeroed it (BACKLOG §6 item 73, closed). The
same fixture on the same machine, with the two builds and the two origins
counted:

| build | `MALLOC_PERTURB_=42` | valgrind heap origins | stack origins |
| --- | --- | --- | --- |
| before `b1f5847` | 0/40 clean, `too many mutexes: the image holds 64` | 1 | 8 |
| after `b1f5847` | 40/40 clean | 0 | 8 |

A `valgrind` run over an AOT image is therefore worth reading only when it is
filtered to the origin line, `Invalid read`, `Invalid write` and
`definitely lost`. And `MALLOC_PERTURB_` is a blunt instrument: `42` fills a
fresh `malloc` block with `0xAA`, which is what made the un-zeroed table fail
*every* time, while `255` fills it with `0x00` — the value the free-slot scan
reads as "free" — so it made the same broken build look clean and sent an
earlier session hunting the collector. Perturbing towards a non-zero fill is
what makes a never-written-field defect reproducible.

### 5.3 The rules three rounds taught

Every line below was a crash or a silent mis-compile first. They are the reason
the collector is not "just" a mark and a sweep.

**Marking and scanning**

- `scan_block` must end a payload at `header + 8 + size`. Using `header + size`
  skipped the last word of every block, which is where an array keeps its
  `items` and a closure its last cell.
- The register dump must not pop `rax` after reading it as the answer, or the
  collector always claims to have freed something and the retry never grows.
- The worklist must bound-check **before** storing its slot: storing first
  writes one word into the saved registers, and they come back zero.
- The worklist's `rsp` save must be taken after `r13` holds the state block
  (taken before, it writes 2 KB above a full chunk's cursor, into that chunk's
  page table).
- A helper that runs after `register_chunk` must **reload the state**, because
  that call answers with `r10` pointing at the *previous chunk's footer*.
  Storing `kGcRetried` through it zeroed that chunk's `top`, the bound the mark
  phase needs, so every block in it silently became garbage.
- A clear-marks pass runs before marking: a block the previous sweep skipped
  keeps its bit, and "already marked" means "already scanned".
- Every general register is a root, because the emitted helpers keep live
  pointers in caller-saved ones across an allocation (`oskel_concat` reads its
  second operand out of `rsi` after `alloc` returns).

**Bounds and bookkeeping**

- The high-water is published from the **saved** cursor, because the cursor
  register holds the state block by then.
- The page table is **rebuilt** per collection: an entry left by an earlier one
  names a block a rewind has since overwritten.
- The high-water is only ever **raised**, never lowered: a block handed back out
  of a free list lives above a cursor that a rewind moved down, and publishing
  `top = cursor` at collection entry made the mark blind to exactly those
  blocks. A high-water outside `base + length - footer` is replaced by that
  ceiling, so a wrong value can only widen the walk (leak a block) and never
  free a live one.
- A walk that would wrap or leave the chunk stops instead of dereferencing, and
  it is bounded by the high-water, not by the chunk's block limit: a rejected
  allocation leaves its header at the cursor.
- The walks are bounded on the header too: a size below 8 or an end past the
  high-water ends that chunk's walk. A chain a rewind broke above the cursor
  therefore **leaks and never frees**, which is the right side to fail on.

**Allocation**

- The allocator must check that a block fits **before** writing its header.
  Writing it first left a phantom header at the old cursor, and the collector
  walked an abandoned chunk up to its high-water, read that size and scanned a
  block that ran off the end. Linux's `mmap` slack hid the overrun; Windows'
  `VirtualAlloc` maps exactly the requested size, so the read faulted — sixteen
  AOT fixtures died with an access violation while the VM passed.
- The retry flag has to be cleared on a free-list hit, or the program collects
  once and then grows forever (261 MB against the VM's 5 MB).
- A **zero-byte request** still needs an 8-byte block: the size class is
  `size / 8 - 1`, so zero indexed one head before the table and took whatever
  sits there as a pointer. An empty string or an empty file is exactly that
  request, which is why `118_std_fs` crashed in `testCopyFile` — its empty-file
  case, and only after the large-file case had run a collection. The clamp is
  the first thing `oskel_alloc` does now.
- The free lists store **payload** addresses, so the allocator must not add 8.

**Rewinding**

- A rewind must clamp to the **block region's** end (`Limit`, where the page
  table starts), not to the chunk's end, or a mark lands inside the footer and
  the next allocation writes over the collector's own page map.
- A rewind whose mark lives in a chunk the program outgrew *restarts* the
  current chunk, and it must restart at `base + kAotArenaFirstOffset`. Restarting
  at the base put the first block in the 16 reserved bytes, the block walks —
  which start at `base + 16` — began in the middle of a payload and read a word
  as a size, and whether that garbage looked like a block decided whether the
  run crashed. That is the whole of "the same image passes and fails in turn".
- The *restart* path takes the same `freeTop` clamp as the ordinary path, or the
  bump cursor walks over the blocks the collector freed and hands the same bytes
  out twice.

**Images without collector state**

The hand-built images in `freestanding_test` carry no collector slot. There
`emitAotRuntime` binds `gcInit`/`gcRegisterChunk` as a bare `ret` and `gcCollect`
as `return 0`, and the retry-flag stores test the state word first, because
writing it through a null block is what crashed those images.

## 5.4 Handing an empty chunk back (14.19b)

The sweep used to be one pass, and every block it found dead went onto a free
list inside a chunk that stayed mapped for the life of the program. A container
that doubles past its chunk leaves the chunk behind on every doubling, so the
peak of a growing array was the *sum* of the chunks it had ever grown, not the
block it ended with.

The sweep is two passes per chunk now. The first counts the blocks whose mark
survived; a chunk that is not the one the allocator is filling and has none is
handed back whole through `oskel_arena_free` (`munmap` freestanding Linux,
`free` in the hosted prelude -- the block is a `malloc` block there, so
`munmap` would bypass the allocator --, and a stub answering 0 on Windows (the
own PE linker does not import `VirtualFree` yet) and on bare metal, whose arena
is the `.bss` segment). Only a
chunk whose pages are really gone is unlinked from the footer list, and its
blocks are never enqueued: a free list that points into unmapped pages is the
failure this ordering exists to prevent. A target without the handle keeps the
chunk and sweeps it exactly as before, so the Windows and bare-metal images are
unchanged.

Two traps, each a segfault first:

- **The sweep cannot read the current chunk from `r14`.** Every register is a
  root and `scan_block` reuses `r14` as its scan bound, so by the time the sweep
  runs `r14` holds the last scanned block's end. The chunk the allocator is
  filling is recorded in the state block at the collector's entry
  (`kGcCurrentChunk`) and compared from there.
- **The unlink follows the free, never precedes it.** Unlinking first and then
  learning the free was refused lost the chunk from the collector's list, and
  its blocks were never swept again.

Measured, peak RSS of growing one array (Release, `maxrss`):

| Elements | Before | After | C |
| --- | --- | --- | --- |
| 100 000 | 4224 KiB | 3712 KiB | ~1.6 MiB |
| 200 000 | 7808 KiB | 6312 KiB | ~3.0 MiB |
| 400 000 | 14 976 KiB | 11 452 KiB | ~6.0 MiB |

The `arrays` benchmark row drops from 7.8 to 6.3 MiB. What is left is the last
chunk plus the one whose dead block no collection has seen yet, and the block
itself (4.19 MiB at 262 144 slots); the block's width is BACKLOG §9 item 11.

Virtual headroom for the doubling block was measured again on top of this --
chunks of `2 * length` -- and it lands at 9.5 MiB for 400 000 elements, but it
breaks `oskel.build_binary_arena_release_limit`: a loop that keeps its last
value grows chunks it never abandons, and the reservation counts against the
address-space ceiling. It stays rejected.

## 5.5 Reading a live image from outside (`tools/gc_probe.py`)

A compiled image has no symbol table and the collector keeps its numbers in
memory, so a collection that misbehaves is invisible to the usual tools. Every
chunk carries a footer at its end (`include/native/entry.h`), and the footer
names the chunk's base, its length, its page table, its high-water mark and the
state block -- which is enough to reconstruct the collector's view of the arena
from outside.

```
tools/gc_probe.py <image> [args...]     # run it, sample it, report
tools/gc_probe.py --pid <pid>           # one sample of a live process
tools/gc_probe.py --blocks --walk-mb 4  # count each chunk's live/free blocks
```

Each sample prints one line per chunk and one for the state block:

```
chunk 0 base=0x7bcf8ebd2010 size=1048576 used=1046320 limit=1046456 freeTop=1046320
state live=3800 freed=7239 large=0 threads=0 collecting=0 chunks=1
```

`used` is the high-water above the base, `limit` is where the block region ends
(the page table begins there), `freeTop` is the mark a rewind clamps to, and
`collecting` says whether the collector is inside a pass. `--blocks` walks the
chunk the way the sweep does, so its live/free counts are the collector's own.

Two things it has already shown, which no other tool could:

- A program caught mid-collection is normal (`collecting=1` for the duration of
  a pass); a program whose `collecting` is 1 in *every* sample, with `freed=0`
  and only a few kilobytes live, is stuck inside one pass.
- A chunk whose `used` is **past** its `limit` has had its block region overrun
  into the page table, which the sweep then reads as blocks.

The tool follows the footer layout, not a symbol: `tests/run_gc_probe_case.py`
(CTest `oskel.gc_probe`, Linux) builds a sample and fails when the tool cannot
describe its arena, so a layout change it did not follow is a red test.

## 6. What it deliberately does not do

- It never compacts: the arena is a bump region plus free lists, so peak memory
  is the sum of the chunks that survive a sweep.
- It runs only when an allocation no longer fits; there is no threshold and no
  background pass.
- It never looks inside the state block: its free lists are metadata, and
  scanning them would resurrect every free block.
- It is not a substitute for `std.mem.scoped`: the explicit scope is one store
  and costs nothing, and a loop that can scope itself should.

## 7. Measurements

| Workload | VM | `oskel build` |
| --- | --- | --- |
| `examples/osklog --count`, 1M JSON lines | ~10 MB | ~10 MB (was 1.08 GB) |
| 1M-iteration streaming loop, ~260 B per turn | 5.4 MB | 5.4 MB |
| Loop building ~1.4 MB per iteration, keeping a length | 5.2 MB | 5.2 MB (was 258.8 MB) |
| 300 000 interpolated strings into one global | 5.5 MB | 5.4 MB |
| `str(bigArray)` called 200 times | — | ~8 MB (was ~1 GB, and failed to map) |

The last two rows are the collector doing its job where the static analysis
cannot: the string reaches a global, so neither the frame rewind nor the loop
mark may fire, and the image still tracks the VM.

Fixtures: `tests/native_build_arena_chunk_unmap.oskl` and
`oskel.build_binary_arena_chunk_unmap_limit` (an empty chunk goes back, pinned
by a 15 MiB `ulimit -v`), `tests/native_build_arena_scope.oskl` (the plain
rewind),
`tests/native_build_arena_reuse.oskl` (growth),
`oskel.build_binary_arena_reuse_limit` (the same under `ulimit -v`, so a
per-call chunk costs a failure and not a swap),
`tests/native_build_arena_release.oskl` and `_loop_scope.oskl` (the scopes),
`tests/native_build_arena_growth.oskl`, `tests/native_build_join_large.oskl` and
`freestanding_test` (the images with and without a collector slot).
