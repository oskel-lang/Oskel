// Structural test for the project's own linker (PHASE 10.1): builds an ELF64
// `ET_REL` object with the existing emitter, links it into a hosted executable
// and verifies the header, the segments, the dynamic table, the PLT/GOT and the
// `_start` prelude against the ELF/x86-64 specification.
//
// The image is not executed here; `tests/build_hosted_own.cmake` runs the real
// fixtures on the VM and as a linked binary. This test only needs a host where
// the target libc is visible for the symbol check, so the image cases are
// Linux-only; the target predicates run everywhere.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

#include "native/codegen.h"
#include "native/link.h"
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

static std::uint16_t read16(const std::vector<std::uint8_t>& b, std::size_t off) {
  return static_cast<std::uint16_t>(b[off] | (b[off + 1] << 8));
}

static std::uint32_t read32(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[off + i]) << (8 * i);
  return v;
}

static std::uint64_t read64(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(b[off + i]) << (8 * i);
  return v;
}

static std::string readString(const std::vector<std::uint8_t>& b, std::size_t off) {
  std::string text;
  while (off < b.size() && b[off] != 0) text.push_back(static_cast<char>(b[off++]));
  return text;
}

struct SectionView {
  std::string name;
  std::uint32_t type = 0;
  std::uint64_t flags = 0;
  std::uint64_t addr = 0;
  std::uint64_t offset = 0;
  std::uint64_t size = 0;
  std::uint32_t link = 0;
  std::uint32_t info = 0;
  std::uint64_t entsize = 0;
};

[[maybe_unused]] static std::vector<SectionView> readSections(
    const std::vector<std::uint8_t>& image) {
  std::vector<SectionView> sections;
  const std::uint64_t shoff = read64(image, 40);
  const std::uint16_t shnum = read16(image, 60);
  const std::uint16_t shstrndx = read16(image, 62);
  const std::uint64_t shstr = read64(image, shoff + static_cast<std::uint64_t>(shstrndx) * 64 + 24);
  for (std::uint16_t i = 0; i < shnum; ++i) {
    const std::uint64_t entry = shoff + static_cast<std::uint64_t>(i) * 64;
    SectionView view;
    view.name = readString(image, shstr + read32(image, entry));
    view.type = read32(image, entry + 4);
    view.flags = read64(image, entry + 8);
    view.addr = read64(image, entry + 16);
    view.offset = read64(image, entry + 24);
    view.size = read64(image, entry + 32);
    view.link = read32(image, entry + 40);
    view.info = read32(image, entry + 44);
    view.entsize = read64(image, entry + 56);
    sections.push_back(std::move(view));
  }
  return sections;
}

static const SectionView* findSection(const std::vector<SectionView>& sections,
                                      const std::string& name) {
  for (const SectionView& section : sections) {
    if (section.name == name) return &section;
  }
  return nullptr;
}

struct PhdrView {
  std::uint32_t type = 0;
  std::uint32_t flags = 0;
  std::uint64_t offset = 0;
  std::uint64_t vaddr = 0;
  std::uint64_t filesz = 0;
  std::uint64_t memsz = 0;
};

[[maybe_unused]] static std::vector<PhdrView> readPhdrs(const std::vector<std::uint8_t>& image) {
  std::vector<PhdrView> headers;
  const std::uint64_t phoff = read64(image, 32);
  const std::uint16_t phentsize = read16(image, 54);
  const std::uint16_t phnum = read16(image, 56);
  for (std::uint16_t i = 0; i < phnum; ++i) {
    const std::uint64_t entry = phoff + static_cast<std::uint64_t>(i) * phentsize;
    PhdrView view;
    view.type = read32(image, entry);
    view.flags = read32(image, entry + 4);
    view.offset = read64(image, entry + 8);
    view.vaddr = read64(image, entry + 16);
    view.filesz = read64(image, entry + 32);
    view.memsz = read64(image, entry + 40);
    headers.push_back(view);
  }
  return headers;
}

[[maybe_unused]] static std::vector<std::pair<std::int64_t, std::uint64_t>> readDynamic(
    const std::vector<std::uint8_t>& image, const SectionView& dynamic) {
  std::vector<std::pair<std::int64_t, std::uint64_t>> tags;
  const std::uint64_t count = dynamic.size / 16;
  for (std::uint64_t i = 0; i < count; ++i) {
    const std::uint64_t entry = dynamic.offset + i * 16;
    const std::int64_t tag = static_cast<std::int64_t>(read64(image, entry));
    if (tag == 0) break;
    tags.emplace_back(tag, read64(image, entry + 8));
  }
  return tags;
}

// Dynamic symbol names, excluding the null entry.
[[maybe_unused]] static std::vector<std::string> readDynSymbols(
    const std::vector<std::uint8_t>& image, const std::vector<SectionView>& sections) {
  std::vector<std::string> names;
  const SectionView* dynsym = findSection(sections, ".dynsym");
  const SectionView* dynstr = findSection(sections, ".dynstr");
  if (dynsym == nullptr || dynstr == nullptr) return names;
  const std::uint64_t count = dynsym->size / 24;
  for (std::uint64_t i = 1; i < count; ++i) {
    const std::uint64_t entry = dynsym->offset + i * 24;
    names.push_back(readString(image, dynstr->offset + read32(image, entry)));
  }
  return names;
}

[[maybe_unused]] static std::vector<std::uint8_t> makeObject(
    const std::vector<std::uint8_t>& text, const std::vector<ExternalRef>& externals,
    const std::vector<ExportedSymbol>& exports) {
  return buildRelocatableObject(Target::linuxX64(), text, {}, externals, exports);
}

static void testTargets() {
  check(isOwnLinkerTarget(Target::linuxX64()), "the own linker accepts x86-64 Linux");
  check(isOwnLinkerTarget(Target::winX64()), "the own linker accepts Windows");
  check(isOwnLinkerTarget(Target::macX64()), "the own linker accepts macOS x86-64");
  check(!isOwnLinkerTarget(Target::bareMetalX64()), "the own linker rejects bare metal");

  bool rejected = false;
  try {
    LinkOptions options;
    options.target = Target::bareMetalX64();
    linkHostedExecutable(std::vector<std::uint8_t>{}, options);
  } catch (const LinkError& error) {
    rejected = std::string(error.what()).find("x86_64-linux-sysv") != std::string::npos;
  }
  check(rejected, "an unsupported target is reported before the object is read");
}

#ifdef __linux__

static void testMinimalImage() {
  const std::vector<std::uint8_t> text = {0xB8, 42, 0, 0, 0, 0xC3};  // mov eax,42; ret
  const std::vector<std::uint8_t> object =
      makeObject(text, {}, {{"main", 0}});
  const std::vector<std::uint8_t> image =
      linkHostedExecutable(object, LinkOptions{});

  check(image.size() > 64, "the linker produced an image");
  check(image[0] == 0x7F && image[1] == 'E' && image[2] == 'L' && image[3] == 'F',
        "the image starts with the ELF magic");
  check(read16(image, 16) == 2, "e_type is ET_EXEC");
  check(read16(image, 18) == 62, "e_machine is EM_X86_64");

  const std::uint64_t entry = read64(image, 24);
  check(entry != 0, "the entry point is set");
  const std::vector<PhdrView> phdrs = readPhdrs(image);
  check(phdrs.size() == 7, "seven program headers (no .rodata)");

  bool hasInterp = false;
  bool entryMapped = false;
  for (const PhdrView& phdr : phdrs) {
    if (phdr.type == 3) {  // PT_INTERP
      hasInterp = true;
      check(readString(image, phdr.offset) == "/lib64/ld-linux-x86-64.so.2",
            "PT_INTERP names the x86-64 dynamic loader");
    }
    if (phdr.type == 1 && (phdr.flags & 1) != 0 && entry >= phdr.vaddr &&
        entry < phdr.vaddr + phdr.memsz) {
      entryMapped = true;
    }
  }
  check(hasInterp, "the image carries PT_INTERP");
  check(entryMapped, "the entry point lies in an executable PT_LOAD");

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* dynamic = findSection(sections, ".dynamic");
  const SectionView* dynstr = findSection(sections, ".dynstr");
  check(dynamic != nullptr && dynstr != nullptr, "the image has .dynamic and .dynstr");
  if (dynamic == nullptr || dynstr == nullptr) return;

  const auto tags = readDynamic(image, *dynamic);
  const auto hasTag = [&](std::int64_t wanted) {
    for (const auto& tag : tags) {
      if (tag.first == wanted) return true;
    }
    return false;
  };
  check(hasTag(1), "DT_NEEDED is present");
  check(hasTag(4), "DT_HASH is present");
  check(hasTag(5), "DT_STRTAB is present");
  check(hasTag(6), "DT_SYMTAB is present");
  check(hasTag(3), "DT_PLTGOT is present");
  check(hasTag(23), "DT_JMPREL is present");
  check(hasTag(24), "DT_BIND_NOW is present");

  for (const auto& tag : tags) {
    if (tag.first == 1) {
      check(readString(image, dynstr->offset + tag.second) == "libc.so.6",
            "DT_NEEDED names libc.so.6");
    }
  }

  const std::vector<std::string> symbols = readDynSymbols(image, sections);
  bool hasStartMain = false;
  for (const std::string& name : symbols) {
    if (name == "__libc_start_main") hasStartMain = true;
  }
  check(hasStartMain, "__libc_start_main is a dynamic symbol");

  const SectionView* start = findSection(sections, ".text.start");
  check(start != nullptr && start->size == 34, "the linker emitted a 34-byte _start");
  if (start != nullptr && start->size == 34) {
    check(image[start->offset + 0] == 0x31 && image[start->offset + 1] == 0xED,
          "_start begins with xor ebp, ebp");
    check(image[start->offset + 20] == 0x48 && image[start->offset + 21] == 0x8D &&
              image[start->offset + 22] == 0x3D,
          "_start loads main with lea rdi, [rip + main]");
    check(image[start->offset + 27] == 0xFF && image[start->offset + 28] == 0x15,
          "_start calls __libc_start_main through the GOT");
    check(image[start->offset + 33] == 0xF4, "_start ends with hlt");
  }
}

