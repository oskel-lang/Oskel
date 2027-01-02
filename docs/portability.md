# One source, four destinations

Oskel compiles one source to a bytecode VM, a static native image, a
WebAssembly module and a multiboot kernel. This page says what each destination
can back, and how a single host builds the others.

## What runs where (VM vs AOT)

Oskel has two execution paths: the register-based **VM** (used by `oskel`,
`oskel -e` and the REPL) and the **AOT backend** (used by `oskel build`).
The AOT backend covers the language core and the portable standard library on
every target it emits. What varies is a property of the *target*, not of the
language: FFI needs a host, file builtins need a filesystem, and the UI backend
needs the bundled SDL3 and Skia libraries.

**Available in both:**

- Arithmetic, comparisons, logical and bitwise operators, control flow
  (`if`/`while`/`for`/`for-in`/`switch`), functions, closures, `defer`,
  `struct`, generic functions and structs, `class`, `interface`/`trait`, `enum`,
  `async fn`/`await`
  (`spawn`/`yield` scheduler, real suspension at `await`/`yield`), ranges,
  slicing and string interpolation.
- Arrays and maps (literals, indexing, `in`, `for-in`, printing, and `+` to
  concatenate two arrays), including every bound collection method: the array
  methods `push`, `pop`, `shift`, `unshift`, `insert`, `removeAt`, `slice`,
  `concat`, `join`, `contains`, `indexOf`, `map`, `filter`, `each`, `find`,
  `any`, `all`, `reduce`, `sum`, `reversed`, `clone`, `clear`, `sort` and
  `sorted`; the map methods `keys`, `values`, `entries`, `has`, `get`, `set`,
  `delete`, `clear`, `merge` and `clone`; the range methods `toArray` and
  `contains`; and all string methods.
- Every builtin `registerBuiltins` installs, including the string, array, map,
  math, error, random, pointer and file families. A builtin a target cannot
  back is rejected by name with a dedicated message and exit 65, never lowered
  into code that faults.

**Target-specific facilities:**

- `extern "C"` and `native fn` need a host, so they work with
  `oskel build --mode hosted`; a freestanding image reports the unresolved
  symbol and exits 65.
- The streaming and directory file builtins need a filesystem. They are seeded
  on Linux freestanding, Windows freestanding and hosted builds, and the
  WebAssembly module reaches them through the host's file imports (Node's
  `node:fs` and WASI preopens); bare metal and a browser host reject a use by
  name.
- `args()` is available where the entry point receives an argument vector:
  every hosted image, the Linux freestanding `_start` (it reads the initial
  stack) and the freestanding Windows image (its entry point parses the process
  command line with `__getmainargs`). Only a bare-metal boot has no command
  line. `memSize()` is bare-metal only.
- `std.ui` is pure Oskel and portable. `std.ui.window` needs the bundled SDL3
  and Skia bridge and therefore a hosted build.
- `std.database` is pure Oskel and portable; its drivers are host bindings.
  `std.database.sqlite` uses SQLite3 and `std.database.postgres` uses libpq:
  the VM links each library when CMake finds it (on Windows it loads the DLL on
  demand instead, because the vendor ships no import library), a native binary
  needs `--mode hosted --link-lib sqlite3` (or `pq`), and a freestanding image
  rejects the used symbols with exit 65. WASM has no binding for either
  driver, but the core module runs there.
- `std.sqlite` is a host binding over SQLite3: the VM links the library when
  CMake finds it, a native binary needs `--mode hosted --link-lib sqlite3`
  (`--linker own` on Windows, where `--link-lib` names `sqlite3.dll`), and a
  freestanding image rejects the used symbols with exit 65. WASM has no
  binding.
- `std.thread` needs real OS threads: the VM and a hosted image have them, and
  a freestanding or WASM destination rejects the module by name.
- WASM imports the `oskel` host namespace (`write`, `exit`, `fail`, `time`,
  `clock`, `pcall`, `pow`, `sin`, `cos`, `tan`, `log`, `exp`); a WASM host
  supplies them. `hosts/wasm/oskel_host.mjs` is the portable host.

