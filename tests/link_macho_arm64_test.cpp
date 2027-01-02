// Structural test for the arm64 Mach-O executable (PHASE 10.3f.2b). Links a
// hand-written arm64 `MH_OBJECT` with one `bl` to an import and checks the
// header, the `adrp`/`ldr`/`br` stub, the `bl` displacement and the load
// commands. The image is not executed here: the arm64 runtime is a later step.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "native/codegen.h"
#include "native/link.h"
#include "native/macho.h"
#include "native/object.h"
#include "native/target.h"

static int g_failures = 0;

static void check(bool condition, const char* what) {
  if (!condition) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  } else {
    std::printf("ok: %s\n", what);
  }
}

static std::uint32_t read32(const std::vector<std::uint8_t>& b, std::size_t off) {
  return static_cast<std::uint32_t>(b[off]) | (static_cast<std::uint32_t>(b[off + 1]) << 8) |
         (static_cast<std::uint32_t>(b[off + 2]) << 16) |
         (static_cast<std::uint32_t>(b[off + 3]) << 24);
}

static std::uint64_t read64(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(b[off + i]) << (8 * i);
  return v;
}

static void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
  b.push_back(static_cast<std::uint8_t>(v & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
  b.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
}

static std::string fixedName(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::string s;
  for (std::size_t i = 0; i < 16 && b[off + i] != 0; ++i) {
    s.push_back(static_cast<char>(b[off + i]));
  }
  return s;
}

static std::size_t findCommand(const std::vector<std::uint8_t>& b, std::uint32_t want) {
  const std::uint32_t ncmds = read32(b, 16);
  std::size_t at = 32;
  for (std::uint32_t i = 0; i < ncmds; ++i) {
    if (read32(b, at) == want) return at;
    at += read32(b, at + 4);
  }
  return 0;
}

struct Section {
  bool found = false;
  std::uint64_t addr = 0;
  std::uint64_t size = 0;
  std::uint32_t offset = 0;
  std::uint32_t align = 0;
  std::uint32_t reserved2 = 0;
};

static Section findSection(const std::vector<std::uint8_t>& b, const char* segName,
                           const char* sectName) {
  const std::uint32_t ncmds = read32(b, 16);
  std::size_t at = 32;
  for (std::uint32_t i = 0; i < ncmds; ++i) {
    const std::uint32_t cmd = read32(b, at);
    const std::uint32_t size = read32(b, at + 4);
    if (cmd == 0x19) {
      const std::uint32_t nsects = read32(b, at + 64);
      std::size_t sect = at + 72;
      for (std::uint32_t s = 0; s < nsects; ++s) {
        if (fixedName(b, sect) == sectName && fixedName(b, sect + 16) == segName) {
          Section out;
          out.found = true;
          out.addr = read64(b, sect + 32);
          out.size = read64(b, sect + 40);
          out.offset = read32(b, sect + 48);
          out.align = read32(b, sect + 52);
          out.reserved2 = read32(b, sect + 72);
          return out;
        }
        sect += 80;
      }
    }
    at += size;
  }
  return Section{};
}

static void testArm64Executable() {
  // `bl write` (the import) followed by `ret`.
  std::vector<std::uint8_t> text;
  put32(text, 0x94000000);  // bl write
  put32(text, 0xD65F03C0);  // ret

  std::vector<ExternalRef> refs = {{0, "write", true, RelocKind::Branch26}};
  std::vector<ExportedSymbol> exports = {{"main", 0}};
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, refs, exports);

  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);

  check(image.size() > 32, "arm64 image is not empty");
  if (image.size() < 32) return;
  check(read32(image, 0) == 0xFEEDFACFu, "arm64 image magic is MH_MAGIC_64");
  check(read32(image, 4) == 0x0100000Cu, "arm64 image cputype is CPU_TYPE_ARM64");
  check(read32(image, 8) == 0u, "arm64 image cpusubtype is ARM64_ALL");
  check(read32(image, 12) == 2u, "arm64 image filetype is MH_EXECUTE");
  check(read32(image, 16) == 14u, "arm64 image has fourteen load commands");

  const Section textSection = findSection(image, "__TEXT", "__text");
  const Section stubs = findSection(image, "__TEXT", "__stubs");
  const Section got = findSection(image, "__DATA", "__got");
  check(textSection.found, "arm64 image has __text");
  check(stubs.found, "arm64 image has __stubs");
  check(got.found, "arm64 image has __got");
  if (!textSection.found || !stubs.found || !got.found) return;

  check(stubs.size == 12u, "arm64 stub is twelve bytes");
  check(stubs.reserved2 == 12u, "arm64 stub stride is twelve bytes");
  check(got.size == 8u, "arm64 __got slot is eight bytes");

  // arm64 macOS maps memory in 16 KiB pages, so a segment boundary that is only
  // 4 KiB aligned puts `__TEXT` executable and `__DATA` writable inside one
  // hardware page and the kernel kills the image at exec -- while `codesign`
  // still calls it valid, because it hashes 4 KiB pages. This is the only place
  // that can be caught without an arm64 host.
  bool segmentsAligned = true;
  for (std::uint32_t i = 0, at = 32; i < read32(image, 16); ++i) {
    const std::uint32_t size = read32(image, at + 4);
    if (read32(image, at) == 0x19u && fixedName(image, at + 8) != "__LINKEDIT") {
      if (read64(image, at + 24) % 0x4000 != 0 || read64(image, at + 40) % 0x4000 != 0) {
        segmentsAligned = false;
      }
    }
    at += size;
  }
  check(segmentsAligned, "arm64 segments start on a 16 KiB boundary");

  const std::uint32_t adrp = read32(image, stubs.offset);
  const std::uint32_t ldr = read32(image, stubs.offset + 4);
  const std::uint32_t br = read32(image, stubs.offset + 8);
  check(br == 0xD61F0200u, "arm64 stub ends with br x16");
  check(ldr == 0xF9400210u, "arm64 stub loads the GOT slot through x16");
  check((adrp & 0x1Fu) == 16u, "arm64 stub adrp targets x16");
  // Recompute the adrp page delta from the section addresses.
  const std::uint64_t stubVmaddr = stubs.addr;
  const std::uint64_t slotVmaddr = got.addr;
  const std::int64_t delta =
      static_cast<std::int64_t>((slotVmaddr & ~0xFFFull) - (stubVmaddr & ~0xFFFull));
  const std::uint32_t pages = static_cast<std::uint32_t>(delta >> 12);
  const std::uint32_t expectedAdrp =
      0x90000000u | ((pages & 3u) << 29) | (((pages >> 2) & 0x7FFFFu) << 5) | 16u;
  check(adrp == expectedAdrp, "arm64 stub adrp names the GOT page");

  const std::uint32_t branch = read32(image, textSection.offset);
  check((branch >> 26) == 0x25u, "arm64 text starts with a bl");
  const std::uint32_t imm26 = branch & 0x03FFFFFFu;
  const std::uint32_t expectedImm =
      static_cast<std::uint32_t>((stubs.offset - textSection.offset) / 4) & 0x03FFFFFFu;
  check(imm26 == expectedImm, "arm64 bl reaches the stub");

  // arm64 macOS requires position independence and kills a non-PIE image at
  // exec with no diagnostic, so the flag is what a host without an arm64 kernel
  // can check. `MH_NOUNDEFS` comes with it: every import is bound at load.
  check(read32(image, 24) == 0x200085u,
        "arm64 image is PIE (MH_NOUNDEFS | MH_DYLDLINK | MH_TWOLEVEL | MH_PIE)");

  check(findCommand(image, 0x26) != 0, "arm64 image has LC_FUNCTION_STARTS");
  check(findCommand(image, 0x1D) != 0, "arm64 image has LC_CODE_SIGNATURE");
  // 11 is the first macOS release that runs arm64, so the loader refuses an
  // arm64 image whose deployment target is below it: the command names 11.0
  // and not the 10.15 an x86-64 image keeps.
  const std::size_t build = findCommand(image, 0x32);
  check(build != 0, "arm64 image has LC_BUILD_VERSION");
  if (build != 0) {
    check(read32(image, build + 8) == 1u, "arm64 build version names platform macOS");
    check(read32(image, build + 12) == ((11u << 16) | 0u),
          "arm64 image names macOS 11.0 as its deployment target");
  }
}

