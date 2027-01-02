#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "native/target.h"

/**
 * PHASE 10: the project's own linker. It closes x86-64 Linux ELF objects,
 * x86-64 Windows COFF objects into PE32+ images, and x86-64 macOS Mach-O
 * objects into signed Mach-O executables.
 *
 * `native/object.*` already wraps the lowered code in an ELF64 `ET_REL` object
 * with a symbol table and `.rela.text` relocations. This module closes one or
 * more such objects (and System V/GNU `ar` archives) into a dynamically linked
 * ELF64 executable, or combines them into a new `ET_REL` object. It resolves
 * the program's `main`, builds the PLT/GOT, writes the `.dynamic` table and the
 * loadable segments, and provides the `_start` that hands control to libc's
 * `__libc_start_main`.
 *
 * The executable is a non-PIE `ET_EXEC` that depends on `libc.so.6` (and
 * `libm.so.6` when the program names a symbol only libm defines), exactly like
 * the image `cc` produced before it. The linker never runs the program, so it
 * can link a Linux object from any host, provided the target's shared libraries
 * are reachable through `-L`/`LIBRARY_PATH` for the symbol check.
 *
 * Scope: the object shape `oskel build --emit-object` writes. On Linux,
 * `.text`/`.rodata`/`.data`/`.bss` are loaded (PHASE 10.2b) and archives are
 * System V/GNU `ar` (not thin archives). On Windows, COFF `.text`/`.rdata`/
 * `.data`/`.bss` are loaded and the undefined runtime symbols become imports
 * (PHASE 10.3a); relocatable COFF links are PHASE 10.3b.1; MSVC `.lib`
 * archives are handled by expandCoffArchives (PHASE 10.3b.2); short import
 * objects are rejected. A `.pdata`/`.xdata` input is loaded into the PE
 * exception directory and a `.tls` input's initial data drives the PE TLS
 * directory when the input defines `_tls_used` (PHASE 10.3b.4b); the
 * `.CRT$XL*` callback sections are concatenated in name order and bounded by
 * the linker-defined `__xl_a`/`__xl_z`.
 * The macOS Mach-O container is PHASE 10.3d: it links a hosted `MH_EXECUTE`
 * from one `MH_OBJECT`, and `-r` combines several `MH_OBJECT` inputs into a new
 * `MH_OBJECT`. The executable carries its own ad-hoc code signature
 * (`native/codesign.h`, PHASE 10.3d.3): an `LC_CODE_SIGNATURE` over a SHA-256
 * CodeDirectory of every page, so no external `codesign` step stands between
 * the linker and a runnable image. ARM64 remains a later slice. An input this
 * module does not understand is reported, never mis-linked.
 */
struct LinkError : std::exception {
  explicit LinkError(std::string message) : message(std::move(message)) {}
  std::string message;
  const char* what() const noexcept override { return message.c_str(); }
};

/**
 * One linker input. `name` is used only in diagnostics (a path, or
 * `archive(member)`); `bytes` is the file contents, either an ELF64 `ET_REL`
 * object or a System V/GNU `ar` archive.
 */
struct LinkInput {
  std::string name;
  std::vector<std::uint8_t> bytes;
};

/**
 * The PE subsystem a Windows image is written with. `Console` (3) gives the
 * process a console window; `Windows` (2) is the GUI subsystem, whose loader
 * creates no console, so a program that opens its own window does not get a
 * black `cmd` frame behind it. The ELF and Mach-O writers ignore the field.
 */
enum class PeSubsystem : std::uint16_t { Windows = 2, Console = 3 };

/**
 * The subsystem a program's Windows image is written with. A program that
 * opens a window is a GUI binary; everything else keeps the console subsystem,
 * so a `print` stays visible. The handles a GUI process inherits from a
 * terminal it was started from stay valid, so `print` still reaches that
 * terminal and only the extra console window is gone.
 */
constexpr PeSubsystem subsystemForProgram(bool windowProgram) {
  return windowProgram ? PeSubsystem::Windows : PeSubsystem::Console;
}

/** The `--subsystem` spelling: `console` or `windows`. False on any other name. */
bool parseSubsystemName(const std::string& name, PeSubsystem& out);