**Parity:**

The AOT map uses a lazy hash index, so `map.get` is O(1) like the VM. Every
VM/AOT parity fixture under `tests/native_build_*.oskl` compares the two
outputs byte for byte; remaining divergences are tracked in
[BACKLOG.md](BACKLOG.md).

## Cross-compilation

One host builds every AOT container. The backend and the own linker are
host-independent, so a Linux machine can emit a Windows `.exe` or a macOS
Mach-O without a C compiler, an SDK or a target sysroot:

```sh
oskel build app.oskl --target linux-x64                 # static ELF, no libc
oskel build app.oskl --target windows-x64               # PE32+, kernel32 only
oskel build app.oskl --target macos-x64 --linker own    # hosted Mach-O
oskel build app.oskl --target macos-arm64 --linker own  # hosted Mach-O, arm64
oskel build app.oskl --target wasm32                    # .wasm module
```

The canonical names (`x86_64-linux-sysv`, `x86_64-windows-win64`,
`x86_64-macos-sysv`, `aarch64-macos-aapcs64`, `wasm32-freestanding-wasm`) stay
accepted; the short aliases name the same targets. `linux-x64` and
`windows-x64` default to the freestanding image: no libc, no dynamic loader,
and `ldd` reports *not a dynamic executable*. macOS has no freestanding image,
so it is hosted against libSystem; `--linker own` closes it without `$CC` and
the resulting binary carries its own ad-hoc signature. The arm64 macOS image is
the one an Apple Silicon machine executes natively, and the host link names the
destination's architecture (`-arch arm64`), so either Mac cross-links the
other's image. A build is deterministic: two runs over the same source are
byte-identical, which is what makes the release matrix reproducible.

The freestanding path is fully host-independent. A *hosted* Linux link still
reads the target libc's symbols to verify them, so cross-linking a hosted Linux
image from a host without that libc is the remaining limitation; a portable CLI
does not need it.

## Bare metal (experimental)

`oskel build --target x86_64-freestanding-sysv file.oskl -o kernel.elf` emits a
**multiboot 1 kernel**: a 32-bit ELF image that a boot loader loads at 1 MiB
and enters directly, with no operating system underneath. The image opens with
a small 32-bit trampoline that builds an identity page table, turns on long
mode and installs its own 64-bit GDT, then jumps into the same 64-bit runtime
the Linux target uses — so the compiled program is byte-for-byte identical; only
the prelude differs, because a kernel has no system calls.

The bare-metal prelude reaches the outside world through the hardware:

- `oskel_write` drives the 16550 UART at COM1 directly (polling the
  line-status register), so `print` shows up on the serial line.
- `oskel_exit` masks interrupts and halts the CPU in a loop (`cli`; `hlt`).
  Under QEMU it also publishes the exit code on the `isa-debug-exit` port so a
  test can observe it; on real hardware that port write is ignored.
- `oskel_init_arena` points the bump allocator at a `.bss` region the loader
  zeroes, instead of calling `mmap`.

Run it under QEMU:

```sh
oskel build --target x86_64-freestanding-sysv hello.oskl -o hello.elf
qemu-system-x86_64 -kernel hello.elf -serial stdio -display none
```

A complete project,
[`examples/baremetal-hello`](../examples/baremetal-hello/README.md), goes
further: it is scaffolded with `oskelp`, reads the multiboot memory map,
CPUID, the TSC and the CMOS RTC through `asm fn` port I/O, waits for the PIT
interrupt and prints a boot report over COM1.