// `-r`: the merge is arch-agnostic, so an arm64 object goes through it and the
// result is a valid input for the executable link. It was rejected until the
// emitter needed it, and a comment in `isOwnLinkerTarget` still said so.
static void testArm64Relocatable() {
  std::vector<std::uint8_t> text;
  put32(text, 0x94000000);  // bl write
  put32(text, 0xD65F03C0);  // ret
  std::vector<ExternalRef> refs = {{0, "write", true, RelocKind::Branch26}};
  std::vector<ExportedSymbol> exports = {{"main", 0}};
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, refs, exports);

  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> merged = linkRelocatableMachO(inputs, options);

  check(read32(merged, 4) == 0x0100000Cu, "arm64 merged object keeps CPU_TYPE_ARM64");
  check(read32(merged, 8) == 0u, "arm64 merged object keeps ARM64_ALL");
  check(read32(merged, 12) == 1u, "arm64 merged object is MH_OBJECT");

  const std::vector<LinkInput> again = {{"merged", merged}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(again, options);
  const Section textSection = findSection(image, "__TEXT", "__text");
  check(textSection.found, "the executable linked from a merged object has __text");
  if (textSection.found) {
    // The linker retargets the branch at the `__stubs` entry, so the word keeps
    // its `bl` opcode and loses the placeholder displacement.
    check((read32(image, textSection.offset) >> 26) == 0x25u,
          "the merged object's bl becomes a bl to the stub");
  }
  check(findSection(image, "__DATA", "__got").found,
        "the executable linked from a merged object binds its import");
}