static void testExternalCall() {
  const std::vector<std::uint8_t> text = {0xE8, 0, 0, 0, 0, 0xC3};  // call write; ret
  ExternalRef reference;
  reference.patchAt = 1;
  reference.symbol = "write";
  reference.call = true;
  const std::vector<std::uint8_t> object =
      makeObject(text, {reference}, {{"main", 0}});
  const std::vector<std::uint8_t> image =
      linkHostedExecutable(object, LinkOptions{});

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* textSection = findSection(sections, ".text");
  const SectionView* plt = findSection(sections, ".plt");
  const SectionView* rela = findSection(sections, ".rela.plt");
  check(textSection != nullptr && plt != nullptr && rela != nullptr,
        "the external call produced .text, .plt and .rela.plt");
  if (textSection == nullptr || plt == nullptr || rela == nullptr) return;

  check(rela->size == 48,
        "one JUMP_SLOT for the external call plus the synthetic __libc_start_main");
  const std::uint64_t info = read64(image, rela->offset + 8);
  check((info & 0xFFFFFFFFu) == 7, "the relocation is R_X86_64_JUMP_SLOT");
  const std::uint32_t symbolIndex = static_cast<std::uint32_t>(info >> 32);
  const std::vector<std::string> symbols = readDynSymbols(image, sections);
  check(symbolIndex >= 1 && symbolIndex <= symbols.size() &&
            symbols[symbolIndex - 1] == "write",
        "the relocation names 'write'");

  // The call displacement must land on the first PLT entry (PLT0 is 16 bytes).
  const std::uint64_t field = textSection->addr + 1;
  const std::int32_t displacement =
      static_cast<std::int32_t>(read32(image, textSection->offset + 1));
  const std::uint64_t target = field + 4 + displacement;
  const std::uint64_t pltEntry = plt->addr + 16;
  check(target == pltEntry, "the call resolves to the PLT entry for 'write'");

  // The PLT entry is `jmp qword ptr [rip + got]`, and the GOT slot is the
  // relocation's r_offset.
  check(image[plt->offset + 16] == 0xFF && image[plt->offset + 17] == 0x25,
        "the PLT entry is an indirect jump");
  const std::int32_t pltDisplacement =
      static_cast<std::int32_t>(read32(image, plt->offset + 18));
  check(static_cast<std::uint64_t>(pltEntry + 6) +
                static_cast<std::int64_t>(pltDisplacement) ==
            read64(image, rela->offset),
        "the PLT entry reads the JUMP_SLOT's GOT slot");
}

static void testErrors() {
  bool missingMain = false;
  try {
    const std::vector<std::uint8_t> object =
        makeObject({0xC3}, {}, {{"not_main", 0}});
    linkHostedExecutable(object, LinkOptions{});
  } catch (const LinkError& error) {
    missingMain = std::string(error.what()).find("main") != std::string::npos;
  }
  check(missingMain, "an object without 'main' is rejected");

  bool truncated = false;
  try {
    linkHostedExecutable({0x7F, 'E'}, LinkOptions{});
  } catch (const LinkError&) {
    truncated = true;
  }
  check(truncated, "a truncated object is rejected");

  bool undefined = false;
  try {
    ExternalRef reference;
    reference.patchAt = 1;
    reference.symbol = "oskel_no_such_symbol_for_test";
    reference.call = true;
    const std::vector<std::uint8_t> object =
        makeObject({0xE8, 0, 0, 0, 0, 0xC3}, {reference}, {{"main", 0}});
    linkHostedExecutable(object, LinkOptions{});
  } catch (const LinkError& error) {
    undefined = std::string(error.what()).find("undefined symbol") != std::string::npos;
  }
  check(undefined, "an undefined symbol is reported at link time");
}

static std::vector<std::string> readStaticSymbols(
    const std::vector<std::uint8_t>& image,
    const std::vector<SectionView>& sections) {
  std::vector<std::string> names;
  const SectionView* symtab = findSection(sections, ".symtab");
  const SectionView* strtab = findSection(sections, ".strtab");
  if (symtab == nullptr || strtab == nullptr) return names;
  const std::uint64_t count = symtab->size / 24;
  for (std::uint64_t i = 0; i < count; ++i) {
    const std::uint64_t entry = symtab->offset + i * 24;
    names.push_back(readString(image, strtab->offset + read32(image, entry)));
  }
  return names;
}

static void appendArchiveField(std::vector<std::uint8_t>& archive,
                               const std::string& text, std::size_t width) {
  std::string field = text;
  if (field.size() > width) field.resize(width);
  field.resize(width, ' ');
  archive.insert(archive.end(), field.begin(), field.end());
}

static void appendArchiveMember(std::vector<std::uint8_t>& archive,
                                const std::string& name,
                                const std::vector<std::uint8_t>& data) {
  appendArchiveField(archive, name, 16);
  appendArchiveField(archive, "0", 12);
  appendArchiveField(archive, "0", 6);
  appendArchiveField(archive, "0", 6);
  appendArchiveField(archive, "100644", 8);
  appendArchiveField(archive, std::to_string(data.size()), 10);
  archive.push_back('`');
  archive.push_back('\n');
  archive.insert(archive.end(), data.begin(), data.end());
  if ((data.size() & 1u) != 0) archive.push_back('\n');
}

// A System V/GNU archive with no symbol index: the linker reads each member's
// own `.symtab`. A long name goes through the `//` table, as `ar` writes it.
static std::vector<std::uint8_t> makeArchive(
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& members,
    bool longNames = false) {
  std::vector<std::uint8_t> archive = {'!', '<', 'a', 'r', 'c', 'h', '>', '\n'};
  if (longNames) {
    std::string table;
    for (const auto& member : members) table += member.first + "/\n";
    appendArchiveMember(archive, "//", std::vector<std::uint8_t>(table.begin(), table.end()));
    std::size_t offset = 0;
    for (const auto& member : members) {
      appendArchiveMember(archive, "/" + std::to_string(offset), member.second);
      offset += member.first.size() + 2;  // name + "/\n"
    }
  } else {
    for (const auto& member : members) {
      appendArchiveMember(archive, member.first + "/", member.second);
    }
  }
  return archive;
}

static std::vector<std::uint8_t> makeCallingObject(const std::string& symbol) {
  ExternalRef reference;
  reference.patchAt = 1;
  reference.symbol = symbol;
  reference.call = true;
  return makeObject({0xE8, 0, 0, 0, 0, 0xC3}, {reference}, {{"main", 0}});
}

static void testMultipleObjects() {
  const std::vector<std::uint8_t> mainObject = makeCallingObject("helper");
  const std::vector<std::uint8_t> helperObject =
      makeObject({0xB8, 42, 0, 0, 0, 0xC3}, {}, {{"helper", 0}});

  const std::vector<std::uint8_t> image = linkHostedExecutable(
      std::vector<LinkInput>{{"main.o", mainObject}, {"helper.o", helperObject}},
      LinkOptions{});
  check(read16(image, 16) == 2, "two objects link into an ET_EXEC");

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* text = findSection(sections, ".text");
  const SectionView* rela = findSection(sections, ".rela.plt");
  check(text != nullptr && text->size == 22,
        "the output .text concatenates both objects with 16-byte alignment");
  check(rela != nullptr && rela->size == 24,
        "a cross-object call resolves without a PLT entry");
  if (text != nullptr) {
    const std::int32_t displacement =
        static_cast<std::int32_t>(read32(image, text->offset + 1));
    const std::uint64_t target =
        text->addr + 5 + static_cast<std::int64_t>(displacement);
    check(target == text->addr + 16,
          "the call lands on the second object's helper");
  }

  bool duplicate = false;
  try {
    const std::vector<std::uint8_t> otherMain =
        makeObject({0xB8, 7, 0, 0, 0, 0xC3}, {}, {{"main", 0}});
    linkHostedExecutable(
        std::vector<LinkInput>{{"a.o", mainObject}, {"b.o", otherMain}},
        LinkOptions{});
  } catch (const LinkError& error) {
    duplicate = std::string(error.what()).find("duplicate symbol") != std::string::npos;
  }
  check(duplicate, "a duplicate global symbol across objects is rejected");
}

// The object carries eight bytes of writable state in `.data`; `main` stores
// 42 into it, reads it back and returns it, so the process exit status proves
// the block survived the link and was writable.
static void testDataSection() {
  std::vector<std::uint8_t> text = {
      0x48, 0x8D, 0x05, 0x00, 0x00, 0x00, 0x00,  // lea rax, [rip + .data+0]
      0x48, 0xC7, 0x00, 0x2A, 0x00, 0x00, 0x00,  // mov qword [rax], 42
      0x48, 0x8B, 0x00,                          // mov rax, [rax]
      0xC3};                                     // ret
  ExternalRef toData;
  toData.patchAt = 3;
  toData.sectionRelative = true;
  toData.addend = 0;
  const std::vector<std::uint8_t> object = buildRelocatableObject(
      Target::linuxX64(), text, {}, {toData}, {{"main", 0}}, {}, std::vector<std::uint8_t>(8, 0));
  check(object.size() > 64, "an object with writable data is emitted");

  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"data.o", object}}, LinkOptions{});
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker places the writable block");

  // Running it is the only proof the relocation reached the right bytes.
  const char* path = "/tmp/oskel_link_data_test.bin";
  bool ran = false;
  if (!image.empty()) {
    std::FILE* file = std::fopen(path, "wb");
    if (file != nullptr) {
      std::fwrite(image.data(), 1, image.size(), file);
      std::fclose(file);
      chmod(path, 0755);
      const int status = std::system(path);
      ran = status != -1 && ((status >> 8) & 0xFF) == 42;
      std::remove(path);
    }
  }
  check(ran, "the program writes and reads its own .data at run time");
}

// A hand-built object carrying what a C++ translation unit adds to a program:
// a static constructor in `.init_array`, a destructor in `.fini_array`, and a
// reference to a C library *data* symbol (`stdout`) that only a copy
// relocation can satisfy in a non-PIE image. The emitter writes a program body,
// not these sections, so the bytes are laid out here.

// A little-endian byte writer for the hand-built fixtures below.
struct Bytes {
  std::vector<std::uint8_t> data;
  void u8(std::uint8_t v) { data.push_back(v); }
  void u16(std::uint16_t v) {
    u8(v & 0xFF);
    u8(v >> 8);
  }
  void u32(std::uint32_t v) {
    u16(v & 0xFFFF);
    u16(v >> 16);
  }
  void u64(std::uint64_t v) {
    u32(v & 0xFFFFFFFF);
    u32(v >> 32);
  }
};