The same image boots from GRUB or Limine with a multiboot entry. The whole
language core that builds for Linux builds here too — the two share the
lowering and the embedded runtime; the divergences in
[What runs where](#what-runs-where-vm-vs-aot) apply unchanged. The end-to-end
boot is exercised by `tests/bare_metal_test.cpp` when `qemu-system-x86_64` is on
`PATH`.

The prelude reports CPU *exceptions* (it installs an IDT and prints a trace
before halting) and now *services* the timer: it remaps the 8259 PIC onto
vectors 0x20-0x2F, programs the 8254 PIT at 100 Hz, unmasks only IRQ0 and
enables interrupts (`sti`) once the IDT and the PIC are ready. The timer
handler acknowledges the PIC and returns with `iretq` — a real interrupt
service loop, kept separate from the fatal fault handler. The tick count is
kernel state (the handler is silent per tick); after 500 ticks a program that
never returns gets one `tick limit` line and a dedicated exit code. The design
lives in [bare-metal-interrupts-design.md](bare-metal-interrupts-design.md).

## WebAssembly (experimental)

`oskel build --target wasm32-freestanding-wasm file.oskl -o app.wasm` emits a
**WebAssembly module** from the same bytecode the VM and the x86-64 backend
consume. It is a new backend behind the `Target` descriptor
(`Target::wasm32()`), not a different compiler: the language, the type checker
and the lowering pipeline are shared, and only the emitter differs.

The module imports one host namespace, `oskel`:

```wat
(import "oskel" "write" (func (param i32 i32 i32) (result i32)))  ;; fd, ptr, len
(import "oskel" "exit"  (func (param i32)))                       ;; exit code
(import "oskel" "fail"  (func (param i32 i32)))                   ;; runtime error
(import "oskel" "time"  (func (result i64)))                      ;; epoch second
(import "oskel" "clock" (func (result f64)))                      ;; monotonic second
(import "oskel" "input" (func (param i32 i32) (result i32)))      ;; prompt, line
(import "oskel" "argc"  (func (result i32)))                      ;; argument count
(import "oskel" "arg"   (func (param i32) (result i32)))          ;; argument string
(import "oskel" "pcall" (func (param i32 i32 i32 i32 i32 i32) (result i32)))
(import "oskel" "pow"   (func (param f64 f64) (result f64)))
;; sin, cos, tan, log and exp have the same (f64) -> f64 shape.
(export "_start" (func))
```

A host supplies them. `hosts/wasm/oskel_host.mjs` is the portable reference
host; `tests/run_wasm.cjs` is its Node CLI:

```sh
oskel build --target wasm32-freestanding-wasm hello.oskl -o hello.wasm
node tests/run_wasm.cjs hello.wasm
```

[`hosts/wasm/browser.html`](../hosts/wasm/browser.html) runs the same module in
a browser, [`hosts/wasm/browser_ui.html`](../hosts/wasm/browser_ui.html) runs a
`std.ui` widget tree against the DOM and Canvas 2D (the gallery in the front
page's second screenshot is `examples/ui/browser/gallery.oskl`), and
`hosts/wasm/wasi.mjs` implements the streams and clocks through
`wasi_snapshot_preview1`. `input` and `args` are host imports too: the host
returns a string block allocated through `__oskel_alloc`, and `readLine`
reports end of input as `nil`; the WASI adapter reads stdin with `fd_read`.
`pcall` is a host trampoline: the host calls the exported `__oskel_invoke`
inside a `try`, and `fail` throws the runtime error back to it, so only the
tried call unwinds.

The value model is the AOT one — a `(tag, payload)` pair of `i64` per register —
so tags, string layout, closure layout and the semantics of every operator
match the x86-64 backend. Strings, ranges, closures/upvalues, error values,
arrays and maps (indexing, iteration, structural equality, `str`/`repr`),
slicing, variadic functions, control flow, the portable builtins and the
array/map/string *methods* (`.push`, `.map`, `.split`, ...) work;
`std/json`, `std/datetime`, `std/collections`, `std/path`, `std/csv`,
`std/hash`, `std/glob`, `std/uuid`, `std/url`, `std/cli`, `std/log`,
`std/semver`, `std/toml`, `std/terminal`, `std/mem`, `std/math`, `std/sql`,
`std/database` and `std/regex` build and agree with the VM byte for byte
(`std/thread` is VM-only
under WASM), and `double` printing is the same shortest round-trip form. A
builtin with no WASM body is seeded as a closure that raises a clear runtime
error when called. The remaining gaps are listed in
[../DEVELOPMENT.md](../DEVELOPMENT.md) PHASE 9 and [BACKLOG.md](BACKLOG.md) §6.
