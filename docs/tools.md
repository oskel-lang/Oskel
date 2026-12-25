# The shipped executables

Oskel ships ten binaries. `oskel` is the engine; the rest are the host
compiler, the project's own linker, the image verifier and six tools around
them. Building them is
in [getting-started.md](getting-started.md); the table says which one to reach
for.

| Executable | Is | Links the VM? |
| --- | --- | --- |
| `oskel` | The development engine: VM, REPL, JIT, `oskel build` and `oskel fmt`. | yes |
| `oskelc` | The host compiler: front end plus AOT backend, no interpreter. | no |
| `oskelld` | The project's own linker, over the same ELF/PE/Mach-O writers. | no |
| `oskelv` | The image verifier: checks a `.oskc` image and, with `--policy`, what it asks of the host. | no |
| `bindgen` | C header to Oskel `extern "C"` module. Oskel program compiled to a hosted image. | no |
| `oskelp` | The project and package manager. Oskel program compiled to a hosted image. | no |
| `oskeldoc` | The documentation generator. Oskel program compiled to a hosted image. | no |
| `oskelint` | The linter. | yes (reads the builtin table) |
| `oskel-fmt` | The formatter, also reachable as `oskel fmt`. | no |
| `oskel-lsp` | The language server over stdin/stdout. | no |

`oskel` starts `oskelc` in a child process for a build (`$OSKELC` names the
compiler when it is not the one beside the executable), so the two emit the
same image byte for byte and the flags, the defaults and the exit codes are the
compiler's.

`bindgen`, `oskelp` and `oskeldoc` are built by this engine from their own
Oskel source: `oskel build <main.oskl> --mode hosted --linker own`. The image
carries the implementation, so the installed executables do not start the VM
and do not read a source tree. The packages still ship the sources beside the
images for the project suites and for a contributor editing the tool. On a host
where the hosted backend cannot emit a runnable image (arm64 macOS today), the
build keeps the old bootstrap launcher as a fallback; the gap is in
[BACKLOG.md](BACKLOG.md) §20 item 56.

## oskelc (the host compiler)

`oskelc` is the compiler. It links the front end only, so the shipped compiler
carries no VM, no JIT and no builtins:

```sh
./build/oskelc examples/hello.oskl -o hello
./hello
```

`oskel build` is the same command through the engine: it starts `oskelc` with
the arguments it was given and returns its exit status. `oskelc -c` writes a
portable `.oskc` image; `oskelc app.oskc -o app` lowers it. `-pkg` writes a
`.oskpkg` (a stored ZIP with a manifest, `bin/main.oskc` and the optional
README/resources beside the source or at the project root), and
`oskel app.oskpkg` runs its entry chunk. `oskelp package`/`pkg` builds one
under `target/`.

## oskelld (the project's own linker)

`oskelld` closes the hosted relocatable object(s) without a C toolchain. It is
the standalone entry point over the same core `oskel build --linker own` and
`oskelc --linker own` call:

```sh
./build/oskel build examples/hello.oskl --mode hosted --emit-object -o hello.o
./build/oskelld hello.o -o hello
./hello

# several objects and a System V/GNU ar archive
./build/oskelld hello.o libhelpers.a -o hello

# combine objects into a new relocatable object
./build/oskelld -r hello.o other.o -o combined.o
```

The image is a dynamically linked x86-64 Linux ELF (`libc.so.6`, plus
`libm.so.6` when a symbol needs it). It loads `.text`, `.rodata`, `.data` and
`.bss` from GCC/Clang objects (including the `.text.*`/`.rodata.*`/`.data.*`/
`.bss.*` variants), resolves section symbols and the common x86-64 relocations,
and ignores `.eh_frame`, TLS and the C++ runtime sections. An archive member is
pulled in only when it defines a still-undefined symbol. `-L` and `--link-lib`
select a third-party library (`--link-lib SDL3`); the binary records the
library's SONAME. On Windows the same `--linker own` path parses COFF objects
and emits a non-PIE PE32+ image, with the runtime's UCRT calls imported from
`ucrtbase.dll` and the Windows API from `kernel32.dll`; a generated `_start`
calls `main` and `ExitProcess`. On macOS it closes an `MH_OBJECT` into a
non-PIE `MH_EXECUTE` and writes the ad-hoc signature the kernel verifies.

`oskel build --linker own --link-object helper.o` is the same capability
through the build command. The linker is opt-in (PHASE 10.1/10.2) and closes
hosted images for `x86_64-linux-sysv`, `x86_64-windows-win64` and
`x86_64-macos-sysv` (the aliases `linux-x64`, `windows-x64` and `macos-x64`
work too). The linker core is host-independent, so a Linux host can emit all
three; a hosted Linux link still reads the target libc's symbols to verify
them. `--linker host` keeps the `$CC` path. See [language.md](language.md) §15
for the flags and [linker.md](linker.md) for the design.