static std::vector<std::uint8_t> makeInitArrayObject() {
  enum : std::uint16_t {
    kNull = 0,
    kText,
    kInit,
    kFini,
    kRelaText,
    kRelaInit,
    kRelaFini,
    kSymtab,
    kStrtab,
    kShstrtab,
    kCount
  };
  // main reads `stdout` and returns it; `marker` and `finisher` are the two
  // array entries (offsets 8 and 9).
  Bytes text;
  for (const std::uint8_t byte : {0x48, 0x8B, 0x05, 0x00, 0x00, 0x00, 0x00, 0xC3, 0xC3, 0xC3}) {
    text.u8(byte);
  }
  Bytes init;
  init.u64(0);
  Bytes fini;
  fini.u64(0);

  Bytes strtab;
  strtab.u8(0);
  const std::uint32_t kMainName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("main\0", 5)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kMarkerName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("marker\0", 7)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kFinisherName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("finisher\0", 9)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kStdoutName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("stdout\0", 7)) strtab.u8(static_cast<std::uint8_t>(c));

  // .rela.text: `mov rax, [rip + stdout]`, a PC32 reference to undefined data.
  Bytes relaText;
  relaText.u64(3);
  relaText.u64((4ull << 32) | 2ull);
  relaText.u64(static_cast<std::uint64_t>(-4));
  Bytes relaInit;
  relaInit.u64(0);
  relaInit.u64((2ull << 32) | 1ull);
  relaInit.u64(0);
  Bytes relaFini;
  relaFini.u64(0);
  relaFini.u64((3ull << 32) | 1ull);
  relaFini.u64(0);

  Bytes symtab;
  symtab.data.resize(24, 0);
  auto symbol = [&](std::uint32_t name, std::uint8_t info, std::uint16_t shndx, std::uint64_t value,
                    std::uint64_t size) {
    symtab.u32(name);
    symtab.u8(info);
    symtab.u8(0);
    symtab.u16(shndx);
    symtab.u64(value);
    symtab.u64(size);
  };
  symbol(kMainName, (1 << 4) | 2, kText, 0, 8);
  symbol(kMarkerName, (1 << 4) | 2, kText, 8, 1);
  symbol(kFinisherName, (1 << 4) | 2, kText, 9, 1);
  symbol(kStdoutName, (1 << 4) | 0, 0, 0, 0);

  Bytes shstrtab;
  shstrtab.u8(0);
  const std::pair<std::uint16_t, const char*> names[] = {{kText, ".text"},
                                                         {kInit, ".init_array"},
                                                         {kFini, ".fini_array"},
                                                         {kRelaText, ".rela.text"},
                                                         {kRelaInit, ".rela.init_array"},
                                                         {kRelaFini, ".rela.fini_array"},
                                                         {kSymtab, ".symtab"},
                                                         {kStrtab, ".strtab"},
                                                         {kShstrtab, ".shstrtab"}};
  std::uint32_t nameOffsets[kCount] = {0};
  for (const auto& entry : names) {
    nameOffsets[entry.first] = static_cast<std::uint32_t>(shstrtab.data.size());
    for (const char* c = entry.second; *c != '\0'; ++c) {
      shstrtab.u8(static_cast<std::uint8_t>(*c));
    }
    shstrtab.u8(0);
  }

  const Bytes* contents[kCount] = {nullptr,   &text,     &init,   &fini,   &relaText,
                                   &relaInit, &relaFini, &symtab, &strtab, &shstrtab};
  const std::uint64_t aligns[kCount] = {1, 16, 8, 8, 8, 8, 8, 8, 1, 1};

  std::vector<std::uint8_t> file(64, 0);
  std::uint64_t offsets[kCount] = {0};
  std::uint64_t sizes[kCount] = {0};
  for (std::uint16_t i = 1; i < kCount; ++i) {
    while (file.size() % aligns[i] != 0) file.push_back(0);
    offsets[i] = file.size();
    file.insert(file.end(), contents[i]->data.begin(), contents[i]->data.end());
    sizes[i] = contents[i]->data.size();
  }
  while (file.size() % 8 != 0) file.push_back(0);
  const std::uint64_t shoff = file.size();

  struct Header {
    std::uint16_t index;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t align;
    std::uint64_t entsize;
  };
  const Header headers[] = {
      {kText, 1, 0x6, 0, 0, 16, 0},
      {kInit, 14, 0x3, kSymtab, 0, 8, 8},
      {kFini, 15, 0x3, kSymtab, 0, 8, 8},
      {kRelaText, 4, 0, kSymtab, kText, 8, 24},
      {kRelaInit, 4, 0, kSymtab, kInit, 8, 24},
      {kRelaFini, 4, 0, kSymtab, kFini, 8, 24},
      {kSymtab, 2, 0, kStrtab, 1, 8, 24},
      {kStrtab, 3, 0, 0, 0, 1, 0},
      {kShstrtab, 3, 0, 0, 0, 1, 0},
  };
  Bytes shdrs;
  shdrs.data.resize(64, 0);  // the null header
  for (const Header& header : headers) {
    shdrs.u32(nameOffsets[header.index]);
    shdrs.u32(header.type);
    shdrs.u64(header.flags);
    shdrs.u64(0);
    shdrs.u64(offsets[header.index]);
    shdrs.u64(sizes[header.index]);
    shdrs.u32(header.link);
    shdrs.u32(header.info);
    shdrs.u64(header.align);
    shdrs.u64(header.entsize);
  }
  file.insert(file.end(), shdrs.data.begin(), shdrs.data.end());

  file[0] = 0x7F;
  file[1] = 'E';
  file[2] = 'L';
  file[3] = 'F';
  file[4] = 2;    // ELFCLASS64
  file[5] = 1;    // ELFDATA2LSB
  file[6] = 1;    // EV_CURRENT
  file[16] = 1;   // ET_REL
  file[18] = 62;  // EM_X86_64
  file[20] = 1;
  for (int i = 0; i < 8; ++i) {
    file[40 + i] = static_cast<std::uint8_t>((shoff >> (8 * i)) & 0xFF);
  }
  file[52] = 64;  // e_ehsize
  file[58] = 64;  // e_shentsize
  file[60] = static_cast<std::uint8_t>(kCount & 0xFF);
  file[61] = static_cast<std::uint8_t>(kCount >> 8);
  file[62] = static_cast<std::uint8_t>(kShstrtab & 0xFF);
  file[63] = static_cast<std::uint8_t>(kShstrtab >> 8);
  return file;
}

static void testInitArray() {
  const std::vector<std::uint8_t> object = makeInitArrayObject();
  check(!object.empty(), "an object with constructor arrays is built");

  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"ctor.o", object}}, LinkOptions{});
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker closes an image with constructor arrays");
  if (image.empty()) return;

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* text = findSection(sections, ".text");
  const SectionView* init = findSection(sections, ".init_array");
  const SectionView* fini = findSection(sections, ".fini_array");
  const SectionView* dynamic = findSection(sections, ".dynamic");
  check(init != nullptr && init->type == 14 && init->entsize == 8 && (init->flags & 0x1) != 0 &&
            init->size == 8,
        "`.init_array` is emitted as INIT_ARRAY with eight-byte entries");
  check(fini != nullptr && fini->type == 15 && fini->size == 8,
        "`.fini_array` is emitted as FINI_ARRAY");

  if (dynamic != nullptr) {
    const auto tags = readDynamic(image, *dynamic);
    auto value = [&](std::int64_t want) -> std::uint64_t {
      for (const auto& tag : tags) {
        if (tag.first == want) return tag.second;
      }
      return 0;
    };
    check(init != nullptr && value(25) == init->addr,
          "DT_INIT_ARRAY names the `.init_array` section");
    check(init != nullptr && value(27) == 8, "DT_INIT_ARRAYSZ counts one entry");
    check(fini != nullptr && value(26) == fini->addr,
          "DT_FINI_ARRAY names the `.fini_array` section");
    check(fini != nullptr && value(28) == 8, "DT_FINI_ARRAYSZ counts one entry");
  } else {
    check(false, "the image carries a `.dynamic` section");
  }

  check(init != nullptr && text != nullptr && read64(image, init->offset) == text->addr + 8,
        "the `.init_array` entry is the constructor's address");
  check(fini != nullptr && text != nullptr && read64(image, fini->offset) == text->addr + 9,
        "the `.fini_array` entry is the destructor's address");

  // The PC32 reference to `stdout` cannot use a PLT entry: the instruction
  // reads the variable. The executable gets a copy in `.bss` and the loader
  // fills it through `R_X86_64_COPY`.
  const SectionView* relaDyn = findSection(sections, ".rela.dyn");
  const SectionView* bss = findSection(sections, ".bss");
  check(
      relaDyn != nullptr && relaDyn->size == 24 && (read32(image, relaDyn->offset + 8) & 0xFF) == 5,
      "a data symbol gets an R_X86_64_COPY relocation");
  check(bss != nullptr && relaDyn != nullptr && read64(image, relaDyn->offset) == bss->addr,
        "the copy is the executable's own `.bss` storage");

  const SectionView* dynsym = findSection(sections, ".dynsym");
  const SectionView* dynstr = findSection(sections, ".dynstr");
  std::uint32_t bssIndex = 0;
  for (std::size_t i = 0; i < sections.size(); ++i) {
    if (sections[i].name == ".bss") bssIndex = static_cast<std::uint32_t>(i);
  }
  bool definedCopy = false;
  if (dynsym != nullptr && dynstr != nullptr) {
    for (std::uint64_t i = 1; i < dynsym->size / 24; ++i) {
      const std::uint64_t entry = dynsym->offset + i * 24;
      if (readString(image, dynstr->offset + read32(image, entry)) != "stdout") {
        continue;
      }
      definedCopy = bss != nullptr && read16(image, entry + 6) == bssIndex &&
                    read64(image, entry + 8) == bss->addr && read64(image, entry + 16) == 8;
    }
  }
  check(definedCopy, "`stdout` is a defined object of the executable's own");

  // The relocatable link must carry both arrays and their relocations, and
  // relinking its output must produce the same tags: that is what makes a
  // `-r` step transparent to a C++ object.
  const std::vector<std::uint8_t> combined =
      linkRelocatable(std::vector<LinkInput>{{"ctor.o", object}}, LinkOptions{});
  const std::vector<SectionView> combinedSections = readSections(combined);
  check(findSection(combinedSections, ".init_array") != nullptr,
        "-r keeps the `.init_array` section");
  check(findSection(combinedSections, ".rela.init_array") != nullptr,
        "-r keeps the `.init_array` relocation");
  check(findSection(combinedSections, ".fini_array") != nullptr &&
            findSection(combinedSections, ".rela.fini_array") != nullptr,
        "-r keeps `.fini_array` and its relocation");

  const std::vector<std::uint8_t> relinked =
      linkHostedExecutable(std::vector<LinkInput>{{"ctor.o", combined}}, LinkOptions{});
  const std::vector<SectionView> relinkedSections = readSections(relinked);
  const SectionView* relinkedInit = findSection(relinkedSections, ".init_array");
  check(relinkedInit != nullptr && relinkedInit->size == 8,
        "an image linked from the `-r` output carries the array");
}

