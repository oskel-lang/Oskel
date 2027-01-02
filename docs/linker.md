# The Oskel own linker (PHASE 10)

`oskel build` closes an AOT image in one of two ways. The **freestanding** mode
writes the whole ELF/PE image itself, with no libc and no linker. The
**hosted** mode used to hand a relocatable object to the host C compiler
(`cc`/`cl`). PHASE 10 replaces that second dependency with the project's own
linker, so a hosted image needs no external toolchain either.

The core lives in `include/native/link.h` and `src/frontend/native/`, inside
`oskel_frontend` (so `oskelc` and `oskelld` carry no interpreter;
`tests/check_oskelc_no_vm.cmake`).

| file | object format | output |
|------|---------------|--------|
| `link.cpp` | ELF64 | `ET_EXEC` (Linux, fixed `0x400000`) or `ET_DYN` (`--pie`), `-r` `ET_REL` |
| `pe_link.cpp` | COFF `IMAGE_FILE_MACHINE_AMD64` | PE32+ (Windows), `-r` COFF |
| `macho.cpp` | Mach-O | non-PIE `MH_EXECUTE` (macOS), `-r` `MH_OBJECT` |
| `codesign.h` | Mach-O | ad-hoc code signature |

The three containers are **separate linkers**, not a generic abstraction: the
object format, the loader contract and the entry prelude differ.

## Entry points

- `oskel build <file> --mode hosted --linker own`
- `oskelc <file> --mode hosted --linker own`
- `oskelld <input>... [-o <out>] [options]`

All three call `linkHostedExecutable`, so they cannot drift.
`tests/build_hosted_own.cmake` compares their images byte for byte and against
the VM's output. `--linker own` is opt-in; `host` stays the default. The
freestanding path is emitted by the backend and never goes through the linker,
so its bytes are unchanged.

The linker core is host-independent: a Linux host can close a hosted Windows
PE or macOS Mach-O with `--target windows-x64` or `--target macos-x64`, and
`tests/cross_targets.cmake` builds every container from one host. The arm64
Mach-O writer closes an `aarch64-macos-aapcs64` object the same way
(`--target macos-arm64`), and `oskel build --target macos-arm64 --linker own`
uses it without a C toolchain, and the relocatable (`-r`) merge takes arm64
inputs too: it re-emits each relocation with the type, pcrel bit and length it
read, so a merged `BRANCH26` still resolves (`testArm64Relocatable` links one
into an executable and checks its `bl` and its import). The one cross-link that
still needs target state is the hosted Linux image, whose symbols are checked
against the target libc; a freestanding Linux image needs nothing.

## `oskelld`

```
usage:
  oskelld <input>... [-o <out>] [options]
  link objects and `ar` archives into a hosted executable

options:
  -h, --help                 show this help
  -v, --version              show the version
  -o, --output <file>        output path (default: a.out)
  -r, --relocatable          combine the inputs into a new ET_REL object
  --emit-archive             pack the inputs into a library archive
  --target <name>            target (default: the host); linux-x64,
                             windows-x64, macos-x64 or macos-arm64
                             (canonical names too)
  --link-lib <name>          shared library to link (repeatable), e.g. SDL3;
                             on Windows the name of the DLL, e.g. sqlite3
  -L, --library-path <dir>   where to find the library (repeatable)
  --subsystem <name>         the Windows image's subsystem: console
                             (default) or windows (no console window)
```

Inputs are relocatable objects (`oskel build --mode hosted --emit-object`) or
System V/GNU `ar` archives. An archive member is pulled in only when it defines
a still-undefined symbol; a thin archive is rejected. `-r` leaves external
symbols undefined, so `--link-lib`/`-L` apply only to an executable link.

An executable link seeds `main`, the symbol the generated `_start` calls, so
`oskelld libprogram.a -o program` links a program whose only object lives in an
archive. Without the seed no object would ever request `main` and the archive
would contribute nothing; `-r` passes no seed and keeps leaving every symbol
undefined.

`oskel build` also accepts `--emit-object` (write the relocatable object
instead of linking), `--link-object <file>` (repeatable, merge a pre-built
object through either linker) and `--link-lib <name>` / `-L <dir>`.