// `__unwind_info` and `LC_FUNCTION_STARTS`: the linker turns the object's
// `__compact_unwind` entries into the output-only table and rebuilds the start
// table from the local `__text` symbols.
// An arm64 data reference is `adrp` + `add`/`ldr` (PHASE 10.3f.2): the object
// names its block with one local `oskel_data` symbol and the linker resolves
// the page and the offset inside it. A wrong field is a wrong address that no
// structural check would notice, so both halves are decoded from the image.
static void testArm64DataReferences() {
  std::vector<std::uint8_t> text;
  put32(text, 0x90000000);  // adrp x0, oskel_data@PAGE
  put32(text, 0x91000000);  // add  x0, x0, #0   (oskel_data@PAGEOFF)
  put32(text, 0xF9400001);  // ldr  x1, [x0]     (oskel_data@PAGEOFF)
  put32(text, 0xD65F03C0);  // ret
  std::vector<ExternalRef> refs = {
      {0, "", false, RelocKind::Page21, true, 0},
      {4, "", false, RelocKind::PageOff12, true, 0},
      {8, "", false, RelocKind::PageOff12, true, 0},
  };
  std::vector<ExportedSymbol> exports = {{"main", 0}};
  const std::vector<std::uint8_t> data = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, refs, exports, {}, data);

  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);

  const Section dataSection = findSection(image, "__DATA", "__data");
  const Section textSection = findSection(image, "__TEXT", "__text");
  check(dataSection.found, "arm64 image has __DATA,__data");
  check(textSection.found, "arm64 image has __text");
  if (!dataSection.found || !textSection.found) return;
  check(dataSection.size == 8, "arm64 __data carries the whole block");
  check(read64(image, dataSection.offset) == 0x8877665544332211ull,
        "arm64 __data carries the block bytes");

  const std::uint32_t adrp = read32(image, textSection.offset);
  const std::int64_t raw =
      static_cast<std::int64_t>(((adrp >> 5) & 0x7FFFFu) << 2 | ((adrp >> 29) & 3u));
  const std::int64_t pages = (raw & (1 << 20)) ? raw - (1 << 21) : raw;
  const std::uint64_t fieldPage = textSection.addr & ~0xFFFull;
  check(fieldPage + static_cast<std::uint64_t>(pages << 12) == (dataSection.addr & ~0xFFFull),
        "adrp names the page of __data");

  const std::uint32_t add = read32(image, textSection.offset + 4);
  check(((add >> 10) & 0xFFFu) == (dataSection.addr & 0xFFFu),
        "the add immediate carries the offset inside the page");

  const std::uint32_t ldr = read32(image, textSection.offset + 8);
  check(static_cast<std::uint64_t>((ldr >> 10) & 0xFFFu) * 8u == (dataSection.addr & 0xFFFu),
        "the ldr immediate is scaled by its access size");
}