// A hand-built object with a thread-local block: `tv` is initialised so it
// travels in `.tdata`, `tz` is zero-initialised so it is `.tbss` only, and two
// `mov %fs:0x0, %eax` instructions carry the `R_X86_64_TPOFF32` references the
// linker must resolve against the thread pointer.
static std::vector<std::uint8_t> makeTlsObject(std::uint32_t valueType = 23,
                                               std::uint32_t zeroType = 23) {
  enum : std::uint16_t {
    kNull = 0,
    kText,
    kTdata,
    kTbss,
    kRelaText,
    kSymtab,
    kStrtab,
    kShstrtab,
    kCount
  };
  Bytes text;
  for (const std::uint8_t byte : {0x64, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}) text.u8(byte);
  for (const std::uint8_t byte : {0x64, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0x00}) text.u8(byte);
  text.u8(0xC3);
  Bytes tdata;
  tdata.u32(41);
  Bytes tbss;  // SHT_NOBITS: the size lives in the section header.

  Bytes strtab;
  strtab.u8(0);
  const std::uint32_t kMainName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("main\0", 5)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kValueName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("tv\0", 3)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kZeroName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("tz\0", 3)) strtab.u8(static_cast<std::uint8_t>(c));

  Bytes relaText;
  for (const std::uint64_t offset : {4ull, 12ull}) {
    relaText.u64(offset);
    relaText.u64((static_cast<std::uint64_t>(offset == 4 ? 2 : 3) << 32) |
                 (offset == 4 ? valueType : zeroType));
    relaText.u64(0);
  }

  Bytes symtab;
  symtab.data.resize(24, 0);
  auto symbol = [&](std::uint32_t name, std::uint8_t info, std::uint16_t shndx, std::uint64_t value,
                    std::uint64_t size) {
    symtab.u32(name);
    symtab.u8(info);
    symtab.u8(0);
    symtab.u16(shndx);
    symtab.u64(value);
    symtab.u64(size);
  };
  symbol(kMainName, (1 << 4) | 2, kText, 0, text.data.size());
  symbol(kValueName, (1 << 4) | 1, kTdata, 0, 4);
  symbol(kZeroName, (1 << 4) | 1, kTbss, 0, 8);

  Bytes shstrtab;
  shstrtab.u8(0);
  const std::pair<std::uint16_t, const char*> names[] = {
      {kText, ".text"},          {kTdata, ".tdata"},   {kTbss, ".tbss"},
      {kRelaText, ".rela.text"}, {kSymtab, ".symtab"}, {kStrtab, ".strtab"},
      {kShstrtab, ".shstrtab"}};
  std::uint32_t nameOffsets[kCount] = {0};
  for (const auto& entry : names) {
    nameOffsets[entry.first] = static_cast<std::uint32_t>(shstrtab.data.size());
    for (const char* c = entry.second; *c != '\0'; ++c) {
      shstrtab.u8(static_cast<std::uint8_t>(*c));
    }
    shstrtab.u8(0);
  }

  const Bytes* contents[kCount] = {nullptr,   &text,   &tdata,  &tbss,
                                   &relaText, &symtab, &strtab, &shstrtab};
  const std::uint64_t aligns[kCount] = {1, 16, 4, 8, 8, 8, 1, 1};
  const std::uint64_t sizes[kCount] = {0,
                                       text.data.size(),
                                       tdata.data.size(),
                                       8,
                                       relaText.data.size(),
                                       symtab.data.size(),
                                       strtab.data.size(),
                                       shstrtab.data.size()};

  std::vector<std::uint8_t> file(64, 0);
  std::uint64_t offsets[kCount] = {0};
  for (std::uint16_t i = 1; i < kCount; ++i) {
    while (file.size() % aligns[i] != 0) file.push_back(0);
    offsets[i] = file.size();
    file.insert(file.end(), contents[i]->data.begin(), contents[i]->data.end());
  }
  while (file.size() % 8 != 0) file.push_back(0);
  const std::uint64_t shoff = file.size();

  struct Header {
    std::uint16_t index;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t align;
    std::uint64_t entsize;
  };
  const Header headers[] = {
      {kText, 1, 0x6, 0, 0, 16, 0},       {kTdata, 1, 0x403, 0, 0, 4, 0},
      {kTbss, 8, 0x403, 0, 0, 8, 0},      {kRelaText, 4, 0, kSymtab, kText, 8, 24},
      {kSymtab, 2, 0, kStrtab, 1, 8, 24}, {kStrtab, 3, 0, 0, 0, 1, 0},
      {kShstrtab, 3, 0, 0, 0, 1, 0},
  };
  Bytes shdrs;
  shdrs.data.resize(64, 0);  // the null header
  for (const Header& header : headers) {
    shdrs.u32(nameOffsets[header.index]);
    shdrs.u32(header.type);
    shdrs.u64(header.flags);
    shdrs.u64(0);
    shdrs.u64(offsets[header.index]);
    shdrs.u64(sizes[header.index]);
    shdrs.u32(header.link);
    shdrs.u32(header.info);
    shdrs.u64(header.align);
    shdrs.u64(header.entsize);
  }
  file.insert(file.end(), shdrs.data.begin(), shdrs.data.end());

  file[0] = 0x7F;
  file[1] = 'E';
  file[2] = 'L';
  file[3] = 'F';
  file[4] = 2;    // ELFCLASS64
  file[5] = 1;    // ELFDATA2LSB
  file[6] = 1;    // EV_CURRENT
  file[16] = 1;   // ET_REL
  file[18] = 62;  // EM_X86_64
  file[20] = 1;
  for (int i = 0; i < 8; ++i) {
    file[40 + i] = static_cast<std::uint8_t>((shoff >> (8 * i)) & 0xFF);
  }
  file[52] = 64;  // e_ehsize
  file[58] = 64;  // e_shentsize
  file[60] = static_cast<std::uint8_t>(kCount & 0xFF);
  file[61] = static_cast<std::uint8_t>(kCount >> 8);
  file[62] = static_cast<std::uint8_t>(kShstrtab & 0xFF);
  file[63] = static_cast<std::uint8_t>(kShstrtab >> 8);
  return file;
}

// A `-fPIC` object reaches a thread-local through `__tls_get_addr`: a `lea`
// that names a `{module, offset}` pair in the GOT, then a `call`. The
// initial-exec model instead reads one word holding the symbol's `TPOFF` and
// calls nothing, so its text is a single `mov` and its relocation list has one
// entry. Both are the shapes `gcc -fPIC` writes, so the linker has to resolve
// them rather than refuse the object.
static std::vector<std::uint8_t> makeTlsDynamicObject(std::uint32_t type) {
  const bool initialExec = type == 22;  // R_X86_64_GOTTPOFF
  enum : std::uint16_t {
    kNull = 0,
    kText,
    kTdata,
    kTbss,
    kRelaText,
    kSymtab,
    kStrtab,
    kShstrtab,
    kCount
  };
  Bytes text;
  if (initialExec) {
    for (const std::uint8_t byte : {0x48, 0x8B, 0x05, 0x00, 0x00, 0x00, 0x00}) text.u8(byte);
  } else {
    for (const std::uint8_t byte : {0x48, 0x8D, 0x3D, 0x00, 0x00, 0x00, 0x00}) text.u8(byte);
    for (const std::uint8_t byte : {0xE8, 0x00, 0x00, 0x00, 0x00}) text.u8(byte);
  }
  text.u8(0xC3);
  Bytes tdata;
  tdata.u32(41);
  Bytes tbss;  // SHT_NOBITS: the size lives in the section header.

  Bytes strtab;
  strtab.u8(0);
  const std::uint32_t kMainName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("main\0", 5)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kValueName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("tv\0", 3)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kZeroName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("tz\0", 3)) strtab.u8(static_cast<std::uint8_t>(c));
  const std::uint32_t kGetterName = static_cast<std::uint32_t>(strtab.data.size());
  for (const char c : std::string("__tls_get_addr\0", 16)) {
    strtab.u8(static_cast<std::uint8_t>(c));
  }

  Bytes relaText;
  const auto rela = [&](std::uint64_t offset, std::uint32_t symbol, std::uint32_t relocation,
                        std::int64_t addend) {
    relaText.u64(offset);
    relaText.u64((static_cast<std::uint64_t>(symbol) << 32) | relocation);
    relaText.u64(static_cast<std::uint64_t>(addend));
  };
  // The displacement field is the fourth byte of the instruction (three bytes of
  // opcode and ModRM), so the relocation carries its address; `call` starts at
  // seven and its field at eight.
  rela(3, 2, type, -4);
  if (!initialExec) rela(8, 4, 4, -4);  // __tls_get_addr@PLT

  Bytes symtab;
  symtab.data.resize(24, 0);
  auto symbol = [&](std::uint32_t name, std::uint8_t info, std::uint16_t shndx, std::uint64_t value,
                    std::uint64_t size) {
    symtab.u32(name);
    symtab.u8(info);
    symtab.u8(0);
    symtab.u16(shndx);
    symtab.u64(value);
    symtab.u64(size);
  };
  symbol(kMainName, (1 << 4) | 2, kText, 0, text.data.size());
  symbol(kValueName, (1 << 4) | 1, kTdata, 0, 4);
  symbol(kZeroName, (1 << 4) | 1, kTbss, 0, 8);
  symbol(kGetterName, (1 << 4) | 0, 0, 0, 0);  // undefined: libc provides it

  Bytes shstrtab;
  shstrtab.u8(0);
  const std::pair<std::uint16_t, const char*> names[] = {
      {kText, ".text"},          {kTdata, ".tdata"},   {kTbss, ".tbss"},
      {kRelaText, ".rela.text"}, {kSymtab, ".symtab"}, {kStrtab, ".strtab"},
      {kShstrtab, ".shstrtab"}};
  std::uint32_t nameOffsets[kCount] = {0};
  for (const auto& entry : names) {
    nameOffsets[entry.first] = static_cast<std::uint32_t>(shstrtab.data.size());
    for (const char* c = entry.second; *c != '\0'; ++c) {
      shstrtab.u8(static_cast<std::uint8_t>(*c));
    }
    shstrtab.u8(0);
  }

  const Bytes* contents[kCount] = {nullptr,   &text,   &tdata,  &tbss,
                                   &relaText, &symtab, &strtab, &shstrtab};
  const std::uint64_t aligns[kCount] = {1, 16, 4, 8, 8, 8, 1, 1};
  const std::uint64_t sizes[kCount] = {0,
                                       text.data.size(),
                                       tdata.data.size(),
                                       8,
                                       relaText.data.size(),
                                       symtab.data.size(),
                                       strtab.data.size(),
                                       shstrtab.data.size()};

  std::vector<std::uint8_t> file(64, 0);
  std::uint64_t offsets[kCount] = {0};
  for (std::uint16_t i = 1; i < kCount; ++i) {
    while (file.size() % aligns[i] != 0) file.push_back(0);
    offsets[i] = file.size();
    file.insert(file.end(), contents[i]->data.begin(), contents[i]->data.end());
  }
  while (file.size() % 8 != 0) file.push_back(0);
  const std::uint64_t shoff = file.size();

  struct Header {
    std::uint16_t index;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t align;
    std::uint64_t entsize;
  };
  const Header headers[] = {
      {kText, 1, 0x6, 0, 0, 16, 0},       {kTdata, 1, 0x403, 0, 0, 4, 0},
      {kTbss, 8, 0x403, 0, 0, 8, 0},      {kRelaText, 4, 0, kSymtab, kText, 8, 24},
      {kSymtab, 2, 0, kStrtab, 1, 8, 24}, {kStrtab, 3, 0, 0, 0, 1, 0},
      {kShstrtab, 3, 0, 0, 0, 1, 0},
  };
  Bytes shdrs;
  shdrs.data.resize(64, 0);
  for (const Header& header : headers) {
    shdrs.u32(nameOffsets[header.index]);
    shdrs.u32(header.type);
    shdrs.u64(header.flags);
    shdrs.u64(0);
    shdrs.u64(offsets[header.index]);
    shdrs.u64(sizes[header.index]);
    shdrs.u32(header.link);
    shdrs.u32(header.info);
    shdrs.u64(header.align);
    shdrs.u64(header.entsize);
  }
  file.insert(file.end(), shdrs.data.begin(), shdrs.data.end());

  file[0] = 0x7F;
  file[1] = 'E';
  file[2] = 'L';
  file[3] = 'F';
  file[4] = 2;
  file[5] = 1;
  file[6] = 1;
  file[16] = 1;
  file[18] = 62;
  file[20] = 1;
  for (int i = 0; i < 8; ++i) {
    file[40 + i] = static_cast<std::uint8_t>((shoff >> (8 * i)) & 0xFF);
  }
  file[52] = 64;
  file[58] = 64;
  file[60] = static_cast<std::uint8_t>(kCount & 0xFF);
  file[61] = static_cast<std::uint8_t>(kCount >> 8);
  file[62] = static_cast<std::uint8_t>(kShstrtab & 0xFF);
  file[63] = static_cast<std::uint8_t>(kShstrtab >> 8);
  return file;
}