struct LinkOptions {
  Target target = Target::linuxX64();
  /**
   * `--link-lib` names (`SDL3` resolves `libSDL3.so`). Every library named here
   * becomes a `DT_NEEDED` entry; the symbol check uses its `.dynsym`. Ignored
   * by `linkRelocatable`, which leaves external symbols undefined.
   */
  std::vector<std::string> libraries;
  /**
   * `-L` directories, searched before `LIBRARY_PATH`, `LD_LIBRARY_PATH` and the
   * system defaults. Only the *link-time* symbol check reads them; the loader
   * finds the `DT_NEEDED` sonames at run time.
   */
  std::vector<std::string> libraryPaths;
  /** The PE subsystem; only the Windows x86-64 writer reads it. */
  PeSubsystem subsystem = PeSubsystem::Console;
  /**
   * `--pie` writes a position-independent `ET_DYN` image loaded at a random
   * base (`DT_FLAGS_1 = DF_1_PIE`), so every absolute address in it is an
   * `R_X86_64_RELATIVE` the loader resolves. Only the x86-64 Linux writer
   * reads it; the input objects must be position independent, because a
   * 32-bit absolute reference cannot be relocated at a random base.
   */
  bool pie = false;
  /**
   * `--emit-shared` closes the inputs into a shared library instead of an
   * executable (PHASE 10.6). Each container keeps its own form: ELF is `ET_DYN`
   * with no `PT_INTERP`, no `_start` and no entry point, the names in `exports`
   * defined in `.dynsym` and indexed by `.hash` so a consumer's relocation and
   * `dlsym` find them, and a `DT_SONAME` of `soname` (every absolute word is an
   * `R_X86_64_RELATIVE`, and a data import is refused because a library cannot
   * carry a copy relocation); PE is `IMAGE_FILE_DLL` with a `.reloc` table and
   * an `IMAGE_EXPORT_DIRECTORY` (PHASE 10.3f); Mach-O is an `MH_DYLIB` with
   * `LC_ID_DYLIB` and the export trie `dlsym` reads, `__TEXT` at 0 because dyld
   * slides it. A relocation that stores an absolute address is refused by the
   * Mach-O writer, which emits no rebase stream.
   */
  bool shared = false;
  /** The names a shared library defines for its consumer (`export fn`). */
  std::vector<std::string> exports;
  /**
   * The `DT_SONAME` a shared library records, or the Mach-O install name
   * (`LC_ID_DYLIB`); empty records none.
   */
  std::string soname;
};

/**
 * The (arch, os, abi) triples the own linker implements today: Linux SysV,
 * Windows Win64 and macOS SysV.
 */
bool isOwnLinkerTarget(const Target& target);

/**
 * The DLL a `--link-lib <name>` entry names on a Windows destination, or an
 * empty string when there is none. The search is the loader's: an explicit
 * path, then the `-L` directories, then `PATH`.
 *
 * A Windows vendor ships the DLL and no import library (SQLite's official
 * download is `sqlite3.dll` plus a `.def`), and the own PE writer reads the
 * DLL's export table instead of a `.lib`. This answers the same question for
 * a caller that only reports a failed host link, so the diagnosis and the
 * linker cannot disagree about where the DLL is.
 */
std::string findWindowsLibraryDll(const std::string& name,
                                  const std::vector<std::string>& libraryPaths);

/**
 * Links one or more objects (and `ar` archives) into a dynamically linked
 * ELF64 executable. An archive is searched for the members that define a
 * still-undefined symbol; a member nobody references is not pulled in.
 * Throws `LinkError` for a malformed input, a missing `main`, an unresolved
 * symbol or a relocation this phase does not lower.
 */
std::vector<std::uint8_t> linkHostedExecutable(
    const std::vector<LinkInput>& inputs, const LinkOptions& options);

/**
 * Single-object convenience overload.
 */
std::vector<std::uint8_t> linkHostedExecutable(
    const std::vector<std::uint8_t>& object, const LinkOptions& options);

/**
 * Combines one or more objects (and `ar` archives) into a new ELF64 `ET_REL`
 * object. Undefined symbols stay undefined and the relocations are preserved,
 * so the result can be linked again by either function. `--link-lib`/`-L` do
 * not apply: a relocatable link does not resolve external symbols.
 */
std::vector<std::uint8_t> linkRelocatable(
    const std::vector<LinkInput>& inputs, const LinkOptions& options);