// Two objects, each with its own writable block: the merge renames each
// object's local `oskel_data` (a duplicate otherwise) and every reference keeps
// naming the block of the object that made it.
static void testArm64RelocatableData() {
  const auto makeObject = [](std::uint8_t first, const char* fn) {
    std::vector<std::uint8_t> text;
    put32(text, 0x90000000);  // adrp x0, oskel_data@PAGE
    put32(text, 0x91000000);  // add  x0, x0, #0
    put32(text, 0xD65F03C0);  // ret
    std::vector<ExternalRef> refs = {
        {0, "", false, RelocKind::Page21, true, 0},
        {4, "", false, RelocKind::PageOff12, true, 0},
    };
    std::vector<ExportedSymbol> exports = {{fn, 0}};
    const std::vector<std::uint8_t> data = {first, first, first, first, first, first, first, first};
    return buildRelocatableObject(Target::macArm64(), text, {}, refs, exports, {}, data);
  };
  std::vector<LinkInput> inputs = {{"a", makeObject(0xAA, "first")},
                                   {"b", makeObject(0xBB, "second")}};

  LinkOptions options;
  options.target = Target::macArm64();
  const std::vector<std::uint8_t> merged = linkRelocatableMachO(inputs, options);
  const std::vector<LinkInput> again = {{"merged", merged}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(again, options);

  const Section dataSection = findSection(image, "__DATA", "__data");
  const Section textSection = findSection(image, "__TEXT", "__text");
  check(dataSection.found, "a merged arm64 image has __DATA,__data");
  if (!dataSection.found || !textSection.found) return;
  check(dataSection.size == 16, "the merged __data holds both blocks");
  check(read64(image, dataSection.offset) == 0xAAAAAAAAAAAAAAAAull,
        "the first block keeps its bytes");
  check(read64(image, dataSection.offset + 8) == 0xBBBBBBBBBBBBBBBBull,
        "the second block keeps its bytes");

  // The first object's text starts at __text + 0, the second's at its aligned
  // offset; each pair must name the page of its own block.
  const auto pageOf = [&](std::size_t at) {
    const std::uint32_t adrp = read32(image, at);
    const std::int64_t raw =
        static_cast<std::int64_t>(((adrp >> 5) & 0x7FFFFu) << 2 | ((adrp >> 29) & 3u));
    const std::int64_t pages = (raw & (1 << 20)) ? raw - (1 << 21) : raw;
    const std::uint64_t fieldAddr =
        textSection.addr + static_cast<std::uint64_t>(at - textSection.offset);
    return (fieldAddr & ~0xFFFull) + static_cast<std::uint64_t>(pages << 12);
  };
  const auto offsetOf = [&](std::size_t at) {
    return static_cast<std::uint64_t>((read32(image, at) >> 10) & 0xFFFu);
  };
  check(textSection.offset % 4096u == 0, "an arm64 Mach-O merge page-aligns __text");
  check(textSection.align == 12u, "the merged __text declares 4 KiB alignment");
  const std::size_t secondText = textSection.offset + 4096;  // each input page-aligned
  check(pageOf(textSection.offset) == (dataSection.addr & ~0xFFFull),
        "the first object's adrp names the page of __data");
  check(offsetOf(textSection.offset + 4) == (dataSection.addr & 0xFFFu),
        "the first object's add names its own block");
  check(pageOf(secondText) == (dataSection.addr & ~0xFFFull),
        "the second object's adrp names the page of __data");
  check(offsetOf(secondText + 4) == ((dataSection.addr + 8) & 0xFFFu),
        "the second object's add names the second block");
}

static void testArm64UnwindExecutable() {
  std::vector<std::uint8_t> text;
  for (int i = 0; i < 4; ++i) put32(text, 0xD65F03C0);  // four rets
  std::vector<Arm64Function> functions = {{0, 8, true}, {8, 16, false}};
  std::vector<ExportedSymbol> exports = {{"main", 0}};
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, {}, exports, {}, {}, functions);

  LinkOptions options;
  options.target = Target::macArm64();
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);

  const Section textSection = findSection(image, "__TEXT", "__text");
  const Section unwind = findSection(image, "__TEXT", "__unwind_info");
  check(textSection.found, "unwind image has __text");
  check(unwind.found, "unwind image has __TEXT,__unwind_info");
  if (!textSection.found || !unwind.found) return;

  check(read32(image, unwind.offset) == 1u, "unwind_info version is 1");
  check(read32(image, unwind.offset + 24) == 2u, "the index is one page plus a sentinel");
  const std::uint32_t page = read32(image, unwind.offset + 32);
  check(read32(image, unwind.offset + page) == 2u, "the page is UNWIND_SECOND_LEVEL_REGULAR");
  check((read32(image, unwind.offset + page + 4) >> 16) == 2u, "the page holds both functions");
  check(read32(image, unwind.offset + page + 8) == textSection.offset, "the first entry is __text");
  check(read32(image, unwind.offset + page + 12) == 0x02000001u,
        "the first entry is a frame with x19/x20");
  check(read32(image, unwind.offset + page + 16) == textSection.offset + 8u,
        "the second entry follows the first");
  check(read32(image, unwind.offset + page + 20) == 0x02000000u,
        "the second entry is a frame with no saved pair");

  const std::size_t cmd = findCommand(image, 0x26);
  check(cmd != 0, "unwind image has LC_FUNCTION_STARTS");
  if (cmd == 0) return;
  const std::uint32_t dataoff = read32(image, cmd + 8);
  const std::uint32_t datasize = read32(image, cmd + 12);
  check(datasize >= 3u, "the start table is not empty");
  std::size_t at = dataoff;
  const auto uleb = [&]() {
    std::uint64_t value = 0;
    int shift = 0;
    while (true) {
      const std::uint8_t byte = image[at++];
      value |= static_cast<std::uint64_t>(byte & 0x7Fu) << shift;
      if ((byte & 0x80u) == 0) break;
      shift += 7;
    }
    return value;
  };
  check(uleb() == textSection.offset, "the first start is __text");
  check(uleb() == 8u, "the second start is the next function");
  check(uleb() == 0u, "the table is terminated");
}

