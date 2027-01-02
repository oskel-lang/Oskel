# PHASE 10.4/10.5 design — the library build

Status: **implemented on x86-64.** `oskel build --mode hosted --emit-object`
turns a module with `export fn` into a library object, `--emit-shared` closes it
into a shared library through the host C compiler, and `--emit-header` writes
the C header from the same export list. The C caller in
`tests/hosted/export_fn_caller.c` links all three on Linux, macOS and Windows
(`oskel.build_library`, `..._macos`, `..._windows`, `..._shared{,_macos,_windows}`,
`..._header{,_macos,_windows}`). The arm64 block and the Mach-O `-r` data merge
are open; see below.

This page is the design record. The user-facing reference is
[`docs/library.md`](library.md); the object containers are
[`docs/phase10-arm64-design.md`](phase10-arm64-design.md) and the own linker's
notes in `AGENTS.md`.

## Atomic follow-ups

Two pieces are missing, both in the container writers, and both report
themselves rather than emitting a wrong object:

1. **The arm64 Mach-O block.** `buildRelocatableObject(Target::macArm64(), ...)`
   refuses a writable data block — *"native/object: writable data is not emitted
   for arm64 Mach-O yet"* — because an arm64 reference to `.data` needs an
   ADRP/PAGEOFF12 pair, not the x86-64 `lea` with its four-byte displacement.
   Closing it: emit the pair for `CodeGen`'s data references and teach
   `emitCallbackBody`'s `libraryState` mode the arm64 registers (`x19`-based
   register file), then run `oskel.build_library` on an arm64 host.
2. **The Mach-O `-r` data merge.** `linkRelocatableMachO` refuses an input that
   carries a data block — *"the Mach-O relocatable link does not merge writable
   data yet: '<file>'"* — because every object names its own `__data` with the
   same local symbol `oskel_data`, so the merge would have to rename one per
   object. Closing it: rename the local symbol per object (`oskel_data$<n>`) and
   retarget the relocations that name it, the way the COFF `-r` renames locals.

Neither is reachable from the CLI today: an arm64 library build is refused by
the emitter, and a Mach-O `-r` over a library object is refused by the linker.
The Windows shared-library access violation is a separate, atomic backlog item
(§6 item 52).

## 1. Goal

An Oskel module is a program today: `oskel build` produces an executable with a
`main`. A library is the same chunk with a different entry surface — C calls an
exported function, the module's top-level code runs once, and the program state
(the global table and the arena) survives between calls.

`export fn` is an ordinary Oskel function plus an external symbol. It adds no
opcode, no AST node and no VM behaviour: the VM runs the file unchanged, and
`tests/export_fn.oskl` is both the VM fixture and the file the C caller links.
The modifier is validated at compile time (`int`, `double`, `bool`, `cstring`,
`ptr` as a parameter; the first four or nothing as a return), and the compiler
records `Bytecode::exportedFns`, which is serialized in `bytecode_io` because
the wrapper is emitted after the body and must not re-derive the types.

A `ptr` return is rejected: it would hand C an arena handle instead of its own
address (`tests/errors/export_fn_return_ptr.oskl`). `int` is a C `int` (32-bit,
sign-extended into the payload), matching `extern "C"`.

## 2. `--emit-object`

`oskel build --mode hosted --emit-object` writes the target's relocatable
container (ELF `ET_REL`, Mach-O `MH_OBJECT`, COFF) with:

- one C entry point per `export fn`, and
- `oskel_module_init`, which runs the module body once, and
- **no `main`** — an object with a `main` would collide with the caller's.

`--emit-object` requires `--mode hosted`: a freestanding image has no host and no
linker, so an `export fn` there is a dedicated message and exit 65
(`oskel.build_rejects_freestanding_export_fn`, which names
`-DOSKEL_TARGET=x86_64-linux-sysv` because macOS defaults to hosted).

## 3. The state block

The program state lives in 48 bytes of `.data` (`kLibraryStateSize`,
`src/frontend/native/lower.cpp`), deliberately the callback context layout so
one emitter serves both:

| Offset | Contents |
| --- | --- |
| +16 | global table base — also the "body has run" flag |
| +24 | pointer to the arena state |
| +32 | arena cursor |
| +40 | arena end |

`emitRootEpilogue(cg, callbackStateSlot, libraryState)` publishes it on every
root exit, so the next call resumes from the program's current arena. C may hold
a pointer the library returned, so the block is process-lifetime.

## 4. The wrapper is the callback body

The wrapper **is** `emitCallbackBody` with
`AotCallbackSignature::libraryState`: the context address comes from
`lea [rip + oskel_data]` instead of `r10`, and the body gains a first-call step.
Do not fork a second argument-window/return-conversion emitter — the two would
drift.

Three traps, each a real failure first:

- **Stage the C arguments before the module init.** The init runs the module
  body, which clobbers every caller-saved register; reading an argument
  afterwards hands the box a stale value. A `cstring` parameter arrived as
  garbage and the process segfaulted — and the first version passed every
  scalar test, because `add`/`scale` were called after an explicit
  `oskel_module_init`.
- **Intern the callback message blobs when a body is emitted, not when an
  `extern "C"` block exists.** `msgExternType`, `msgCStringTooLong`,
  `msgCallback`, `msgCallbackStruct` and `msgCallbackField` were guarded by
  `externThunks != nullptr`, so a pure library build left `msgExternType`
  unbound and the body's `bad` path referenced label `-1` ("codegen: finalize
  with unbound label references"). The guard is now
  `externThunks != nullptr || !callbacks->empty()`; a program with neither keeps
  every blob unbound and its image byte for byte.