// A C++ object carries three things a throw needs: `.eh_frame` describes each
// frame, `.gcc_except_table` holds the landing pads (pointed at from the FDE),
// and the executable's `.eh_frame_hdr` -- behind `PT_GNU_EH_FRAME` -- is the
// index the unwinder searches. The fixture is one CIE and two FDEs whose
// `initial_location` is a `pcrel|sdata4` relocation against `.text`, which is
// the encoding a real object uses.
static std::vector<std::uint8_t> makeExceptObject() {
  enum : std::uint16_t {
    kNull = 0,
    kText,
    kEhFrame,
    kGccTable,
    kRelaEhFrame,
    kRelaGccTable,
    kSymtab,
    kStrtab,
    kShstrtab,
    kCount
  };
  Bytes text;
  text.u8(0xC3);  // `main`
  text.u8(0xC3);  // `helper`

  // [length][id=0][version=1]["zR"][code align][data align][return reg][aug][R]
  Bytes ehFrame;
  ehFrame.u32(13);
  ehFrame.u32(0);
  ehFrame.u8(1);
  for (const char c : std::string("zR\0", 3)) ehFrame.u8(static_cast<std::uint8_t>(c));
  ehFrame.u8(1);
  ehFrame.u8(0x78);  // sleb128(-8)
  ehFrame.u8(16);
  ehFrame.u8(1);
  ehFrame.u8(0x1B);  // DW_EH_PE_pcrel | DW_EH_PE_sdata4
  for (std::uint32_t fde = 0; fde < 2; ++fde) {
    ehFrame.u32(13);
    ehFrame.u32(21 + 17 * fde);  // distance back to the CIE
    ehFrame.u32(0);              // initial_location, patched
    ehFrame.u32(1);              // address_range
    ehFrame.u8(0);               // empty augmentation
  }
  ehFrame.u32(0);  // terminator

  Bytes gccTable;
  gccTable.u32(0);  // a landing pad whose type entry needs a relocation
  Bytes relaEhFrame;
  for (const std::uint64_t offset : {25ull, 42ull}) {
    relaEhFrame.u64(offset);
    relaEhFrame.u64((static_cast<std::uint64_t>(1) << 32) | 2);
    relaEhFrame.u64(offset == 25 ? 0 : 1);
  }
  Bytes relaGccTable;
  relaGccTable.u64(0);
  relaGccTable.u64((static_cast<std::uint64_t>(3) << 32) | 10);  // R_X86_64_32
  relaGccTable.u64(0);

  Bytes strtab;
  strtab.u8(0);
  const auto add = [&](const char* name) {
    const std::uint32_t offset = static_cast<std::uint32_t>(strtab.data.size());
    for (const char* c = name; *c != '\0'; ++c) strtab.u8(static_cast<std::uint8_t>(*c));
    strtab.u8(0);
    return offset;
  };
  const std::uint32_t kMainName = add("main");
  const std::uint32_t kHelperName = add("helper");
  const std::uint32_t kLsdaName = add("lsda");

  Bytes symtab;
  symtab.data.resize(24, 0);
  const auto symbol = [&](std::uint32_t name, std::uint8_t info, std::uint16_t shndx,
                          std::uint64_t value, std::uint64_t size) {
    symtab.u32(name);
    symtab.u8(info);
    symtab.u8(0);
    symtab.u16(shndx);
    symtab.u64(value);
    symtab.u64(size);
  };
  symbol(0, (0 << 4) | 3, kText, 0, 0);  // the `.text` section symbol
  symbol(kMainName, (1 << 4) | 2, kText, 0, 1);
  symbol(kHelperName, (1 << 4) | 2, kText, 1, 1);
  symbol(0, (0 << 4) | 3, kEhFrame, 0, 0);
  symbol(kLsdaName, (0 << 4) | 1, kGccTable, 0, 4);
  symbol(0, (0 << 4) | 3, kGccTable, 0, 0);

  Bytes shstrtab;
  shstrtab.u8(0);
  const std::pair<std::uint16_t, const char*> names[] = {{kText, ".text"},
                                                         {kEhFrame, ".eh_frame"},
                                                         {kGccTable, ".gcc_except_table"},
                                                         {kRelaEhFrame, ".rela.eh_frame"},
                                                         {kRelaGccTable, ".rela.gcc_except_table"},
                                                         {kSymtab, ".symtab"},
                                                         {kStrtab, ".strtab"},
                                                         {kShstrtab, ".shstrtab"}};
  std::uint32_t nameOffsets[kCount] = {0};
  for (const auto& entry : names) {
    nameOffsets[entry.first] = static_cast<std::uint32_t>(shstrtab.data.size());
    for (const char* c = entry.second; *c != '\0'; ++c) {
      shstrtab.u8(static_cast<std::uint8_t>(*c));
    }
    shstrtab.u8(0);
  }

  const Bytes* contents[kCount] = {nullptr,       &text,   &ehFrame, &gccTable, &relaEhFrame,
                                   &relaGccTable, &symtab, &strtab,  &shstrtab};
  const std::uint64_t aligns[kCount] = {1, 16, 8, 4, 8, 8, 8, 1, 1};
  const std::uint64_t sizes[kCount] = {0,
                                       text.data.size(),
                                       ehFrame.data.size(),
                                       gccTable.data.size(),
                                       relaEhFrame.data.size(),
                                       relaGccTable.data.size(),
                                       symtab.data.size(),
                                       strtab.data.size(),
                                       shstrtab.data.size()};

  std::vector<std::uint8_t> file(64, 0);
  std::uint64_t offsets[kCount] = {0};
  for (std::uint16_t i = 1; i < kCount; ++i) {
    while (file.size() % aligns[i] != 0) file.push_back(0);
    offsets[i] = file.size();
    file.insert(file.end(), contents[i]->data.begin(), contents[i]->data.end());
  }
  while (file.size() % 8 != 0) file.push_back(0);
  const std::uint64_t shoff = file.size();

  struct Header {
    std::uint16_t index;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t align;
    std::uint64_t entsize;
  };
  const Header headers[] = {
      {kText, 1, 0x6, 0, 0, 16, 0},
      {kEhFrame, 1, 0x2, 0, 0, 8, 0},
      {kGccTable, 1, 0x2, 0, 0, 4, 0},
      {kRelaEhFrame, 4, 0, kSymtab, kEhFrame, 8, 24},
      {kRelaGccTable, 4, 0, kSymtab, kGccTable, 8, 24},
      {kSymtab, 2, 0, kStrtab, 1, 8, 24},
      {kStrtab, 3, 0, 0, 0, 1, 0},
      {kShstrtab, 3, 0, 0, 0, 1, 0},
  };
  Bytes shdrs;
  shdrs.data.resize(64, 0);
  for (const Header& header : headers) {
    shdrs.u32(nameOffsets[header.index]);
    shdrs.u32(header.type);
    shdrs.u64(header.flags);
    shdrs.u64(0);
    shdrs.u64(offsets[header.index]);
    shdrs.u64(sizes[header.index]);
    shdrs.u32(header.link);
    shdrs.u32(header.info);
    shdrs.u64(header.align);
    shdrs.u64(header.entsize);
  }
  file.insert(file.end(), shdrs.data.begin(), shdrs.data.end());

  file[0] = 0x7F;
  file[1] = 'E';
  file[2] = 'L';
  file[3] = 'F';
  file[4] = 2;
  file[5] = 1;
  file[6] = 1;
  file[16] = 1;
  file[18] = 62;
  file[20] = 1;
  for (int i = 0; i < 8; ++i) {
    file[40 + i] = static_cast<std::uint8_t>((shoff >> (8 * i)) & 0xFF);
  }
  file[52] = 64;
  file[58] = 64;
  file[60] = static_cast<std::uint8_t>(kCount & 0xFF);
  file[61] = static_cast<std::uint8_t>(kCount >> 8);
  file[62] = static_cast<std::uint8_t>(kShstrtab & 0xFF);
  file[63] = static_cast<std::uint8_t>(kShstrtab >> 8);
  return file;
}