## oskelv (the image verifier)

`oskelv` reads a `.oskc` image and says whether it is sound and, given a
policy, whether the host permits what it asks for. It never runs the program and
never compiles it, which is the point: an artifact is verified by a binary that
did not produce it.

```sh
./build/oskelc -c examples/hello.oskl -o /tmp/hello.oskc
./build/oskelv /tmp/hello.oskc                     # verify (exit 65 when it fails)
./build/oskelv /tmp/hello.oskc --manifest          # ... and print what it declares
./build/oskelv /tmp/hello.oskc --manifest --json   # the same, as JSON
./build/oskelv plugin.oskc --policy plugin.policy  # verify, then enforce a policy
./build/oskelv /tmp/hello.oskc --no-ir             # skip the SSA half
```

The checks are the format (the loader's own validation, reused), every `asm fn`
body (asked of the assembler, so the vocabulary has one owner), the declared
types against the frame, and the chunk lifting to a verifiable SSA. `--policy`
adds the capability check: exit `65` means the image does not verify and `77`
means it verifies but the policy refuses it, because a host that loads plugins
has to tell a corrupt artifact from a forbidden one. The manifest, the policy
format and the exit codes are in [oskelv.md](oskelv.md).

## bindgen (the C binding generator)

A full `build.sh` or CMake build also produces `bindgen` (`bindgen.exe` on
Windows) next to the engine. The implementation is the Oskel program in
`tools/bindgen/src`; the engine compiles it to a hosted image, so it does not
start the VM. It reads a C header and writes an Oskel `extern "C"` module, so a
C library can be called from Oskel without writing the signatures by hand:

```sh
./build/bindgen mylib.h -o mylib.oskl
```

With CMake it is built in the build directory (`build/bindgen` in the default
layout), and the manual build runs the same command after `build/oskel`
exists:

```sh
OSKEL_MODULE_ROOT="$PWD/tools/bindgen/src" ./build/oskel build \
    tools/bindgen/src/bindgen/main.oskl --mode hosted --linker own -o build/bindgen
```

The image does not need the source tree at run time. `bindgen` only transforms
text, so it asks no engine for anything.

See [bindgen.md](bindgen.md) for the C → Oskel type mapping and what is
skipped, and [cxxbind.md](cxxbind.md) for the C++ bridge (`bindgen --cxx`).

## oskelp (the project and package manager)

`oskelp` is the Cargo-style project layer: a manifest (`oskel.toml`), a
lockfile, dependency resolution (path and local-registry) and the
`new`/`init`/`add`/`remove`/`package`/`publish`/`yank`/`update`/`outdated`/
`build`/`run`/`check`/`test`/`bench`/`metadata` workflow. The implementation
is the Oskel program in `tools/oskelp/src`; the engine compiles it to a hosted
image, so the executable does not start the VM. The installed package still
ships the source under `share/oskelp/src` for the project suite. It drives `oskel` and
`oskelc` as child processes, so the engine carries no project or dependency
policy; set `$OSKEL` and `$OSKELC` when the tools are not on `PATH` (the
test/e2e scripts do, and an installed package puts them in the same `bin`).
From a build tree where `build/` is not on `PATH`, export them first:

```sh
export OSKEL="$PWD/build/oskel" OSKELC="$PWD/build/oskelc"
./build/oskelp new hello
cd hello
../build/oskelp add utils --path ../utils  # ../utils is another package
../build/oskelp add utils --git https://example.com/utils --tag v0.1.0
../build/oskelp add text                    # the latest registry release
../build/oskelp add json --version "^1.0.0"  # an explicit requirement
../build/oskelp run          # the VM, for the fast development loop
../build/oskelp build        # target/hello, the native binary
../build/oskelp package      # target/hello-0.1.0.oskpkg, runnable by oskel
../build/oskelp test         # @Test functions or std.test suites under tests/
../build/oskelp test greets  # only tests whose file or @Test name matches
../build/oskelp bench        # time the programs under benches/
../build/oskelp bench arrays --iterations 5  # best of five runs
../build/oskelp metadata     # the project graph as JSON, for tooling
../build/oskelp fmt --check  # report .oskl files that are not formatted
../build/oskelp outdated     # registry updates available to the lockfile
../build/oskelp update       # move registry pins to newer versions
../build/oskelp update text --precise 1.0.2  # pin one registry version
../build/oskelp yank text --version 1.0.1   # hide a broken release
```

`oskelp publish --registry <dir>` copies the current package into a local
registry, so another project can depend on its version; `oskelp yank` hides a
published version without deleting it (an existing lockfile pin keeps working,
and `--undo` restores it). A `[workspace]` manifest in the project root shares
one `oskel.lock`, one `.oskel/deps` and one `target/` across its members;
`oskelp build`, `check` and `test` cover every member at the root, and
`--package`/`-p <name>` selects one. See
[oskelp.md](oskelp.md) for the project layout, the manifest, the dependency
model, workspaces, the registry layout and every command.

Tests can use the built-in `@Test` attribute, which `oskelp test` runs one
function per process, or the `std.test` explicit runner (`run`, nested
`suite`, `beforeAll`/`afterAll`, `beforeEach`/`afterEach` and assertions). The
runner is pure Oskel, so it needs no annotation processor; a file that uses it
is an ordinary program and `oskelp test` uses its exit code.

## oskeldoc (the documentation generator)

`oskeldoc` renders the documentation comments of Oskel modules to Markdown, or
to the JSON model the compiler produces. The implementation is the Oskel
program in `tools/oskeldoc/src`; the engine compiles it to a hosted image, so
the executable does not start the VM. The installed package still ships the
source under `share/oskeldoc/src`. The compiler stays the only parser: the tool
asks `oskel --docs-json` for each module and renders the model, so it needs
`oskel` on `PATH` or in `$OSKEL` when it runs outside the build tree:

```sh
export OSKEL="$PWD/build/oskel"   # or put build/ on PATH
```

A `/** ... */` or `///` comment documents the declaration that follows it. The
body is Markdown with JavaDoc tags (`@param`, `@return`, `@raises`, `@since`,
`@deprecated`, `@see`, `@example`) and inline `{@link X}`/`{@code X}`:

```sh
./build/oskeldoc std/math.oskl                 # one page on stdout
./build/oskeldoc --out docs/std std            # a tree, one page per module
./build/oskeldoc --format json std/math.oskl   # the model, for tooling
./build/oskeldoc --format html --out docs/std std  # a semantic HTML tree
./build/oskeldoc --strict --out docs/std std   # fail on a mismatched @param
```

The text is compile-time metadata: it is not stored in the bytecode, so a
program with or without doc comments produces the same image. See
[oskeldoc.md](oskeldoc.md) for the tags, the JSON schema and the warnings.

## oskelint (the linter)

`oskelint` reports suspicious but legal code. The first rule, `builtin-shadow`,
warns when a declaration replaces a builtin — legal, and the standard library
relies on it, which is why the check lives in a tool instead of the compiler:

```sh
./build/oskelint mylib.oskl      # report the diagnostics on stdout
./build/oskelint --list-rules    # the rule names
```

A lint warning exits 0; it never fails a build. See [oskelint.md](oskelint.md)
for the rules and where the builtin names come from.

## oskel-fmt (the formatter)

`oskel-fmt` rewrites a source into one canonical layout. It uses the
compiler's own token stream, so it changes whitespace only: strings, escapes,
interpolations and comments survive byte for byte, and the formatted file
compiles to the same token stream as the original. The same command line is
reachable as `oskel fmt`:

```sh
./build/oskel-fmt mylib.oskl          # rewrite in place
./build/oskel-fmt --check mylib.oskl  # report the files that would change
./build/oskel-fmt - < mylib.oskl      # standard input to standard output
./build/oskel fmt mylib.oskl          # the same through the engine
```

`--check` exits `1` when a file would change, so it can gate a CI job. The
layout is idempotent; spacing around `<`/`>` and `?`/`:` is preserved because
only a parser can tell a generic call from a comparison and a ternary from an
optional type. See [oskel-fmt.md](oskel-fmt.md).

## Shell completions

The Linux and macOS packages install static completions for `oskel`, `oskelp`
and `oskel-fmt` for bash, zsh and fish:

```sh
/usr/share/bash-completion/completions/{oskel,oskelp,oskel-fmt}
/usr/share/zsh/site-functions/_{oskel,oskelp,oskel-fmt}
/usr/share/fish/vendor_completions.d/{oskel,oskelp,oskel-fmt}.fish
```

The macOS payload uses the same tree under `/usr/local/share`. The files are
static on purpose: `oskelp` is an Oskel program, so a completion that ran the
tool on every Tab would pay a VM start. They follow `oskel --help`,
`oskelc --help`, `oskelp --help` and `oskel-fmt --help`; a new command or option
belongs in the matching file. From a checkout:

```sh
source packaging/completions/oskelp.bash
```

Windows has no shell completion file; PowerShell users can rely on `Get-Help`
and the help output.

## oskel-lsp (the language server)

`oskel-lsp` speaks the Language Server Protocol over stdin/stdout. It publishes
the front-end compiler's parse errors, compile errors and warnings, and formats
through the same core as `oskel-fmt`, so an editor sees what the CLI sees:

```sh
oskel-lsp --stdio
```

It links no VM, no JIT and no AOT backend. The capability table, and the Neovim
and VS Code setup, are in [oskel-lsp.md](oskel-lsp.md). Editor extensions live
in two repositories beside this one:
[oskel-lang/oskel-vscode](https://github.com/oskel-lang/oskel-vscode) and
[oskel-lang/oskel-netbeans](https://github.com/oskel-lang/oskel-netbeans).