// `adrLong` computes `adrp`/`add` from section offsets, so an arm64 image whose
// `__text` starts mid-page hands every global read an address one page residue
// off -- a segfault on the first `print`. The ELF object declares
// `sh_addralign` 4096 for this and `build_arm64_linux` runs it under qemu; the
// Mach-O half needs the same rule, and it is pinned here because this test runs
// on every host.
static void testArm64TextPageAlignment() {
  std::vector<std::uint8_t> text;
  put32(text, 0xD65F03C0);  // ret
  std::vector<ExternalRef> refs;
  std::vector<LinkInput> inputs = {
      {"only", buildRelocatableObject(Target::macArm64(), text, {}, refs, {{"main", 0}}, {},
                                      {1, 2, 3, 4, 5, 6, 7, 8})}};

  LinkOptions options;
  options.target = Target::macArm64();
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);
  const Section textSection = findSection(image, "__TEXT", "__text");
  check(textSection.found, "an arm64 image has __TEXT,__text");
  if (!textSection.found) return;
  check(textSection.offset % 4096u == 0, "arm64 __text starts on a 4 KiB boundary");
  check(textSection.addr % 4096u == 0, "arm64 __text is mapped page-aligned");
  check(textSection.align == 12u, "arm64 __text declares 4 KiB alignment");

  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, {}, {{"main", 0}}, {}, {1, 2, 3, 4});
  const Section objectText = findSection(object, "__TEXT", "__text");
  check(objectText.found, "an arm64 object has __TEXT,__text");
  if (!objectText.found) return;
  check(objectText.offset % 4096u == 0, "the arm64 object page-aligns __text");
  check(objectText.align == 12u, "the arm64 object declares 4 KiB alignment");
}