// A thread-local variable is addressed relative to the thread pointer, so the
// loader has to know where the block is (`PT_TLS`) and every reference is a
// negative displacement from the pointer. The block is `.tdata`'s initialised
// bytes followed by `.tbss`, rounded up to the block's alignment.
static void testTls() {
  const std::vector<std::uint8_t> object = makeTlsObject();
  check(!object.empty(), "an object with a thread-local block is built");

  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"tls.o", object}}, LinkOptions{});
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker closes an image with a thread-local block");
  if (image.empty()) return;

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* text = findSection(sections, ".text");
  const SectionView* tdata = findSection(sections, ".tdata");
  const SectionView* tbss = findSection(sections, ".tbss");
  check(tdata != nullptr && tdata->type == 1 && (tdata->flags & 0x400) != 0 && tdata->size == 4,
        "`.tdata` is emitted as a TLS PROGBITS section");
  check(tbss != nullptr && tbss->type == 8 && (tbss->flags & 0x400) != 0 && tbss->size == 8,
        "`.tbss` is emitted as a TLS NOBITS section");
  check(tdata != nullptr && read32(image, tdata->offset) == 41,
        "the initialised half travels in the image");

  // `.tdata` is four bytes and `.tbss` wants eight-byte alignment, so the
  // zero-initialised half starts at offset 8 and the block is 16 bytes long.
  const std::uint64_t blockSize = 16;
  check(tbss != nullptr && tdata != nullptr && tbss->addr == tdata->addr + 8,
        "`.tbss` follows `.tdata` at the following aligned offset");

  const std::vector<PhdrView> phdrs = readPhdrs(image);
  bool hasTls = false;
  for (const PhdrView& phdr : phdrs) {
    if (phdr.type != 7) continue;  // PT_TLS
    hasTls = true;
    check(tdata != nullptr && phdr.offset == tdata->offset && phdr.vaddr == tdata->addr,
          "`PT_TLS` starts at `.tdata`");
    check(phdr.filesz == 4, "`PT_TLS` copies only the initialised half");
    check(phdr.memsz == blockSize, "`PT_TLS` covers the zero-initialised half too");
  }
  check(hasTls, "the image carries a `PT_TLS` segment");

  // `tv` sits at block offset 0 and `tz` at 8, and the block ends at the thread
  // pointer, so the displacements are `offset - 16`.
  check(text != nullptr && read32(image, text->offset + 4) == static_cast<std::uint32_t>(-16),
        "a `.tdata` reference resolves to `offset - blockSize`");
  check(text != nullptr && read32(image, text->offset + 12) == static_cast<std::uint32_t>(-8),
        "a `.tbss` reference resolves to its own offset in the block");

  // `-r` has to keep both halves and their type flags, or a second link would
  // place the block somewhere else and every reference would be wrong.
  const std::vector<std::uint8_t> combined =
      linkRelocatable(std::vector<LinkInput>{{"tls.o", object}}, LinkOptions{});
  const std::vector<SectionView> combinedSections = readSections(combined);
  const SectionView* combinedTdata = findSection(combinedSections, ".tdata");
  const SectionView* combinedTbss = findSection(combinedSections, ".tbss");
  check(combinedTdata != nullptr && (combinedTdata->flags & 0x400) != 0,
        "-r keeps `.tdata` and its TLS flag");
  check(combinedTbss != nullptr && combinedTbss->type == 8, "-r keeps `.tbss` as a NOBITS section");
  check(findSection(combinedSections, ".rela.text") != nullptr,
        "-r keeps the text relocation of a thread-local reference");

  const std::vector<std::uint8_t> relinked =
      linkHostedExecutable(std::vector<LinkInput>{{"tls.o", combined}}, LinkOptions{});
  const std::vector<SectionView> relinkedSections = readSections(relinked);
  const SectionView* relinkedText = findSection(relinkedSections, ".text");
  check(relinkedText != nullptr &&
            read32(relinked, relinkedText->offset + 4) == static_cast<std::uint32_t>(-16) &&
            read32(relinked, relinkedText->offset + 12) == static_cast<std::uint32_t>(-8),
        "an image linked from the `-r` output keeps the same displacements");

  // An absolute reference to a thread-local names a block offset rather than an
  // address, so it is reported instead of mis-linked. The dynamic models link --
  // `testTlsDynamic` covers them -- and TLSDESC, whose descriptor the loader has
  // to author, is refused by name.
  struct Rejection {
    std::uint32_t valueType;
    std::uint32_t zeroType;
    const char* needle;
    const char* what;
  };
  const Rejection rejections[] = {
      {1, 23, "is thread-local", "an absolute reference to a thread-local is reported"},
      {36, 23, "TLSDESC", "the TLSDESC dialect is reported by name"},
      {34, 23, "TLSDESC", "a TLSDESC GOT reference is reported by name"}};
  for (const Rejection& rejection : rejections) {
    std::string message;
    try {
      linkHostedExecutable(
          std::vector<LinkInput>{{"tls.o", makeTlsObject(rejection.valueType, rejection.zeroType)}},
          LinkOptions{});
    } catch (const LinkError& error) {
      message = error.what();
    }
    check(message.find(rejection.needle) != std::string::npos, rejection.what);
  }
}

static void testArchive() {
  const std::vector<std::uint8_t> mainObject = makeCallingObject("helper");
  const std::vector<std::uint8_t> helperObject =
      makeObject({0xB8, 42, 0, 0, 0, 0xC3}, {}, {{"helper", 0}});
  // If this member were pulled in, its unresolved `missing` would fail the link.
  const std::vector<std::uint8_t> unusedObject =
      makeCallingObject("missing");

  const std::vector<std::uint8_t> archive = makeArchive(
      {{"helper.o", helperObject}, {"unused.o", unusedObject}});
  const std::vector<std::uint8_t> image = linkHostedExecutable(
      std::vector<LinkInput>{{"main.o", mainObject}, {"libhelper.a", archive}},
      LinkOptions{});
  check(read16(image, 16) == 2, "an archive member is extracted into an ET_EXEC");
  const std::vector<SectionView> sections = readSections(image);
  const SectionView* rela = findSection(sections, ".rela.plt");
  check(rela != nullptr && rela->size == 24,
        "the extracted member resolves the call without a PLT entry");

  const std::vector<std::uint8_t> longNameArchive = makeArchive(
      {{"a_very_long_member_name_helper.o", helperObject}}, true);
  const std::vector<std::uint8_t> longNameImage = linkHostedExecutable(
      std::vector<LinkInput>{{"main.o", mainObject},
                             {"liblong.a", longNameArchive}},
      LinkOptions{});
  check(read16(longNameImage, 16) == 2,
        "a long archive member name is resolved through the // table");

  bool missing = false;
  try {
    const std::vector<std::uint8_t> incomplete =
        makeArchive({{"unused.o", unusedObject}});
    linkHostedExecutable(
        std::vector<LinkInput>{{"main.o", mainObject}, {"libbad.a", incomplete}},
        LinkOptions{});
  } catch (const LinkError& error) {
    missing = std::string(error.what()).find("undefined symbol") != std::string::npos;
  }
  check(missing, "an archive that does not define the symbol is reported");
}

static void testRelocatable() {
  const std::vector<std::uint8_t> mainObject = makeCallingObject("helper");
  const std::vector<std::uint8_t> helperObject =
      makeObject({0xB8, 42, 0, 0, 0, 0xC3}, {}, {{"helper", 0}});

  const std::vector<std::uint8_t> combined = linkRelocatable(
      std::vector<LinkInput>{{"main.o", mainObject}, {"helper.o", helperObject}},
      LinkOptions{});
  check(read16(combined, 16) == 1, "linkRelocatable emits ET_REL");
  check(read16(combined, 56) == 0, "a relocatable object has no program headers");

  const std::vector<SectionView> sections = readSections(combined);
  const SectionView* text = findSection(sections, ".text");
  const SectionView* rela = findSection(sections, ".rela.text");
  const SectionView* symtab = findSection(sections, ".symtab");
  check(text != nullptr && text->size == 22,
        "the relocatable .text concatenates both objects");
  check(rela != nullptr && rela->size == 24,
        "the cross-object relocation is preserved");
  check(symtab != nullptr, "the relocatable object carries a .symtab");

  const std::vector<std::string> names = readStaticSymbols(combined, sections);
  bool hasMain = false;
  bool hasHelper = false;
  std::size_t helperIndex = 0;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i] == "main") hasMain = true;
    if (names[i] == "helper") { hasHelper = true; helperIndex = i; }
  }
  check(hasMain && hasHelper, "main and helper are in the relocatable .symtab");
  if (rela != nullptr) {
    const std::uint64_t info = read64(combined, rela->offset + 8);
    check((info >> 32) == helperIndex,
          "the preserved relocation names the defined helper");
  }

  // The result is itself a valid linker input.
  const std::vector<std::uint8_t> image =
      linkHostedExecutable(combined, LinkOptions{});
  check(read16(image, 16) == 2,
        "the relocatable output can be linked into an executable");

  // An external reference survives `-r` and resolves in the final link.
  const std::vector<std::uint8_t> externalMain = makeCallingObject("write");
  const std::vector<std::uint8_t> externalCombined =
      linkRelocatable(std::vector<LinkInput>{{"write.o", externalMain}},
                      LinkOptions{});
  const std::vector<SectionView> externalSections = readSections(externalCombined);
  const std::vector<std::string> externalNames =
      readStaticSymbols(externalCombined, externalSections);
  bool hasWrite = false;
  for (const std::string& name : externalNames) {
    if (name == "write") hasWrite = true;
  }
  check(hasWrite, "an undefined symbol stays undefined across -r");
  const std::vector<std::uint8_t> externalImage =
      linkHostedExecutable(externalCombined, LinkOptions{});
  check(read16(externalImage, 16) == 2,
        "the final link resolves the preserved external symbol");

  // A relocatable link also accepts an archive.
  const std::vector<std::uint8_t> archive = makeArchive(
      {{"helper.o", helperObject}});
  const std::vector<std::uint8_t> archived = linkRelocatable(
      std::vector<LinkInput>{{"main.o", mainObject}, {"libhelper.a", archive}},
      LinkOptions{});
  check(read16(archived, 16) == 1, "linkRelocatable pulls an archive member");
}