`--subsystem windows` writes the PE32+ optional header with subsystem 2
(`IMAGE_SUBSYSTEM_WINDOWS_GUI`) instead of 3 (`IMAGE_SUBSYSTEM_WINDOWS_CUI`),
so the loader creates no console window for the process. `oskel build` derives
the value from the program -- a `std.ui.window` import means a GUI image -- and
the flag overrides it; `oskelld` has no program to inspect, so it defaults to
the console and takes the flag directly. It applies to an executable Windows
image only: `-r`, `--emit-archive` and the ELF and Mach-O writers have no such
field.

### Libraries (`--emit-archive`)

`oskelld --emit-archive <objects> -o libfoo.a` packs relocatable objects into
the container a linker consumes as one library:

| target | container | index |
|--------|-----------|-------|
| `x86_64-linux-sysv` | System V/GNU `ar` | `/` symbol index (big-endian) |
| `x86_64-macos-sysv` | System V/GNU `ar` | `/` symbol index (big-endian) |
| `x86_64-windows-win64` | MSVC `.lib` | both linker members |

The symbol index is what lets `ld`/`cl` pull a member in by name without a
separate `ranlib`/`lib` step; the own linker ignores it and scans each member
own symbol table instead, so one file serves both. A long member name goes to
the `//` table (`name/\n` for `ar`, `name` + NUL for `.lib`) and the header
references it as `/N`. Members are stored with a fixed mode and a zero
timestamp/uid/gid, so two runs over the same objects are byte-identical.

A library is only as useful as the symbols its members export, and today the
emitted object exports `main` alone: `--emit-archive` packages objects, while
a C-callable export surface (`export fn`) is still to come (BACKLOG §6).

## Targets

`--target` selects the container; `isOwnLinkerTarget` pins the matrix:

| target | executable | `-r` |
|--------|------------|------|
| `x86_64-linux-sysv` | ELF64 `ET_EXEC` | `ET_REL` |
| `x86_64-windows-win64` | PE32+ | COFF |
| `x86_64-macos-sysv` | `MH_EXECUTE` | `MH_OBJECT` |

An unsupported target is reported, never emitted. The output is deterministic:
no timestamp, no build id, stable symbol order, so two builds are byte for byte
identical (`tests/build_hosted_own.cmake`).

## ELF64 (Linux)

`linkHostedExecutable` emits a fixed-address `ET_EXEC` at `0x400000` with four
`PT_LOAD` segments, `PT_INTERP` (`/lib64/ld-linux-x86-64.so.2`), a SysV `.hash`
(glibc accepts it; `.gnu.hash` is not used), a `.dynsym`/`.dynstr` of the
undefined symbols, a standard PLT and `.got.plt`, and a `.dynamic` naming
`libc.so.6` (plus `libm.so.6` when a symbol is only there, and one `DT_NEEDED`
per `--link-lib`). Binding is eager (`DT_BIND_NOW` + `DT_FLAGS=DF_BIND_NOW`), so
no resolver runs. The linker supplies the canonical `_start`
(`xor ebp,ebp; ...; call *__libc_start_main`), so libc is initialised before the
program's first `malloc`.

The symbol check is at **link time**, not run time: the linker reads the
`.dynsym` of `libc.so.6`, `libm.so.6` and every `--link-lib` library (found
through `-L`, `LIBRARY_PATH`, `LD_LIBRARY_PATH` and the system defaults) and
reports an undefined name with exit 65. A library's `DT_SONAME` becomes its
`DT_NEEDED`, so `--link-lib SDL3` records `libSDL3.so.0`, not the dev symlink.

