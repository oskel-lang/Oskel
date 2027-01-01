# Oskel documentation

## Learning the language

| Page | What it covers |
| --- | --- |
| [Getting started](getting-started.md) | Install, build, run, the REPL, a first project and the examples. |
| [Language reference](language.md) | Syntax and semantics implemented by the compiler and register-based VM. |
| [Coming from Python, Lua or JavaScript](porting-from-python-lua-js.md) | The three semantics that surprise a dynamic-language programmer, and the diagnostics that help. |
| [Features](features.md) | The whole surface, area by area, with a link to the reference that owns each part. |
| [Oskel by Feature](tutorial.html) | Hands-on examples organized by language feature. |
| [Printable tutorial](tutorial.pdf) | PDF edition of Oskel by Feature. |
| [Native CLI tutorial](tutorial-cli.md) | Build and ship a command-line tool as a self-contained native binary. |
| [Window tutorial](tutorial-ui.md) | Build a click counter and run it in a window, compile it or render a PNG. |
| [Declarative UI](ui.md) | How widget trees become layouts and display lists. |
| [Collections](collections.md) | Functions over arrays and maps, and classes that keep state between calls. |

## Using the library

| Page | What it covers |
| --- | --- |
| [Annotations](annotations.md) | How the parser validates and erases compile-time metadata. |
| [Database API](database.md) | Drivers, connections, statements and result sets in `std.database`. |
| [SQLite](sqlite.md) | The low-level SQLite3 wrapper and its generated C bindings. |
| [SQL text](sql.md) | Split, quote and build SQL statements without opening a database. |
| [SDL3](sdl.md) | Internal bindings for windows, rendering, textures and events. |

## Targets and ports

| Page | What it covers |
| --- | --- |
| [Portability](portability.md) | The VM, native, WebAssembly and bare metal; cross-compilation and what each target can back. |
| [Tools](tools.md) | The nine shipped executables and what each one is for. |

## Working on the engine

| Page | What it covers |
| --- | --- |
| [Start here](start-here.md) | One page from a fresh checkout to a change: the model, the five files to open, the commands and the five traps. |
| [Architecture](architecture.md) | Value model, runtime contract, module ABI and portability. |
| [AOT IR](aot-ir.md) | Proposed SSA stage between bytecode and the emitters: shape, effects, verifier and phases. |
| [Testing](testing.md) | Which of the five test layers to extend for a change. |
| [Benchmarks](benchmarks.md) | Median process times, startup costs and notes on failed runs. |
| [AOT diagnostics](aot-diagnostics.md) | Line numbers, stack traces and optional snippets in compiled binaries. |
| [Linker](linker.md) | How hosted and freestanding builds produce executable images. |
| [Building a library](library.md) | Produce a relocatable object that a C program can link and call. |
| [Phase 6](phase6-design.md) | Design of functions, closures, collections and iteration. |
| [Phase 10 — arm64](phase10-arm64-design.md) | Machine code, Mach-O images and runtime support on arm64 macOS. |
| [Phase 10 — libraries](phase10-library-design.md) | Export functions as object files, shared libraries and C headers. |
| [Phase 11 — async](phase11-async-design.md) | Scheduler suspension, host waits and socket readiness. |
| [Phase 14 — arenas](phase14-arena-design.md) | AOT arena management and mark-and-sweep collection. |
| [Bare-metal interrupts](bare-metal-interrupts-design.md) | Proposed interrupt and timer support for freestanding x86-64. |
| [Architecture analysis](ARCHITECTURE_ANALYSIS.md) | Strengths and trade-offs of the Lua and LuaJIT reference architectures. |
| [Project analysis](PROJECT_ANALYSIS.md) | Historical snapshot of the project on 2026-11-24. |

## Using and maintaining the tools

| Page | What it covers |
| --- | --- |
| [oskelp](oskelp.md) | Project scaffolding, manifests, dependencies and build, run and test workflows. |
| [oskeldoc](oskeldoc.md) | Render module documentation comments as Markdown or JSON. |
| [oskel-fmt](oskel-fmt.md) | Format source files with the standalone tool or `oskel fmt`. |
| [oskelint](oskelint.md) | Detect suspicious code that the compiler accepts. |
| [oskelv](oskelv.md) | Verify a compiled image and check it against a capability policy. |
| [oskel-lsp](oskel-lsp.md) | Editor communication over standard input and output. |
| [bindgen](bindgen.md) | Generate Oskel declarations from a C header. |
| [C++ bridge](cxxbind.md) | Use `bindgen --cxx` to call C++ libraries from Oskel. |
| [Tooling migration](tooling-migration.md) | Plan for moving tools from C++ to Oskel, starting with the language server. |
| [Self-hosted front end](selfhost.md) | The compiler rewritten in Oskel: the token-dump seam, the differential gate and the slices. |

## Tracking work and releases

| Page | What it covers |
| --- | --- |
| [Backlog](BACKLOG.md) | Open defects, divergences and hardening gaps grouped by area. |
| [Closed backlog](BACKLOG_CLOSED.md) | Completed and out-of-scope items under their original numbers. |
| [Releasing](RELEASING.md) | Checklist for publishing a release with a version tag. |
| [GitHub highlighting](linguist.md) | The Linguist submission that gives `.oskl` files their own label and grammar on github.com. |