// `.eh_frame` travels in the image, `.eh_frame_hdr` indexes it behind
// `PT_GNU_EH_FRAME`, and `.gcc_except_table` rides with `.rodata` so the LSDA
// pointers and their relocations survive. The header is what the unwinder
// binary-searches, so its shape and its entries are asserted, not just its
// presence.
static void testExcept() {
  const std::vector<std::uint8_t> object = makeExceptObject();
  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"except.o", object}}, LinkOptions{});
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker closes an image with a C++ exception table");
  if (image.empty()) return;

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* text = findSection(sections, ".text");
  const SectionView* ehFrame = findSection(sections, ".eh_frame");
  const SectionView* ehFrameHdr = findSection(sections, ".eh_frame_hdr");
  const SectionView* rodata = findSection(sections, ".rodata");
  check(ehFrame != nullptr && (ehFrame->flags & 0x2) != 0,
        "`.eh_frame` is emitted as allocated read-only data");
  check(ehFrameHdr != nullptr, "the image carries a generated `.eh_frame_hdr`");
  if (text == nullptr || ehFrame == nullptr || ehFrameHdr == nullptr) return;

  // One CIE, two FDEs and the terminator: the header is 12 bytes plus one
  // eight-byte entry per FDE.
  check(ehFrameHdr->size == 12 + 8 * 2, "the header holds one entry per FDE");
  check(image[ehFrameHdr->offset] == 1, "the header is version 1");
  check(image[ehFrameHdr->offset + 1] == 0x1B && image[ehFrameHdr->offset + 2] == 0x03 &&
            image[ehFrameHdr->offset + 3] == 0x3B,
        "the header names `pcrel|sdata4`, `udata4` and `datarel|sdata4`");

  const auto s32 = [&](std::uint64_t offset) {
    return static_cast<std::int32_t>(read32(image, offset));
  };
  const std::uint64_t framePointerField = ehFrameHdr->offset + 4;
  check(static_cast<std::uint64_t>(static_cast<std::int64_t>(ehFrameHdr->addr + 4) +
                                   s32(framePointerField)) == ehFrame->addr,
        "the header's frame pointer resolves to `.eh_frame`");
  check(read32(image, ehFrameHdr->offset + 8) == 2u, "the header counts both FDEs");

  // The entries are sorted by the range they describe, and each names the FDE
  // record the unwinder then reads.
  for (std::uint32_t i = 0; i < 2; ++i) {
    const std::uint64_t entry = ehFrameHdr->offset + 12 + 8 * i;
    const std::uint64_t location = ehFrameHdr->addr + static_cast<std::int64_t>(s32(entry));
    const std::uint64_t fde = ehFrameHdr->addr + static_cast<std::int64_t>(s32(entry + 4));
    check(location == text->addr + i, "a header entry names the frame's start address");
    check(fde == ehFrame->addr + 17 + 17 * i, "a header entry names its FDE record");
    check(read32(image, fde - ehFrame->addr + ehFrame->offset) == 13u,
          "the entry's FDE record is a real record");
  }

  // `.gcc_except_table` merges into `.rodata`, and its relocation is applied:
  // `helper` sits one byte into `.text`.
  check(rodata != nullptr, "`.gcc_except_table` travels in `.rodata`");
  bool lsdaResolved = false;
  if (rodata != nullptr) {
    for (std::uint64_t at = 0; at + 4 <= rodata->size; ++at) {
      if (read32(image, rodata->offset + at) == text->addr + 1) lsdaResolved = true;
    }
  }
  check(lsdaResolved, "a `.gcc_except_table` relocation resolves to the text address");

  const std::vector<PhdrView> phdrs = readPhdrs(image);
  bool hasEhFramePhdr = false;
  for (const PhdrView& phdr : phdrs) {
    if (phdr.type != 0x6474e550) continue;  // PT_GNU_EH_FRAME
    hasEhFramePhdr = true;
    check(phdr.offset == ehFrameHdr->offset && phdr.vaddr == ehFrameHdr->addr,
          "`PT_GNU_EH_FRAME` points at `.eh_frame_hdr`");
    check(phdr.filesz == ehFrameHdr->size, "`PT_GNU_EH_FRAME` covers the whole header");
  }
  check(hasEhFramePhdr, "the image carries a `PT_GNU_EH_FRAME` segment");

  // `-r` has to keep the frames and their relocations, or a second link has no
  // unwind information to index.
  const std::vector<std::uint8_t> combined =
      linkRelocatable(std::vector<LinkInput>{{"except.o", object}}, LinkOptions{});
  const std::vector<SectionView> combinedSections = readSections(combined);
  const SectionView* combinedFrame = findSection(combinedSections, ".eh_frame");
  const SectionView* combinedRela = findSection(combinedSections, ".rela.eh_frame");
  check(combinedFrame != nullptr && combinedFrame->size == ehFrame->size, "-r keeps `.eh_frame`");
  check(combinedRela != nullptr && combinedRela->size == 2 * 24,
        "-r keeps the two `.eh_frame` relocations");

  const std::vector<std::uint8_t> relinked =
      linkHostedExecutable(std::vector<LinkInput>{{"except.o", combined}}, LinkOptions{});
  const std::vector<SectionView> relinkedSections = readSections(relinked);
  const SectionView* relinkedText = findSection(relinkedSections, ".text");
  const SectionView* relinkedFrame = findSection(relinkedSections, ".eh_frame");
  const SectionView* relinkedHdr = findSection(relinkedSections, ".eh_frame_hdr");
  check(relinkedText != nullptr && relinkedFrame != nullptr && relinkedHdr != nullptr,
        "an image linked from the `-r` output regenerates the header");
  if (relinkedText != nullptr && relinkedFrame != nullptr && relinkedHdr != nullptr) {
    const auto relinkedS32 = [&](std::uint64_t offset) {
      return static_cast<std::int32_t>(read32(relinked, offset));
    };
    check(relinkedHdr->addr + static_cast<std::int64_t>(relinkedS32(relinkedHdr->offset + 12)) ==
              relinkedText->addr,
          "a relinked image's first entry names the same frame");
    check(relinkedHdr->addr + static_cast<std::int64_t>(relinkedS32(relinkedHdr->offset + 16)) ==
              relinkedFrame->addr + 17,
          "a relinked image's first entry names the same FDE");
  }
}

// A `-fPIC` object asks the loader's `__tls_get_addr` for its thread-local:
// the general-dynamic model reads a `{module, offset}` pair out of the GOT, the
// initial-exec one reads a single `TPOFF` word. Both are constants here -- the
// executable is module 1 and the symbol sits at a known offset in its block --
// so the linker writes them and the pair needs no dynamic TLS relocation.
static void testTlsDynamic() {
  {
    const std::vector<std::uint8_t> object = makeTlsDynamicObject(19);  // TLSGD
    std::vector<std::uint8_t> image;
    try {
      image = linkHostedExecutable(std::vector<LinkInput>{{"tlsgd.o", object}}, LinkOptions{});
    } catch (const LinkError& error) {
      std::printf("link error: %s\n", error.what());
    }
    check(!image.empty(), "the linker closes an object that calls `__tls_get_addr`");
    if (!image.empty()) {
      const std::vector<SectionView> sections = readSections(image);
      const SectionView* got = findSection(sections, ".got.plt");
      const SectionView* text = findSection(sections, ".text");
      bool imported = false;
      for (const std::string& name : readDynSymbols(image, sections)) {
        if (name == "__tls_get_addr") imported = true;
      }
      check(imported, "`__tls_get_addr` becomes an import");
      // Slots: 0 is `_DYNAMIC`, 1 and 2 the resolver's, then one per PLT entry
      // (`__libc_start_main` is always one) and the pair after those.
      const SectionView* relaPlt = findSection(sections, ".rela.plt");
      const std::uint64_t pairEntry = 3 + (relaPlt == nullptr ? 0 : relaPlt->size / 24);
      if (got != nullptr && text != nullptr) {
        check(got->size >= 8 * (pairEntry + 2), "the GOT carries a two-word TLS pair");
        check(read64(image, got->offset + 8 * pairEntry) == 1,
              "the pair's module word is 1, the executable's own module");
        check(read64(image, got->offset + 8 * pairEntry + 8) == 0,
              "the pair's offset word is the symbol's position in the block");
        // `lea rdi, [rip + pair]` is three bytes and a displacement; the PC is
        // the byte after it, so the pair sits seven bytes past the instruction.
        const std::int32_t displacement =
            static_cast<std::int32_t>(read32(image, text->offset + 3));
        check(got->addr + 8 * pairEntry == text->addr + 7 + static_cast<std::int64_t>(displacement),
              "the `lea` in `.text` names the pair");
      }
      check(findSection(sections, ".rela.dyn") == nullptr,
            "the pair is constant, so it needs no dynamic TLS relocation");
    }
  }
  {
    const std::vector<std::uint8_t> object = makeTlsDynamicObject(22);  // GOTTPOFF
    std::vector<std::uint8_t> image;
    try {
      image = linkHostedExecutable(std::vector<LinkInput>{{"tlsi.e.o", object}}, LinkOptions{});
    } catch (const LinkError& error) {
      std::printf("link error: %s\n", error.what());
    }
    check(!image.empty(), "the linker closes an object that reads an initial-exec slot");
    if (!image.empty()) {
      const std::vector<SectionView> sections = readSections(image);
      const SectionView* got = findSection(sections, ".got.plt");
      const SectionView* text = findSection(sections, ".text");
      if (got != nullptr && text != nullptr) {
        // No call, so the slot follows the header words and the PLT entries
        // directly. The block is 16 bytes, so the symbol at offset 0 sits 16
        // before the thread pointer -- the number the instruction would carry.
        const SectionView* relaPlt = findSection(sections, ".rela.plt");
        const std::uint64_t slotEntry = 3 + (relaPlt == nullptr ? 0 : relaPlt->size / 24);
        check(got->size >= 8 * (slotEntry + 1), "the GOT carries the initial-exec slot");
        check(read64(image, got->offset + 8 * slotEntry) == static_cast<std::uint64_t>(-16),
              "the slot holds the symbol's `TPOFF`");
        const std::int32_t displacement =
            static_cast<std::int32_t>(read32(image, text->offset + 3));
        check(got->addr + 8 * slotEntry == text->addr + 7 + static_cast<std::int64_t>(displacement),
              "the `mov` in `.text` names the slot");
      }
    }
  }
}

// A position-independent image carries no final address: the loader picks the
// base and adds it to every `R_X86_64_RELATIVE`, so the file has to describe
// each word it wrote.
static void testPie() {
  const std::vector<std::uint8_t> object = makeTlsObject();
  LinkOptions options;
  options.pie = true;
  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"pie.o", object}}, options);
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker writes a position-independent image");
  if (image.empty()) return;

  check(read16(image, 16) == 3, "`--pie` writes an `ET_DYN` image");
  check(read64(image, 24) < 0x10000, "the entry point is an offset, not an address");

  const std::vector<SectionView> sections = readSections(image);
  const SectionView* dynamic = findSection(sections, ".dynamic");
  const SectionView* got = findSection(sections, ".got.plt");
  const SectionView* relaDyn = findSection(sections, ".rela.dyn");
  check(dynamic != nullptr && got != nullptr && relaDyn != nullptr,
        "the image keeps its dynamic table, GOT and `.rela.dyn`");

  bool pieFlag = false;
  if (dynamic != nullptr) {
    for (const auto& entry : readDynamic(image, *dynamic)) {
      if (entry.first == 0x6ffffffb && (entry.second & 0x08000000) != 0) pieFlag = true;
    }
  }
  check(pieFlag, "`DT_FLAGS_1` carries `DF_1_PIE`");

  bool firstLoadAtZero = false;
  std::size_t loadCount = 0;
  for (const PhdrView& phdr : readPhdrs(image)) {
    if (phdr.type != 1) continue;  // PT_LOAD
    if (loadCount == 0) firstLoadAtZero = phdr.vaddr == 0;
    ++loadCount;
  }
  check(firstLoadAtZero, "the first segment starts at address 0");

  // GOT slot 0 holds `_DYNAMIC`; in a PIE that word is a RELATIVE whose addend
  // is the section's own address.
  bool relativeSlotZero = false;
  if (got != nullptr && relaDyn != nullptr && dynamic != nullptr) {
    for (std::uint64_t i = 0; i < relaDyn->size / 24; ++i) {
      const std::uint64_t entry = relaDyn->offset + i * 24;
      const std::uint32_t type = static_cast<std::uint32_t>(read64(image, entry + 8));
      if (type != 8 || read64(image, entry) != got->addr) continue;
      relativeSlotZero = read64(image, entry + 16) == dynamic->addr;
    }
  }
  check(relativeSlotZero, "GOT slot 0 is an `R_X86_64_RELATIVE` naming `.dynamic`");

  // The same object without `--pie` keeps the fixed base and needs no RELATIVE.
  std::vector<std::uint8_t> fixed;
  try {
    fixed = linkHostedExecutable(std::vector<LinkInput>{{"pie.o", object}}, LinkOptions{});
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!fixed.empty() && read16(fixed, 16) == 2, "without `--pie` the image is still `ET_EXEC`");

  // A 32-bit absolute reference cannot be re-based, which
  // `oskel.build_hosted_own_link_pie` pins with a real `-fno-pie` object: a
  // hand-built fixture here would need a symbol this file does not have.
}