// A `MH_DYLIB` on arm64: `__TEXT` at 0, no `__PAGEZERO`, segments on 16 KiB
// boundaries, `LC_ID_DYLIB` and the export trie `dlsym` reads. The arm64
// lowering does not emit `export fn` wrappers yet, so this is the structural
// half: the container the writer produces, checked on every host.
static void testArm64SharedLibrary() {
  std::vector<std::uint8_t> text;
  put32(text, 0xD65F03C0);  // ret, the entry point
  put32(text, 0xD65F03C0);  // ret, a second entry point
  std::vector<ExportedSymbol> exports = {{"add", 0}, {"oskel_module_init", 4}};
  const std::vector<std::uint8_t> object =
      buildRelocatableObject(Target::macArm64(), text, {}, {}, exports);

  LinkOptions options;
  options.target = Target::macArm64();
  options.shared = true;
  options.soname = "libexpfn.dylib";
  options.exports = {"add", "oskel_module_init"};
  std::vector<LinkInput> inputs = {{"object", object}};
  const std::vector<std::uint8_t> image = linkMachOExecutable(inputs, options);

  check(read32(image, 4) == 0x0100000Cu, "arm64 dylib keeps CPU_TYPE_ARM64");
  check(read32(image, 12) == 6u, "arm64 dylib filetype is MH_DYLIB");
  check(findCommand(image, 0x80000028) == 0, "arm64 dylib has no LC_MAIN");
  const std::size_t idDylib = findCommand(image, 0xD);
  check(idDylib != 0, "arm64 dylib has LC_ID_DYLIB");
  if (idDylib != 0) {
    const std::uint32_t nameOffset = read32(image, idDylib + 8);
    check(std::string(reinterpret_cast<const char*>(image.data() + idDylib + nameOffset)) ==
              "libexpfn.dylib",
          "arm64 dylib records its install name");
  }

  // `__TEXT` at 0 and no guard page: dyld picks the address.
  bool textAtZero = false;
  bool pageZero = false;
  const std::uint32_t count = read32(image, 16);
  std::size_t command = 32;
  for (std::uint32_t i = 0; i < count; ++i) {
    if (read32(image, command) == 0x19) {
      const std::string name(reinterpret_cast<const char*>(image.data() + command + 8));
      if (name == "__TEXT" && read64(image, command + 24) == 0) textAtZero = true;
      if (name == "__PAGEZERO") pageZero = true;
    }
    command += read32(image, command + 4);
  }
  check(textAtZero, "arm64 dylib starts __TEXT at 0");
  check(!pageZero, "arm64 dylib has no __PAGEZERO");

  // The 16 KiB segment boundary is what keeps `__TEXT` executable and `__DATA`
  // writable out of one hardware page, which the kernel kills at exec.
  bool aligned = true;
  command = 32;
  for (std::uint32_t i = 0; i < count; ++i) {
    if (read32(image, command) == 0x19) {
      const std::uint64_t fileoff = read64(image, command + 40);
      const std::uint64_t vmsize = read64(image, command + 32);
      if (fileoff % 0x4000u != 0 || vmsize % 0x4000u != 0) aligned = false;
    }
    command += read32(image, command + 4);
  }
  check(aligned, "arm64 dylib segments are 16 KiB aligned");

  const std::size_t dyldInfo = findCommand(image, 0x80000022);
  check(dyldInfo != 0 && read32(image, dyldInfo + 44) != 0, "arm64 dylib publishes an export trie");
  check(findCommand(image, 0x1D) != 0, "arm64 dylib carries its signature");
}

int main() {
  testArm64Executable();
  testArm64TextPageAlignment();
  testArm64Relocatable();
  testArm64DataReferences();
  testArm64RelocatableData();
  testArm64UnwindExecutable();
  testArm64SharedLibrary();
  if (g_failures != 0) {
    std::printf("%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("all arm64 executable checks passed\n");
  return 0;
}