- **A COFF object marks no exports.** The ELF and Mach-O writers export every
  global symbol; Windows needs each name at link time (see below).

## 5. `--emit-shared`

`--emit-shared` closes the object into a shared library through the host C
compiler: `$CC -shared` (plus `-Wl,-soname,<file>` on Linux), `-dynamiclib` on
macOS and `cl /LD` on Windows, which is what `linkHostedSharedObject` builds.
The object is already PIC (RIP-relative references, `PLT32` calls), so no
`-fPIC` pass is involved.

The Windows link names each `export fn` and `oskel_module_init` (`/EXPORT:`, or
`--export-all-symbols` for mingw) and keeps the import library beside the DLL
(`/IMPLIB:`). `--emit-object` and `--emit-shared` are mutually exclusive.

`--linker own` writes the ELF shared library itself on `x86_64-linux-sysv`
(PHASE 10.6), which is the same `ET_DYN` layout `--pie` produces with three
differences: no `_start`, no `PT_INTERP` and `e_entry` 0; `DF_1_NOW` instead of
`DF_1_PIE`; and the `export fn` names defined in `.dynsym`, with `.hash`
indexing only what the library defines so a consumer asking for an imported
name is not handed the import. A copy relocation cannot exist in a shared
library -- the data lives in the consumer -- so a data import is refused by
name.

On `x86_64-windows-win64` the own linker writes the DLL itself (PHASE 10.3f).
The export table is the piece the host linker used to contribute: an
`IMAGE_EXPORT_DIRECTORY` in `.idata`, naming the output file as the module, with
ordinal base 1 and one entry per `export fn` plus `oskel_module_init` in three
arrays -- the address table, the name pointer table and the ordinal table.
`GetProcAddress` binary-searches the names, so they are sorted and the ordinal
table is what keeps each one pointing at its own address. Two other differences
follow from the image being mapped by the loader instead of by the kernel at a
fixed base: `IMAGE_FILE_DLL` with no entry point, and a `.reloc` table with
`IMAGE_FILE_RELOCS_STRIPPED` cleared, because a DLL can land anywhere and every
absolute word needs its delta. The own linker writes no import library, so a
consumer resolves the exports at run time.

On `x86_64-macos-sysv` the own linker writes the `MH_DYLIB`. The piece the host
linker used to contribute here is the **export trie**: `dlsym` reads
`LC_DYLD_INFO_ONLY.export_off`/`export_size` and nothing else, so a library
without one exports nothing however complete its symbol table is. It is a
prefix-compressed tree with one node per byte of the mangled name (`_add`, as
`ld64` writes it): `uleb128 terminalSize`, then `flags` and the image-relative
`address` for a node that exports something, then a one-byte child count and
one `{edge, NUL, uleb128 childOffset}` per child. Because the offset is itself
encoded, a node's size depends on where its children land, so the layout runs to
a fixed point -- pre-order placement settles in two or three passes -- and the
writer refuses an image whose emitted size disagrees with the laid-out one. Two
more differences follow from the container being slid by `dyld`: `__TEXT` starts
at 0 with no `__PAGEZERO` (so every address in the file is image-relative, which
is exactly what the trie records), and `LC_ID_DYLIB` replaces `LC_MAIN` +
`LC_LOAD_DYLINKER` because a library has no entry point. A relocation that
stores an absolute address is refused by name: a slid image would need a rebase
stream, and this writer emits none.

## 6. `--emit-header`

`--emit-header <file>` writes the C header of a library build: one prototype per
`export fn` plus `oskel_module_init`, from the chunk's own export list
(`renderExportHeader` in `src/frontend/export_header.cpp`), so the header cannot
drift from the object. The mapping is the validated export surface (`int`,
`double`, `bool`, `cstring` → `const char*`, `ptr` → `void*`, none → `void`);
parameters are `arg0`, `arg1`, ... because the export list carries types, not
names. The guard is `OSKEL_<FILE>_H` (the extension is stripped) and the file is
wrapped in `extern "C"`.

It requires `--emit-object` or `--emit-shared` — a header beside an executable
would declare symbols the image lacks — and a missing value or a missing library
flag is exit 64 with its own message (`oskel.build_emit_header_usage`). The
callers in `oskel.build_library_header{,_windows,_macos}` compile from the
generated header, so a wrongly mapped type fails to compile.

## 7. What a caller sees

```c
#include "export_fn_library.h"

int main(void) {
  oskel_module_init();
  printf("%d\n", add(2, 3));
  return 0;
}
```

The init is explicit here and implicit on the first export call; a caller that
never calls it and calls an export instead still gets a correct run, because the
wrapper checks the flag.

## 8. Tests

- `tests/export_fn_library.oskl` — VM fixture (the `tests/*.oskl` glob) and the
  library `tests/hosted/export_fn_caller.c` links.
- `tests/build_library.cmake` — registered three times: `oskel.build_library`
  (Linux x86-64, the execution gate), `..._macos` (builds and links on an arm64
  host, skips the run) and `..._windows` (MSVC or a POSIX-dialect mingw).
- `tests/build_library_shared.cmake` — `..._shared`, `..._shared_macos`,
  `..._shared_windows`, and the same script with `-DOSKEL_EMIT_HEADER` for
  `..._header`, `..._header_macos` and `..._header_windows` (it compiles the
  caller from the generated header).
- The Windows object can be inspected without a Windows host:
  `oskel build --target x86_64-windows-win64 --mode hosted --emit-object` gives
  a COFF object with a 48-byte `.data` and one `IMAGE_REL_AMD64_REL32 .data` per
  entry point.