Supported relocations: `R_X86_64_64`, `R_X86_64_32`, `R_X86_64_32S`,
`R_X86_64_PLT32`, `R_X86_64_PC32`, `R_X86_64_GOTPCREL`, `R_X86_64_GOTPCRELX`,
`R_X86_64_REX_GOTPCRELX`, the thread-local family
(`R_X86_64_TPOFF32/64`, `TLSGD`, `TLSLD`, `GOTTPOFF`, `DTPMOD64`,
`DTPOFF32/64`) and, in a `--pie` image, `R_X86_64_RELATIVE` in the output. An undefined symbol is resolved by its kind: a
function takes a PLT entry whatever form the reference has (`PLT32` *and*
`PC32`/absolute, since in a non-PIE image the function's address is its stub),
and a data symbol gets a copy relocation -- the executable defines it in
`.bss` and the loader fills it through `R_X86_64_COPY`. A `GOTPCREL` reference
to a defined symbol gets a local GOT slot filled at link time, one to an
undefined symbol uses the dynamic GOT.

`parseObject` merges every `.text*`/`.rodata*`/`.data*`/`.bss*` section (so
GCC's `.text.unlikely`, `.rodata.str1.1` and `.data.rel.ro` land in the right
output section) and reads `.rela.data`/`.rela.rodata`. A relocation may name a
`STT_SECTION` symbol, which is how a string literal or pointer table refers to
`.rodata`; the section offset, the owning object's per-kind offset and the
addend are combined. `.data`/`.bss`/`.init_array`/`.fini_array` join the RW
`PT_LOAD` (`p_filesz` ends before `.bss`, `p_memsz` covers it), and the two
arrays are named by `DT_INIT_ARRAY`/`DT_FINI_ARRAY` (plus their `SZ` tags), so
a C++ object's static constructors run before the entry point and its
destructors after the program returns. `.tdata`/`.tbss` join the RW
`PT_LOAD` and are described by `PT_TLS` (every `.tdata`, then every `.tbss`
aligned to the largest of its alignments), so the loader copies the
initialised half into each thread's block and zeroes the rest; `TPOFF32/64`
resolve to `offset - roundUp(p_memsz, p_align)`, the dynamic models write a
constant `{module, offset}` pair or offset word into the GOT (see below), and
`-r` keeps both sections and their relocations. `.eh_frame` is loaded as
read-only data and `.gcc_except_table*` merges into `.rodata`, so a C++
`throw` unwinds: the linker reads `.eh_frame` back once the patches make the
encodings final and generates the `.eh_frame_hdr` index `PT_GNU_EH_FRAME`
names. A symbol defined in `.note.*`/`.comment` is reported by name.

### Thread-local variables

A thread-local reference is a block offset, never a process address, so the
four models have four shapes and the linker resolves each one from its own
layout:

| model | relocations | what the image holds |
|-------|-------------|----------------------|
| local-exec | `TPOFF32`, `TPOFF64` | the displacement in the instruction |
| initial-exec | `GOTTPOFF` | one GOT word holding the same displacement |
| general dynamic | `TLSGD` (+ `__tls_get_addr`) | a two-word `{1, offset}` `tls_index` in the GOT |
| local dynamic | `TLSLD`, `DTPMOD64`, `DTPOFF32/64` | a shared `{1, 0}` pair and the positive offset |

An executable is module 1, so the pair needs no dynamic TLS relocation. The
three TLSDESC relocations (`R_X86_64_GOTPC32_TLSDESC`, `TLSDESC`, `TLSDESC_CALL`)
are refused by name: their descriptor is authored by the loader's resolver at
run time and emulating it is a different design, so an object built with
`-mtls-dialect=gnu2` is told to use `gnu`.

### Position-independent images (`--pie`)

`oskel build --pie --mode hosted --linker own` (and `oskelld --pie`) writes
`ET_DYN` with a base of 0 and `DF_1_PIE` in `DT_FLAGS_1`, so the kernel places
the image wherever ASLR likes. Every address in the file is then an offset:
`e_entry`, the program headers, the dynamic table, `.eh_frame_hdr` and the
`TPOFF` words as usual, and the three places the image itself stores an
absolute address -- GOT slot 0 (`_DYNAMIC`), each local GOT slot and each
`R_X86_64_64` -- become an `R_X86_64_RELATIVE` whose addend is the value the
layout already produced. A 32-bit absolute reference (`R_X86_64_32`/`32S`)
cannot be re-based and is refused with the `-fPIC`/`-fPIE` advice; the
`R_X86_64_COPY` slots a data import needs keep working because the loader
fills them. `--pie` requires `--linker own`, `--mode hosted` and the
x86-64 Linux target, and it is an executable: `--emit-object`/`--emit-shared`
reject it.

### Shared libraries (`--emit-shared`)

`oskel build --mode hosted --emit-shared --linker own` writes an ELF shared
library from the same object the executable link takes, so a library build
needs no C toolchain. It is the `ET_DYN` layout `--pie` builds with the three
differences a library needs:

- **No entry point**: `e_entry` is 0, there is no `_start` and no `PT_INTERP` --
  the loader maps the image and a consumer calls into it, nothing runs it.
- **`DF_1_NOW` instead of `DF_1_PIE`** in `DT_FLAGS_1`, beside the `DF_BIND_NOW`
  the executable already sets: every relocation is resolved before the first
  call, which is what a library's caller assumes.
- **An export table**: `DT_SONAME` carries the file name (what a consumer puts
  in its `DT_NEEDED`), and every `export fn` plus `oskel_module_init` is a
  `STB_GLOBAL` symbol **defined** in `.dynsym` at the section and offset the
  layout gave it, typed from the object's symbol table. `.hash` indexes those
  names and nothing else, so a consumer asking for a name this library only
  *imports* is not handed the import.

A copy relocation has no meaning in a library -- the data belongs to the
consumer -- so a data import (`stdout`, `environ`) is refused by name instead of
being made private. The `-fPIC`/`-fPIE` refusal of a 32-bit absolute reference
applies here too, for the same reason.

On Windows the same command writes a DLL (`x86_64-windows-win64`). The
differences from the executable are the ones the loader checks:

- **`IMAGE_FILE_DLL`** in the COFF characteristics, and **no entry point**
  (`AddressOfEntryPoint` 0): a library has no `DllMain` and no `_start`, so it
  imports neither `ExitProcess` nor `__getmainargs` unless the program itself
  referenced them.
- **A base relocation table** (`.reloc`, data directory 5) and *not*
  `IMAGE_FILE_RELOCS_STRIPPED`. An executable is non-PIE and is always mapped
  at `0x140000000`; a DLL is mapped wherever the loader has room, so every
  absolute address the patches wrote needs a `DIR64`/`HIGHLOW` entry for the
  loader to add the delta to. A page holds one block (`{page RVA, block size}`
  then 2-byte `(type << 12) | offset` entries, padded to 4 bytes). The AOT
  image is fully RIP-relative today, so the table usually carries only its
  terminator -- which is what says the image may be mapped anywhere.
- **An export table** (data directory 0, `IMAGE_EXPORT_DIRECTORY`): the module
  name from `--emit-shared`'s output file, ordinal base 1, and one entry per
  `export fn` plus `oskel_module_init` in the address table, the name pointer
  table and the ordinal table. `GetProcAddress` binary-searches the name table,
  so the names are sorted and the ordinal table is what keeps each one pointing
  at its own address.

The own linker writes **no import library** (`.lib`), so a C consumer opens the
DLL by path -- `LoadLibraryA` + `GetProcAddress` -- instead of linking against
it. `tests/hosted/export_fn_loader.c` is that consumer and
`oskel.build_library_shared_own_windows` runs it.

On macOS the same command writes an `MH_DYLIB` (`x86_64-macos-sysv`; the arm64
half is structural until the arm64 lowering emits `export fn` wrappers). A dylib
is the one container that is *always* slid, and that decides the layout:

- **`__TEXT` at 0 and no `__PAGEZERO`**: `dyld` picks the address, so every
  address in the file is an offset from the header. That is also the form the
  export trie records.
- **`LC_ID_DYLIB`** carries the install name (the output file's name), and
  replaces the `LC_MAIN` + `LC_LOAD_DYLINKER` pair an executable needs: a library
  has no entry point for the kernel to read. `LC_LOAD_DYLIB` for libSystem stays
  when the object imports anything, so it is still ordinal 1 for the bind
  stream.
- **An export trie** (`LC_DYLD_INFO_ONLY.export_off`/`export_size`): the
  prefix-compressed tree `dlsym` reads and the only place a library's exports
  live, however complete its symbol table is. One node per byte of the mangled
  name (`_add`, as `ld64` writes it), each terminal carrying
  `flags`/`address` as ULEB128 pairs, and each edge a NUL-terminated string plus
  the child's own offset. Because a child offset is itself ULEB128-encoded, the
  layout runs to a fixed point: pre-order placement settles in two or three
  passes, and the writer refuses an image whose emitted size disagrees with the
  laid-out one instead of publishing a trie that points at the wrong node.
- **The symbol table agrees**: the `__mh_dylib_header` symbol plus one
  `N_EXT | N_SECT` entry per export in `LC_DYSYMTAB`'s external-defined range,
  and `LC_CODE_SIGNATURE` describes a dylib rather than a main binary (no exec
  segment).
- **An absolute pointer is refused** (`a Mach-O shared library cannot carry the
  absolute pointer '...' yet`): a slid image needs a rebase opcode for every
  absolute word, and the writer emits no rebase stream. Today nothing reaches
  it -- the x86-64 path has no absolute relocation at all and the arm64 lowering
  emits none -- but a `UNSIGNED` relocation that would need one is a build error
  rather than an image that faults on first use.

The own linker writes no import library, so a C consumer opens the dylib by path
with `dlopen` + `dlsym`; `tests/hosted/export_fn_loader.c` is that consumer and
`oskel.build_library_shared_own_macos` runs it (the arm64 runner stops after the
link, like the host-linker case).

## PE32+ (Windows)

`linkWindowsExecutable` parses COFF `IMAGE_FILE_MACHINE_AMD64` objects, merges
`.text*`/`.rdata*`/`.data*`/`.bss*`, resolves `REL32`/`ADDR64`/`ADDR32`/
`ADDR32NB` and emits a non-PIE PE32+. Undefined runtime symbols become imports
from `ucrtbase.dll` and `kernel32.dll`; the import table has one descriptor per
DLL, an ILT/IAT per DLL and a `jmp [rip + IAT]` thunk per import. A generated
`_start` calls `main(0, NULL)` and then `ExitProcess`.

### `--link-lib` names the DLL

A Windows library ships as the DLL, and usually without the import library a C
toolchain consumes: SQLite's official download is `sqlite3.dll` and a `.def`,
and neither an MSVC toolchain nor a mingw sysroot carries a `sqlite3.lib`. The
import library exists for the host linker's sake, and the own linker does not
need one, so `--link-lib sqlite3` means **the DLL**:

1. `sqlite3.dll` (or the file the entry names when it already ends in `.dll`) is
   looked up in the `-L` directories and then in `PATH` -- the loader's own
   search, because the loader is what has to find the module at run time.
2. Its export directory is read (`readDllExports`): every named export becomes a
   symbol this image may import, together with its index in the export address
   table.
3. An import the DLL provides is grouped under a descriptor naming the DLL
   (`sqlite3.dll`) and records that index as the entry's hint. Anything else
   falls through to the runtime tables (`ucrtbase.dll`, `kernel32.dll`, ...) as
   before, so a program that names no library of its own is byte-identical.

An explicit path (`--link-lib C:/lib/sqlite3.dll`, or one an internal caller
passes) is taken as written and must exist. A name that matches no DLL, and a
symbol no DLL and no runtime table provides, are reported together:

```
oskelc: undefined symbol 'sqlite3_open' has no known import DLL, and '--link-lib
sqlite3' names no DLL
```

The capability is pinned by `oskel.build_hosted_own_dll_import` on Windows: the
fixture builds the DLL from this tree's own `export fn` file, links a consumer
against it with `--link-lib <name> -L <dir>` and runs it, so the test needs no
vendor binary, no import library and no C toolchain.

The **host** linker still needs an import library, because `cl`/`ld` consume
`.lib`/`.dll.a` and cannot link a DLL. A link that fails for that reason says so
(`windowsImportLibraryHint` in `src/frontend/cli_emit.cpp`) and names
`--linker own`, instead of leaving the user with `LNK1181: cannot open input
file 'sqlite3.lib'` -- a file they never wrote and the vendor never ships.

- **`-r`**: `linkRelocatableCoff` merges objects into a new COFF object:
  defined symbols at their merged offsets, local symbols renamed uniquely,
  section symbols with their aux record, and section-symbol relocations
  retargeted to the output section symbol with the addend adjusted.
- **Archives**: `expandCoffArchives` reads MSVC `.lib` files (first and second
  linker members skipped, `//` long names and `/N` references resolved); a
  short import object is rejected with a dedicated message.
- **`args()`**: `_start` calls `msvcrt.dll`'s `__getmainargs` and passes
  `(argc, argv)` to the Windows `main` wrapper, which moves `rcx`/`rdx` to the
  chunk's `rdi`/`rsi`.
- **Unwind**: a `.pdata`/`.xdata` input is loaded as read-only data; the
  exception directory (index 3) points at the `.pdata` RVA and size. The AOT
  image emits its own `.pdata`/`.xdata` for the lowered chunk functions, the
  `main` wrapper and every runtime helper that uses the shared
  `prologue`/`epilogue` (a helper with a different prologue is left out rather
  than described wrongly).
- **TLS**: a `.tls` input's initial data is loaded and, when it defines
  `_tls_used`, the TLS directory (index 9) points at that
  `IMAGE_TLS_DIRECTORY`.
- **CRT init**: the `.CRT$XL*` callback sections are concatenated in name order
  and bounded by the linker-defined `__xl_a`/`__xl_z`.

## Mach-O (macOS)

`linkMachOExecutable` closes one `MH_OBJECT` into a non-PIE `MH_EXECUTE` with
`__TEXT`/`__DATA`/`__LINKEDIT` and the load commands `LC_MAIN`,
`LC_LOAD_DYLINKER` (`/usr/lib/dyld`), `LC_LOAD_DYLIB` (`libSystem`),
`LC_SYMTAB`, `LC_DYSYMTAB`, `LC_DYLD_INFO_ONLY`, `LC_FUNCTION_STARTS`,
`LC_BUILD_VERSION`, `LC_UUID` and `LC_CODE_SIGNATURE`. A call import becomes a
`__stubs` entry and a non-lazy `__got` bind; `__const` is carried through.

- **Bind stream**: `LC_DYLD_INFO_ONLY`'s bind stream is dyld opcodes, not a byte
  blob. `SET_SEGMENT_AND_OFFSET_ULEB` is `0x70` with the segment index in the
  low nibble (`0x72` for `__DATA`). `0x32` there is `SET_DYLIB_SPECIAL_IMM`,
  which consumes no ULEB and desynchronises every following instruction, so
  `link_macho_test` walks the stream the way dyld does and requires it to reach
  `DONE` at the exact end with one `DO_BIND` per import.
- **Function starts**: `LC_FUNCTION_STARTS` is built from symbols, not from an
  object-level table. Every lowered function becomes a local `__text` `N_SECT`
  symbol in the object (`oskel_fnN`); `-r` keeps the locals first, and the
  executable rebuilds the ULEB128 start table and the `LC_DYSYMTAB`
  local/extdef/undef ranges from them. An object's `__text` `addr` is 0, so an
  object-level table could not name the first function (a zero delta is the
  terminator).
- **Compact unwind**: the object writes `__LD,__compact_unwind` for the bodies a
  `RBP_FRAME` encoding describes exactly (`push rbp; mov rbp, rsp[; sub rsp,
  N]` with no callee-saved pushes; the root chunk and helpers that save
  registers are left out rather than described wrongly). Each entry's
  `functionAddress` is a **local** relocation, so `r_symbolnum` names a
  *section ordinal* (1, `__text`) and the field holds the function's
  `__text`-relative offset. A symbol index there makes the linker read section
  2, 3, ... as the target. The
  linker reads it and synthesises `__TEXT,__unwind_info` (version 1, a two-level
  index with a sentinel and one regular second-level page). A fixed-width
  Mach-O name field need not be NUL-terminated (`__compact_unwind` is exactly
  16 bytes), so section names are read with a bounded `fixedString`.
- **Code signature**: the image closes with an `LC_CODE_SIGNATURE` over a
  `CS_SuperBlob` holding a SHA-256 CodeDirectory (version `0x20400`, `CS_ADHOC`,
  the `execSegBase`/`execSegLimit`/`execSegFlags` triple) plus an empty
  requirements blob. The signature's offset is its own `codeLimit`, so the
  layout settles in one pass and no region is patched after hashing.
  `codesign --verify --strict` recomputes every page hash on macOS CI.
- **`-r`**: `linkRelocatableMachO` combines objects into a new `MH_OBJECT`.
- **ARM64** (PHASE 10.3f) has the container halves and the runtime prelude:
  `buildRelocatableObject` emits an `MH_OBJECT` with `CPU_TYPE_ARM64` and the
  four AArch64 relocation shapes, `linkMachOExecutable` emits an `MH_EXECUTE`
  with 12-byte `adrp`/`ldr`/`br` stubs and `BRANCH26`/`UNSIGNED` relocations,
  and `arm64::emitRuntimePrelude` emits `oskel_write`/`oskel_exit` over
  libSystem plus an entry that writes a message. The scalar lowering and
  `print` are the next piece, so no arm64 Oskel program is runnable yet;
  `PAGE21`/`PAGEOFF12`, arm64 compact unwind and arm64 `-r` are rejected.

## Diagnostics and exit codes

A link error is reported by name and the process exits **65**; a usage error
exits **64**; a write failure exits **74**. `oskel build` prints the same
lowering/link messages and never writes a mis-compiled binary.

## Testing

- `link_test` — ELF64: header, segments, `PT_INTERP`, dynamic table, PLT/GOT,
  relocations, symbol check.
- `link_pe_test` — PE32+: headers, sections, imports, `.pdata`/`.tls`, `-r`,
  archives.
- `link_macho_test` — Mach-O: load commands, container structure, bind stream,
  data import, `LC_FUNCTION_STARTS`, `__unwind_info`, code signature, and the
  `MH_DYLIB` (`testSharedLibrary`: no `LC_MAIN`/`LC_LOAD_DYLINKER`/`__PAGEZERO`,
  `__TEXT` at 0, `LC_ID_DYLIB`, the `LC_DYSYMTAB` counts, and the export trie
  decoded back into names and addresses).
- `link_macho_arm64_test` — arm64 `MH_OBJECT`/`MH_EXECUTE` structure (header,
  `adrp`/`ldr`/`br` stub, `bl`, `LC_FUNCTION_STARTS`, signature) and the arm64
  `MH_DYLIB` (16 KiB segment boundaries, `__TEXT` at 0, trie, signature); not
  executed.
- `archive_test` — the archive writer: `ar`/`.lib` container, `/` symbol
  index, `//` long-name table, determinism, and a link from the archive alone.
- `oskel.build_archive` — `--emit-object` → `--emit-archive` → `oskelld lib.a`
  → run, compared with the VM.
- `oskel.build_hosted_own`, `oskel.build_hosted_own_windows`,
  `oskel.build_hosted_own_macos` — end to end, compared with the VM. The macOS
  one runs the image on `macos-15-intel` and checks `otool -l`/`unwinddump`.
- `oskel.build_library_shared_own` — `--emit-shared --linker own` (x86-64
  Linux): the library is built by the own linker alone and a C caller links
  against its soname and runs it. `link_test`'s `testSharedLibrary` checks the
  header, the missing `PT_INTERP`, `DT_SONAME`, `DF_1_NOW`, the export entry and
  the `.hash` lookup the loader performs.
- `oskel.build_library_shared_own_windows` — the same on
  `x86_64-windows-win64`: the caller opens the DLL by path, because the own
  linker writes no import library. `link_pe_test`'s `testSharedLibrary` and
  `testSharedLibraryRelocations` check the header, the export directory and the
  `.reloc` block.
- `oskel.build_library_shared_own_macos` — the same on macOS: the writer emits
  the `MH_DYLIB` and the caller reaches it with `dlopen`/`dlsym`.

## Limitations

- A runnable image is x86-64 only; the arm64 container is structural until the
  arm64 emitter lands.
- ELF reads only the compact 32-bit DWARF form, the pointer encodings a
  `-fno-pie` object uses and the local-exec/initial-exec/general-dynamic/
  local-dynamic TLS models. 64-bit DWARF, an indirect or
  `textrel`/`funcrel`/`aligned` encoding, the `gnu2` TLSDESC dialect and thin
  archives are refused by name. A libc data symbol (`stdout`, `environ`) is
  satisfied by a copy relocation, and constructors travel in
  `.init_array`/`.fini_array`.
- The Mach-O executable link takes one object (use `-r` to combine several).
- The Mach-O shared library emits no rebase stream, so a relocation that stores
  an absolute address is refused rather than written into a slid image.
- Writable data is emitted for every x86-64 object and placed by every linker:
  ELF `.data` in the RW `PT_LOAD`, COFF `.data` in a writable PE section,
  Mach-O `__DATA,__data` after `__got` in the `__DATA` segment. The reference
  names one local symbol at the base of the block (`oskel_data`) and carries
  its offset in the field, because neither COFF nor Mach-O has an addend slot:
  the linker reads the field and adds it, so a `lea` into the middle of the
  block resolves without a second symbol. The arm64 Mach-O writer still
  rejects a block -- data there needs an ADRP/PAGEOFF12 pair it does not emit
  -- and so does the Mach-O `-r` merge, which would have to rename each
  object's `oskel_data`. Nothing lowers a program with writable state yet, so
  neither gap is reachable (BACKLOG section 6 item 28).
- `-r` does not carry `__compact_unwind` into a combined Mach-O object yet.