// The SysV `.hash` function, so the lookup below is the loader's own.
static std::uint32_t sysvHash(const std::string& name) {
  std::uint32_t hash = 0;
  for (const char c : name) {
    hash = (hash << 4) + static_cast<std::uint8_t>(c);
    const std::uint32_t high = hash & 0xF0000000u;
    if (high != 0) hash ^= high >> 24;
    hash &= ~high;
  }
  return hash;
}

// The `.dynsym` index `dlsym` would answer for `name`: the loader hashes the
// name, takes the bucket and walks the chain, which is exactly what a shared
// library's consumer does.
[[maybe_unused]] static std::uint32_t hashLookup(const std::vector<std::uint8_t>& image,
                                                 const SectionView& hash, const SectionView& dynsym,
                                                 const SectionView& dynstr,
                                                 const std::string& name) {
  const std::uint32_t buckets = read32(image, hash.offset);
  const std::uint32_t chainCount = read32(image, hash.offset + 4);
  const std::uint64_t bucketTable = hash.offset + 8;
  const std::uint64_t chainTable = bucketTable + 4 * static_cast<std::uint64_t>(buckets);
  std::uint32_t index = read32(image, bucketTable + 4 * (sysvHash(name) % buckets));
  while (index != 0 && index < chainCount) {
    const std::uint64_t entry = dynsym.offset + index * 24;
    if (readString(image, dynstr.offset + read32(image, entry)) == name) return index;
    index = read32(image, chainTable + 4 * static_cast<std::uint64_t>(index));
  }
  return 0;
}

// `--emit-shared` through the own linker (PHASE 10.6): an `ET_DYN` with no
// entry point, no `PT_INTERP`, the export defined in `.dynsym` and reachable
// through `.hash`, a `DT_SONAME`, and `DF_1_NOW` instead of `DF_1_PIE`.
// `oskel.build_library_shared_own` runs the same shape against a real C caller.
static void testSharedLibrary() {
  const std::vector<std::uint8_t> text = {0x8D, 0x04, 0x37, 0xC3};  // lea eax,[rdi+rsi]; ret
  const std::vector<std::uint8_t> object = makeObject(text, {}, {{"add", 0}});
  LinkOptions options;
  options.shared = true;
  options.exports = {"add"};
  options.soname = "libadd.so";
  std::vector<std::uint8_t> image;
  try {
    image = linkHostedExecutable(std::vector<LinkInput>{{"add.o", object}}, options);
  } catch (const LinkError& error) {
    std::printf("link error: %s\n", error.what());
  }
  check(!image.empty(), "the linker writes a shared library");
  if (image.empty()) return;

  check(read16(image, 16) == 3, "a shared library is `ET_DYN`");
  check(read64(image, 24) == 0, "a shared library has no entry point");
  bool hasInterp = false;
  std::size_t loadCount = 0;
  for (const PhdrView& phdr : readPhdrs(image)) {
    if (phdr.type == 3) hasInterp = true;  // PT_INTERP
    if (phdr.type == 1) ++loadCount;
  }
  check(!hasInterp, "a shared library has no `PT_INTERP`");
  check(loadCount >= 3, "a shared library keeps its loadable segments");

  const std::vector<SectionView> sections = readSections(image);
  check(findSection(sections, ".interp") == nullptr, "there is no `.interp` section");
  check(findSection(sections, ".text.start") == nullptr, "there is no `_start`");

  const SectionView* dynamic = findSection(sections, ".dynamic");
  const SectionView* dynstr = findSection(sections, ".dynstr");
  const SectionView* dynsym = findSection(sections, ".dynsym");
  const SectionView* hash = findSection(sections, ".hash");
  const SectionView* textSection = findSection(sections, ".text");
  check(dynamic != nullptr && dynstr != nullptr && dynsym != nullptr && hash != nullptr &&
            textSection != nullptr,
        "the image keeps its dynamic tables");
  if (dynamic == nullptr || dynstr == nullptr || dynsym == nullptr || hash == nullptr ||
      textSection == nullptr) {
    return;
  }

  bool hasSoname = false;
  bool hasPie = false;
  bool hasNow = false;
  for (const auto& tag : readDynamic(image, *dynamic)) {
    if (tag.first == 14) hasSoname = readString(image, dynstr->offset + tag.second) == "libadd.so";
    if (tag.first == 0x6ffffffb) {
      hasPie = (tag.second & 0x08000000) != 0;
      hasNow = (tag.second & 0x1) != 0;
    }
  }
  check(hasSoname, "`DT_SONAME` names the library");
  check(hasNow && !hasPie, "`DT_FLAGS_1` says `DF_1_NOW`, never `DF_1_PIE`");

  const std::uint32_t index = hashLookup(image, *hash, *dynsym, *dynstr, "add");
  check(index != 0, "`.hash` finds the exported name");
  if (index != 0) {
    const std::uint64_t entry = dynsym->offset + index * 24;
    const std::uint8_t info = image[entry + 4];
    check((info & 0x0F) == 2, "the export is a `STT_FUNC`");
    check((info >> 4) == 1, "the export is `STB_GLOBAL`");
    check(read16(image, entry + 6) != 0, "the export is defined, not `SHN_UNDEF`");
    check(read64(image, entry + 8) >= textSection->addr &&
              read64(image, entry + 8) < textSection->addr + textSection->size,
          "the export points into `.text`");
  }
  check(hashLookup(image, *hash, *dynsym, *dynstr, "main") == 0,
        "a name the library does not define is not in `.hash`");

  // The surface is what the caller asked for: an export nobody listed stays
  // local, which is the difference between a library and an executable.
  LinkOptions unlisted = options;
  unlisted.exports = {"missing"};
  bool rejected = false;
  try {
    linkHostedExecutable(std::vector<LinkInput>{{"add.o", object}}, unlisted);
  } catch (const LinkError& error) {
    rejected = std::string(error.what()).find("exported symbol 'missing'") != std::string::npos;
  }
  check(rejected, "an export the inputs do not define is reported by name");

  // A shared library cannot carry a copy relocation, so a data import is
  // refused instead of silently made private.
  ExternalRef data;
  data.patchAt = 1;
  data.symbol = "stdout";
  data.call = false;
  const std::vector<std::uint8_t> withData =
      makeObject({0x48, 0x8B, 0x05, 0, 0, 0, 0, 0xC3}, {data}, {{"peek", 0}});
  LinkOptions dataOptions = options;
  dataOptions.exports = {"peek"};
  bool dataRejected = false;
  try {
    linkHostedExecutable(std::vector<LinkInput>{{"data.o", withData}}, dataOptions);
  } catch (const LinkError& error) {
    dataRejected = std::string(error.what()).find("cannot copy it") != std::string::npos;
  }
  check(dataRejected, "a data import is refused for a shared library");

  // Windows has its own container (PHASE 10.3f, `link_pe_test`'s
  // `testSharedLibrary`), so a Windows library is written rather than refused.
  // The PE writer takes a COFF object, which is why this case builds its own.
  const std::vector<std::uint8_t> coff =
      buildRelocatableObject(Target::winX64(), {0xC3}, {}, {}, {{"add", 0}});
  LinkOptions windows = options;
  windows.target = Target::winX64();
  windows.soname = "add.dll";
  bool windowsWritten = false;
  try {
    const std::vector<std::uint8_t> dll =
        linkHostedExecutable(std::vector<LinkInput>{{"add.obj", coff}}, windows);
    windowsWritten =
        dll.size() > 0x200 && (read16(dll, 0x56) & 0x2000) != 0 && read32(dll, 0x58 + 16) == 0;
  } catch (const LinkError&) {
    windowsWritten = false;
  }
  check(windowsWritten, "a Windows shared library is written with the DLL flag");

  // macOS has its own container too: an `MH_DYLIB` with `LC_ID_DYLIB` and an
  // export trie (`link_macho_test`'s `testSharedLibrary`). The Mach-O writer
  // takes a Mach-O object, which is why this case builds its own.
  const std::vector<std::uint8_t> mach =
      buildRelocatableObject(Target::macX64(), {0xC3}, {}, {}, {{"add", 0}});
  LinkOptions mac = options;
  mac.target = Target::macX64();
  mac.soname = "libadd.dylib";
  bool macWritten = false;
  try {
    const std::vector<std::uint8_t> dylib =
        linkHostedExecutable(std::vector<LinkInput>{{"add.o", mach}}, mac);
    macWritten = read32(dylib, 0) == 0xFEEDFACF && read32(dylib, 12) == 6;
  } catch (const LinkError&) {
    macWritten = false;
  }
  check(macWritten, "a macOS shared library is written as `MH_DYLIB`");

  // `--pie` and a library are different artefacts: one has an entry point.
  bool pieRejected = false;
  try {
    LinkOptions both = options;
    both.pie = true;
    linkHostedExecutable(std::vector<LinkInput>{{"add.o", object}}, both);
  } catch (const LinkError& error) {
    pieRejected = std::string(error.what()).find("--pie") != std::string::npos;
  }
  check(pieRejected, "`--pie` and a shared library are mutually exclusive");
}

#endif  // __linux__

int main() {
  testTargets();
#ifdef __linux__
  testMinimalImage();
  testExternalCall();
  testErrors();
  testMultipleObjects();
  testDataSection();
  testInitArray();
  testTls();
  testTlsDynamic();
  testPie();
  testSharedLibrary();
  testExcept();
  testArchive();
  testRelocatable();
#else
  std::printf("skipping image checks: the own linker targets x86-64 Linux\n");
#endif
  if (g_failures != 0) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("all linker checks passed\n");
  return 0;
}
