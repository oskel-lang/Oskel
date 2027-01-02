#include "native/link.h"
#include "native/macho.h"
#include "native/pe_link.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// ELF constants (System V gABI + the x86-64 psABI). Named so the layout below
// reads like the specification instead of like magic numbers.
// ---------------------------------------------------------------------------
constexpr std::uint64_t kBaseAddress = 0x400000;
constexpr std::uint64_t kPageSize = 0x1000;

constexpr std::uint8_t kElfClass64 = 2;
constexpr std::uint8_t kElfDataLsb = 1;
constexpr std::uint8_t kEvCurrent = 1;
constexpr std::uint16_t kEtRel = 1;
constexpr std::uint16_t kEtExec = 2;
constexpr std::uint16_t kEtDyn = 3;
constexpr std::uint16_t kEmX86_64 = 62;

constexpr std::uint32_t kShtNull = 0;
constexpr std::uint32_t kShtProgbits = 1;
constexpr std::uint32_t kShtSymtab = 2;
constexpr std::uint32_t kShtStrtab = 3;
constexpr std::uint32_t kShtRela = 4;
constexpr std::uint32_t kShtHash = 5;
constexpr std::uint32_t kShtDynamic = 6;
constexpr std::uint32_t kShtNobits = 8;
constexpr std::uint32_t kShtDynsym = 11;
constexpr std::uint32_t kShtInitArray = 14;
constexpr std::uint32_t kShtFiniArray = 15;

constexpr std::uint64_t kShfWrite = 0x1;
constexpr std::uint64_t kShfAlloc = 0x2;
constexpr std::uint64_t kShfExecInstr = 0x4;
constexpr std::uint64_t kShfTls = 0x400;

constexpr std::uint8_t kStbLocal = 0;
constexpr std::uint8_t kStbGlobal = 1;
constexpr std::uint8_t kStbWeak = 2;
constexpr std::uint8_t kSttNotype = 0;
constexpr std::uint8_t kSttObject = 1;
constexpr std::uint8_t kSttFunc = 2;
constexpr std::uint8_t kSttSection = 3;
constexpr std::uint8_t kSttFile = 4;
constexpr std::uint16_t kShnUndef = 0;
constexpr std::uint16_t kShnAbs = 0xfff1;
constexpr std::uint16_t kShnCommon = 0xfff2;

constexpr std::uint32_t kR_x86_64_64 = 1;
constexpr std::uint32_t kR_x86_64Pc32 = 2;
constexpr std::uint32_t kR_x86_64Plt32 = 4;
constexpr std::uint32_t kR_x86_64Copy = 5;
constexpr std::uint32_t kR_x86_64GlobDat = 6;
constexpr std::uint32_t kR_x86_64JumpSlot = 7;
constexpr std::uint32_t kR_x86_64Relative = 8;
constexpr std::uint32_t kR_x86_64GotPcRel = 9;
constexpr std::uint32_t kR_x86_64_32 = 10;
constexpr std::uint32_t kR_x86_64_32S = 11;
constexpr std::uint32_t kR_x86_64DtpMod64 = 16;
constexpr std::uint32_t kR_x86_64DtpOff64 = 17;
constexpr std::uint32_t kR_x86_64Tpoff64 = 18;
constexpr std::uint32_t kR_x86_64TlsGd = 19;
constexpr std::uint32_t kR_x86_64TlsLd = 20;
constexpr std::uint32_t kR_x86_64DtpOff32 = 21;
constexpr std::uint32_t kR_x86_64GotTpOff = 22;
constexpr std::uint32_t kR_x86_64Tpoff32 = 23;
constexpr std::uint32_t kR_x86_64GotPc32TlsDesc = 34;
constexpr std::uint32_t kR_x86_64TlsDesc = 36;
constexpr std::uint32_t kR_x86_64TlsDescCall = 37;
constexpr std::uint32_t kR_x86_64GotPcRelX = 41;
constexpr std::uint32_t kR_x86_64RexGotPcRelX = 42;

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPtDynamic = 2;
constexpr std::uint32_t kPtInterp = 3;
constexpr std::uint32_t kPtPhdr = 6;
constexpr std::uint32_t kPtTls = 7;
constexpr std::uint32_t kPtGnuStack = 0x6474e551;
constexpr std::uint32_t kPtGnuEhFrame = 0x6474e550;

constexpr std::uint32_t kPfX = 1;
constexpr std::uint32_t kPfW = 2;
constexpr std::uint32_t kPfR = 4;

constexpr std::int64_t kDtNull = 0;
constexpr std::int64_t kDtNeeded = 1;
constexpr std::int64_t kDtPltRelSz = 2;
constexpr std::int64_t kDtPltGot = 3;
constexpr std::int64_t kDtHash = 4;
constexpr std::int64_t kDtStrtab = 5;
constexpr std::int64_t kDtSymtab = 6;
constexpr std::int64_t kDtRela = 7;
constexpr std::int64_t kDtRelaSz = 8;
constexpr std::int64_t kDtRelaEnt = 9;
constexpr std::int64_t kDtStrsz = 10;
constexpr std::int64_t kDtSyment = 11;
constexpr std::int64_t kDtSoname = 14;
constexpr std::int64_t kDtPltRel = 20;
constexpr std::int64_t kDtDebug = 21;
constexpr std::int64_t kDtJmprel = 23;
constexpr std::int64_t kDtBindNow = 24;
constexpr std::int64_t kDtInitArray = 25;
constexpr std::int64_t kDtFiniArray = 26;
constexpr std::int64_t kDtInitArraySz = 27;
constexpr std::int64_t kDtFiniArraySz = 28;
constexpr std::int64_t kDtFlags = 30;
constexpr std::uint64_t kDfBindNow = 0x8;
constexpr std::int64_t kDtFlags1 = 0x6ffffffb;
constexpr std::uint64_t kDf1Now = 0x1;
constexpr std::uint64_t kDf1Pie = 0x08000000;

constexpr std::uint64_t kEhdrSize = 64;
constexpr std::uint64_t kPhdrSize = 56;
constexpr std::uint64_t kShdrSize = 64;
constexpr std::uint64_t kSymSize = 24;
constexpr std::uint64_t kRelaSize = 24;
constexpr std::uint64_t kDynSize = 16;
constexpr std::uint64_t kStartSize = 34;

constexpr const char* kInterpreter = "/lib64/ld-linux-x86-64.so.2";

// The loaded part of an object. Every `.text*` section becomes Text, every
// `.rodata*` Rodata, `.data*` Data and `.bss*` Bss; `.init_array`/`.fini_array`
// carry the C++ static constructors and destructors, which the dynamic loader
// runs before the entry point and after the program returns. `.tdata`/`.tbss`
// are the thread-local block, which `PT_TLS` describes and no segment maps.
// Anything else is ignored (`.eh_frame`, `.note.*`, `.debug_*`, `.gcc_except_table`).
enum class SectionKind {
  Ignored,
  Text,
  Rodata,
  Data,
  Bss,
  InitArray,
  FiniArray,
  Tdata,
  Tbss,
  EhFrame
};

// A bounds-checked little-endian reader. Every offset the linker trusts comes
// from a file it did not write, so a short or lying header is a diagnostic, not
// an out-of-bounds read.
class Reader {
 public:
  explicit Reader(const std::vector<std::uint8_t>& data) : data_(data) {}

  std::uint8_t u8(std::uint64_t offset) const {
    check(offset, 1);
    return data_[offset];
  }
  std::uint16_t u16(std::uint64_t offset) const {
    check(offset, 2);
    return static_cast<std::uint16_t>(data_[offset]) |
           static_cast<std::uint16_t>(data_[offset + 1] << 8);
  }
  std::uint32_t u32(std::uint64_t offset) const {
    check(offset, 4);
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      value |= static_cast<std::uint32_t>(data_[offset + i]) << (8 * i);
    }
    return value;
  }
  std::uint64_t u64(std::uint64_t offset) const {
    check(offset, 8);
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
      value |= static_cast<std::uint64_t>(data_[offset + i]) << (8 * i);
    }
    return value;
  }

 private:
  void check(std::uint64_t offset, std::uint64_t size) const {
    if (offset > data_.size() || size > data_.size() - offset) {
      throw LinkError("truncated ELF data");
    }
  }

  const std::vector<std::uint8_t>& data_;
};

std::string readCString(const Reader& reader, std::uint64_t offset) {
  std::string text;
  while (true) {
    const std::uint8_t byte = reader.u8(offset++);
    if (byte == 0) break;
    text.push_back(static_cast<char>(byte));
  }
  return text;
}

std::uint64_t alignUp(std::uint64_t value, std::uint64_t alignment) {
  const std::uint64_t remainder = value % alignment;
  return remainder == 0 ? value : value + (alignment - remainder);
}

void put8(std::vector<std::uint8_t>& out, std::uint64_t offset, std::uint8_t value) {
  if (offset >= out.size()) throw LinkError("internal: image write out of range");
  out[offset] = value;
}

void put16(std::vector<std::uint8_t>& out, std::uint64_t offset, std::uint16_t value) {
  for (int i = 0; i < 2; ++i) {
    put8(out, offset + i, static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
  }
}

void put32(std::vector<std::uint8_t>& out, std::uint64_t offset, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    put8(out, offset + i, static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
  }
}

void put64(std::vector<std::uint8_t>& out, std::uint64_t offset, std::uint64_t value) {
  for (int i = 0; i < 8; ++i) {
    put8(out, offset + i, static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
  }
}

// ELF's string table hash. Used for the SysV `.hash` section; the loader only
// needs it to be a valid table, but a correct one keeps lookup cost sane.
std::uint32_t elfHash(const std::string& name) {
  std::uint32_t hash = 0;
  for (const char c : name) {
    hash = (hash << 4) + static_cast<std::uint8_t>(c);
    const std::uint32_t high = hash & 0xF0000000u;
    if (high != 0) hash ^= high >> 24;
    hash &= ~high;
  }
  return hash;
}

// A string table that hands back the offset it stored each name at. ELF string
// tables start with a NUL byte, so offset 0 is the empty string.
struct StringTable {
  std::string data = std::string(1, '\0');
  std::unordered_map<std::string, std::uint32_t> offsets;

  std::uint32_t add(const std::string& text) {
    const auto found = offsets.find(text);
    if (found != offsets.end()) return found->second;
    const std::uint32_t offset = static_cast<std::uint32_t>(data.size());
    data += text;
    data.push_back('\0');
    offsets.emplace(text, offset);
    return offset;
  }
};

struct Section {
  std::uint16_t index = 0;
  std::string name;
  std::uint32_t type = kShtNull;
  std::uint64_t flags = 0;
  std::uint64_t offset = 0;
  std::uint64_t size = 0;
  std::uint32_t link = 0;
  std::uint32_t info = 0;
  std::uint64_t addralign = 1;
  std::uint64_t entsize = 0;
};

std::vector<Section> readSections(const Reader& reader, std::uint64_t shoff,
                                  std::uint16_t shentsize, std::uint16_t shnum,
                                  std::uint16_t shstrndx) {
  std::vector<Section> sections(shnum);
  for (std::uint16_t i = 0; i < shnum; ++i) {
    const std::uint64_t base = shoff + static_cast<std::uint64_t>(i) * shentsize;
    Section& section = sections[i];
    section.index = i;
    section.type = reader.u32(base + 4);
    section.flags = reader.u64(base + 8);
    section.offset = reader.u64(base + 24);
    section.size = reader.u64(base + 32);
    section.link = reader.u32(base + 40);
    section.info = reader.u32(base + 44);
    section.addralign = reader.u64(base + 48);
    section.entsize = reader.u64(base + 56);
  }
  const Section& names = sections[shstrndx];
  for (std::uint16_t i = 0; i < shnum; ++i) {
    const std::uint64_t base = shoff + static_cast<std::uint64_t>(i) * shentsize;
    const std::uint32_t nameOffset = reader.u32(base);
    if (nameOffset < names.size) {
      sections[i].name = readCString(reader, names.offset + nameOffset);
    }
  }
  return sections;
}

const Section* findSection(const std::vector<Section>& sections,
                           const std::string& name) {
  for (const Section& section : sections) {
    if (section.name == name) return &section;
  }
  return nullptr;
}

// Rejects a section whose declared extent leaves the file before any offset is
// computed from it. The input is usually our own object, but the linker also
// reads system shared libraries, and a lying `sh_size` must be a diagnostic,
// not an out-of-range read.
void requireSectionInFile(const Section& section, std::size_t fileSize,
                          const std::string& name) {
  if (section.offset > fileSize || section.size > fileSize - section.offset) {
    throw LinkError("section '" + name + "' lies outside the file");
  }
}

struct ObjectSymbol {
  std::string name;
  std::uint8_t info = 0;
  std::uint16_t shndx = kShnUndef;
  std::uint64_t value = 0;
  std::uint64_t size = 0;
};

struct Rela {
  std::uint64_t offset = 0;
  std::uint32_t symbol = 0;
  std::uint32_t type = 0;
  std::int64_t addend = 0;
  SectionKind section = SectionKind::Text;
  std::uint64_t sectionOffset = 0;  // within the object's section-kind block
  std::uint64_t sectionSize = 0;
};

// Where a defined symbol lives in the output image. `offset` is relative to
// `.text` or `.rodata`; the executable link adds the section's file offset and
// the base address, and a relocatable link keeps the offset as-is. `type` and
// `size` are what a shared library publishes in `.dynsym`: a consumer reads a
// function's name and address, and `st_size` is part of the contract even when
// nothing in this tree measures it.
struct Definition {
  std::uint64_t offset = 0;
  SectionKind section = SectionKind::Text;
  std::uint8_t binding = kStbGlobal;
  std::uint8_t type = kSttNotype;
  std::uint64_t size = 0;
};

struct ObjectFile {
  std::string name;
  std::vector<std::uint8_t> text;
  std::vector<std::uint8_t> rodata;
  std::vector<std::uint8_t> data;
  std::vector<std::uint8_t> initArray;
  std::vector<std::uint8_t> finiArray;
  std::vector<std::uint8_t> tdata;
  std::vector<std::uint8_t> ehFrame;
  std::uint64_t bssSize = 0;
  std::uint64_t tbssSize = 0;
  std::uint64_t tdataAlign = 1;
  std::uint64_t tbssAlign = 1;
  std::vector<ObjectSymbol> symbols;
  std::vector<Rela> relas;
  std::vector<std::string> sectionNames;
  std::vector<SectionKind> sectionKinds;   // indexed by section index
  std::vector<std::uint64_t> sectionOffsets;  // within the kind block
  std::uint64_t textOffset = 0;
  std::uint64_t rodataOffset = 0;
  std::uint64_t dataOffset = 0;
  std::uint64_t bssOffset = 0;
  std::uint64_t initArrayOffset = 0;
  std::uint64_t finiArrayOffset = 0;
  std::uint64_t tdataOffset = 0;
  std::uint64_t tbssOffset = 0;
  std::uint64_t ehFrameOffset = 0;
  std::unordered_map<std::string, Definition> definitions;
};

bool sectionNameHasPrefix(const std::string& name, const char* prefix) {
  const std::size_t length = std::strlen(prefix);
  if (name.size() < length || name.compare(0, length, prefix) != 0) return false;
  return name.size() == length || name[length] == '.';
}

SectionKind sectionKindForName(const std::string& name) {
  if (sectionNameHasPrefix(name, ".text")) return SectionKind::Text;
  if (sectionNameHasPrefix(name, ".rodata")) return SectionKind::Rodata;
  if (sectionNameHasPrefix(name, ".data")) return SectionKind::Data;
  if (sectionNameHasPrefix(name, ".bss")) return SectionKind::Bss;
  if (sectionNameHasPrefix(name, ".init_array")) return SectionKind::InitArray;
  if (sectionNameHasPrefix(name, ".fini_array")) return SectionKind::FiniArray;
  if (sectionNameHasPrefix(name, ".tdata")) return SectionKind::Tdata;
  if (sectionNameHasPrefix(name, ".tbss")) return SectionKind::Tbss;
  // `.eh_frame` is its own block because the executable link reads it back to
  // build `.eh_frame_hdr`; `.gcc_except_table` is ordinary read-only data whose
  // symbols a C++ FDE points at, so it travels with `.rodata`.
  if (name == ".eh_frame") return SectionKind::EhFrame;
  if (sectionNameHasPrefix(name, ".gcc_except_table")) return SectionKind::Rodata;
  return SectionKind::Ignored;
}

ObjectFile parseObject(const std::vector<std::uint8_t>& bytes,
                       const std::string& name) {
  if (bytes.size() < kEhdrSize) throw LinkError("object is too small to be ELF64");
  const Reader reader(bytes);
  if (reader.u8(0) != 0x7F || reader.u8(1) != 'E' || reader.u8(2) != 'L' ||
      reader.u8(3) != 'F') {
    throw LinkError("object is not an ELF file");
  }
  if (reader.u8(4) != kElfClass64) throw LinkError("object is not ELF64");
  if (reader.u8(5) != kElfDataLsb) throw LinkError("object is not little-endian");
  if (reader.u16(16) != kEtRel) {
    throw LinkError("object is not relocatable (ET_REL)");
  }
  if (reader.u16(18) != kEmX86_64) throw LinkError("object is not x86-64");

  const std::uint64_t shoff = reader.u64(40);
  const std::uint16_t shentsize = reader.u16(58);
  const std::uint16_t shnum = reader.u16(60);
  const std::uint16_t shstrndx = reader.u16(62);
  if (shnum == 0) throw LinkError("object has no section table");
  if (shentsize < kShdrSize) {
    throw LinkError("object has an unsupported section header size");
  }
  if (shstrndx >= shnum) {
    throw LinkError("object has an invalid section name table");
  }
  const std::vector<Section> sections =
      readSections(reader, shoff, shentsize, shnum, shstrndx);

  const Section* symtab = findSection(sections, ".symtab");
  const Section* strtab = findSection(sections, ".strtab");
  if (symtab == nullptr || strtab == nullptr) {
    throw LinkError("object has no symbol table");
  }
  if (symtab->size % kSymSize != 0) {
    throw LinkError("object has a malformed symbol table");
  }
  requireSectionInFile(*symtab, bytes.size(), ".symtab");
  requireSectionInFile(*strtab, bytes.size(), ".strtab");

  ObjectFile object;
  object.name = name;
  object.sectionKinds.assign(sections.size(), SectionKind::Ignored);
  object.sectionOffsets.assign(sections.size(), 0);
  for (const Section& section : sections) object.sectionNames.push_back(section.name);

  std::uint64_t textSize = 0;
  std::uint64_t rodataSize = 0;
  std::uint64_t dataSize = 0;
  std::uint64_t initArraySize = 0;
  std::uint64_t finiArraySize = 0;
  std::uint64_t tdataSize = 0;
  std::uint64_t ehFrameSize = 0;
  const auto blockFor = [&](SectionKind kind) -> std::vector<std::uint8_t>& {
    switch (kind) {
      case SectionKind::Text:
        return object.text;
      case SectionKind::Rodata:
        return object.rodata;
      case SectionKind::InitArray:
        return object.initArray;
      case SectionKind::FiniArray:
        return object.finiArray;
      case SectionKind::Tdata:
        return object.tdata;
      case SectionKind::EhFrame:
        return object.ehFrame;
      default:
        return object.data;
    }
  };
  const auto runningSize = [&](SectionKind kind) -> std::uint64_t& {
    switch (kind) {
      case SectionKind::Text:
        return textSize;
      case SectionKind::Rodata:
        return rodataSize;
      case SectionKind::InitArray:
        return initArraySize;
      case SectionKind::FiniArray:
        return finiArraySize;
      case SectionKind::Tdata:
        return tdataSize;
      case SectionKind::EhFrame:
        return ehFrameSize;
      default:
        return dataSize;
    }
  };
  for (const Section& section : sections) {
    const SectionKind kind = sectionKindForName(section.name);
    if (kind == SectionKind::Ignored) continue;
    object.sectionKinds[section.index] = kind;
    if (kind == SectionKind::Bss) {
      object.sectionOffsets[section.index] = alignUp(object.bssSize, 8);
      object.bssSize = object.sectionOffsets[section.index] + section.size;
      continue;
    }
    if (kind == SectionKind::Tbss) {
      object.sectionOffsets[section.index] = alignUp(object.tbssSize, section.addralign);
      object.tbssSize = object.sectionOffsets[section.index] + section.size;
      object.tbssAlign = std::max(object.tbssAlign, section.addralign);
      continue;
    }
    requireSectionInFile(section, bytes.size(), section.name);
    std::uint64_t& size = runningSize(kind);
    std::vector<std::uint8_t>& target = blockFor(kind);
    std::uint64_t alignment = 16;
    if (kind == SectionKind::InitArray || kind == SectionKind::FiniArray ||
        kind == SectionKind::EhFrame) {
      alignment = 8;
    } else if (kind == SectionKind::Tdata) {
      alignment = section.addralign;
      object.tdataAlign = std::max(object.tdataAlign, section.addralign);
    }
    object.sectionOffsets[section.index] = alignUp(size, alignment);
    target.resize(object.sectionOffsets[section.index], 0);
    target.insert(target.end(),
                  bytes.begin() + static_cast<std::ptrdiff_t>(section.offset),
                  bytes.begin() + static_cast<std::ptrdiff_t>(section.offset +
                                                              section.size));
    size = object.sectionOffsets[section.index] + section.size;
  }

  const std::uint64_t symbolCount = symtab->size / kSymSize;
  object.symbols.resize(symbolCount);
  for (std::uint64_t i = 0; i < symbolCount; ++i) {
    const std::uint64_t base = symtab->offset + i * kSymSize;
    const std::uint32_t nameOffset = reader.u32(base);
    ObjectSymbol& symbol = object.symbols[i];
    symbol.info = reader.u8(base + 4);
    symbol.shndx = reader.u16(base + 6);
    symbol.value = reader.u64(base + 8);
    symbol.size = reader.u64(base + 16);
    if (nameOffset != 0) {
      if (nameOffset >= strtab->size) {
        throw LinkError("object has a symbol name outside .strtab");
      }
      symbol.name = readCString(reader, strtab->offset + nameOffset);
    }
  }

  for (const Section& section : sections) {
    if (section.name.compare(0, 6, ".rela.") != 0) continue;
    if (section.size % kRelaSize != 0) {
      throw LinkError("object has a malformed relocation table");
    }
    if (section.info >= sections.size()) {
      throw LinkError("relocation table '" + section.name +
                      "' names an invalid target section");
    }
    const Section& targetSection = sections[section.info];
    const SectionKind kind = object.sectionKinds[targetSection.index];
    if (kind == SectionKind::Ignored) continue;
    if (kind == SectionKind::Bss) {
      throw LinkError("object '" + name + "' has a relocation in a NOBITS section");
    }
    requireSectionInFile(section, bytes.size(), section.name);
    const std::uint64_t relaCount = section.size / kRelaSize;
    for (std::uint64_t i = 0; i < relaCount; ++i) {
      const std::uint64_t base = section.offset + i * kRelaSize;
      const std::uint64_t info = reader.u64(base + 8);
      Rela entry;
      entry.offset = reader.u64(base);
      entry.symbol = static_cast<std::uint32_t>(info >> 32);
      entry.type = static_cast<std::uint32_t>(info & 0xFFFFFFFFu);
      entry.addend = static_cast<std::int64_t>(reader.u64(base + 16));
      entry.section = kind;
      entry.sectionOffset = object.sectionOffsets[targetSection.index];
      entry.sectionSize = targetSection.size;
      object.relas.push_back(entry);
    }
  }
  return object;
}

// ---------------------------------------------------------------------------
// `ar` archives (System V / GNU). A member is an ELF object; the symbol index
// member is ignored because each member carries its own `.symtab`. Only the
// members that define a still-undefined symbol are pulled in.
// ---------------------------------------------------------------------------
struct ArchiveMember {
  std::string name;
  std::vector<std::uint8_t> data;
};

bool startsWith(const std::vector<std::uint8_t>& bytes, const char* text) {
  const std::size_t length = std::strlen(text);
  return bytes.size() >= length &&
         std::memcmp(bytes.data(), text, length) == 0;
}

bool isArchive(const std::vector<std::uint8_t>& bytes) {
  return startsWith(bytes, "!<arch>\n");
}

bool isThinArchive(const std::vector<std::uint8_t>& bytes) {
  return startsWith(bytes, "!<thin>\n");
}

std::string trimArchiveField(const char* data, std::size_t size) {
  std::size_t end = size;
  while (end > 0 && (data[end - 1] == ' ' || data[end - 1] == '\0')) --end;
  return std::string(data, end);
}

std::uint64_t parseArchiveDecimal(const char* data, std::size_t size,
                                  const std::string& archiveName) {
  std::uint64_t value = 0;
  std::size_t i = 0;
  while (i < size && data[i] == ' ') ++i;
  if (i == size) {
    throw LinkError("'" + archiveName + "' has an empty numeric field");
  }
  for (; i < size && data[i] != ' '; ++i) {
    if (data[i] < '0' || data[i] > '9') {
      throw LinkError("'" + archiveName + "' has a malformed numeric field");
    }
    value = value * 10 + static_cast<std::uint64_t>(data[i] - '0');
  }
  return value;
}

std::vector<ArchiveMember> parseArchive(const std::vector<std::uint8_t>& bytes,
                                        const std::string& archiveName) {
  std::vector<ArchiveMember> members;
  std::string longNames;
  std::size_t pos = 8;  // past "!<arch>\n"
  while (pos + 60 <= bytes.size()) {
    const char* header = reinterpret_cast<const char*>(bytes.data() + pos);
    if (header[58] != '`' || header[59] != '\n') {
      throw LinkError("'" + archiveName + "' has a malformed member header");
    }
    const std::string raw = trimArchiveField(header, 16);
    const std::uint64_t size = parseArchiveDecimal(header + 48, 10, archiveName);
    const std::size_t dataPos = pos + 60;
    if (size > bytes.size() - dataPos) {
      throw LinkError("'" + archiveName + "' has a truncated member");
    }
    if (raw == "//") {
      longNames.assign(reinterpret_cast<const char*>(bytes.data() + dataPos),
                       static_cast<std::size_t>(size));
    } else if (raw == "/" || raw == "/SYM64/") {
      // The symbol index is redundant; each member's own `.symtab` is read.
    } else {
      std::string memberName = raw;
      if (raw.size() > 1 && raw[0] == '/' &&
          std::isdigit(static_cast<unsigned char>(raw[1])) != 0) {
        std::size_t offset = 0;
        for (std::size_t i = 1; i < raw.size(); ++i) {
          if (raw[i] < '0' || raw[i] > '9') {
            throw LinkError("'" + archiveName + "' has a malformed long member name");
          }
          offset = offset * 10 + static_cast<std::size_t>(raw[i] - '0');
        }
        if (offset >= longNames.size()) {
          throw LinkError("'" + archiveName + "' has an invalid long member name");
        }
        std::size_t end = offset;
        while (end < longNames.size() && longNames[end] != '\n' &&
               longNames[end] != '\0') {
          ++end;
        }
        memberName.assign(longNames.data() + offset, end - offset);
      }
      if (!memberName.empty() && memberName.back() == '/') memberName.pop_back();
      ArchiveMember member;
      member.name = memberName;
      member.data.assign(bytes.begin() + static_cast<std::ptrdiff_t>(dataPos),
                         bytes.begin() + static_cast<std::ptrdiff_t>(dataPos + size));
      members.push_back(std::move(member));
    }
    pos = dataPos + static_cast<std::size_t>(size);
    if ((pos & 1u) != 0) ++pos;  // members are two-byte aligned
  }
  return members;
}

bool isDefinedGlobal(const ObjectSymbol& symbol) {
  if (symbol.name.empty() || symbol.shndx == kShnUndef) return false;
  if ((symbol.info & 0x0F) == kSttSection) return false;
  const std::uint8_t binding = static_cast<std::uint8_t>(symbol.info >> 4);
  return binding == kStbGlobal || binding == kStbWeak;
}

// Expands explicit objects and archives into the objects to link, pulling an
// archive member only when it defines a symbol that is still undefined.
// `seeds` are symbols the link needs before any object asks for them. An
// executable link seeds `main`, because the `_start` this linker writes calls
// it: without the seed an archive holding the program's only member would
// contribute nothing, since no object would ever request `main`. A `-r` link
// passes no seed and leaves every symbol undefined.
std::vector<ObjectFile> resolveInputs(const std::vector<LinkInput>& inputs,
                                      const std::vector<std::string>& seeds = {}) {
  std::vector<ObjectFile> objects;
  struct Archive {
    std::string name;
    std::vector<ArchiveMember> members;
  };
  std::vector<Archive> archives;
  for (const LinkInput& input : inputs) {
    if (isThinArchive(input.bytes)) {
      throw LinkError("'" + input.name +
                      "' is a thin archive, which the linker does not support");
    }
    if (isArchive(input.bytes)) {
      archives.push_back({input.name, parseArchive(input.bytes, input.name)});
    } else {
      objects.push_back(parseObject(input.bytes, input.name));
    }
  }
  if (archives.empty()) return objects;

  struct Member {
    std::string name;
    ObjectFile object;
    bool used = false;
  };
  std::vector<Member> members;
  for (const Archive& archive : archives) {
    for (const ArchiveMember& member : archive.members) {
      if (member.data.size() < 4 || member.data[0] != 0x7F ||
          member.data[1] != 'E' || member.data[2] != 'L' ||
          member.data[3] != 'F') {
        continue;  // a symbol index or long-name table, not an object
      }
      Member parsed;
      parsed.name = archive.name + "(" + member.name + ")";
      parsed.object = parseObject(member.data, parsed.name);
      members.push_back(std::move(parsed));
    }
  }

  std::unordered_set<std::string> definedNames;
  const auto collectDefined = [&](const ObjectFile& object) {
    for (const ObjectSymbol& symbol : object.symbols) {
      if (isDefinedGlobal(symbol)) definedNames.insert(symbol.name);
    }
  };
  for (const ObjectFile& object : objects) collectDefined(object);

  bool changed = true;
  while (changed) {
    changed = false;
    std::unordered_set<std::string> undefined;
    for (const std::string& seed : seeds) {
      if (definedNames.count(seed) == 0) undefined.insert(seed);
    }
    const auto collectUndefined = [&](const ObjectFile& object) {
      for (const ObjectSymbol& symbol : object.symbols) {
        if (symbol.name.empty() || symbol.shndx != kShnUndef) continue;
        const std::uint8_t binding = static_cast<std::uint8_t>(symbol.info >> 4);
        if (binding != kStbGlobal && binding != kStbWeak) continue;
        if (definedNames.count(symbol.name) == 0) undefined.insert(symbol.name);
      }
    };
    for (const ObjectFile& object : objects) collectUndefined(object);
    for (const Member& member : members) {
      if (member.used) collectUndefined(member.object);
    }
    if (undefined.empty()) break;
    for (Member& member : members) {
      if (member.used) continue;
      bool needed = false;
      for (const ObjectSymbol& symbol : member.object.symbols) {
        if (isDefinedGlobal(symbol) && undefined.count(symbol.name) != 0) {
          needed = true;
          break;
        }
      }
      if (!needed) continue;
      member.used = true;
      collectDefined(member.object);
      objects.push_back(member.object);
      changed = true;
    }
  }
  return objects;
}

// Fills each object's `definitions` and returns the global (cross-object)
// symbol table. Duplicate strong definitions are an error; a strong definition
// wins over a weak one.
std::unordered_map<std::string, Definition> buildDefinitions(
    std::vector<ObjectFile>& objects) {
  std::unordered_map<std::string, Definition> global;
  for (ObjectFile& object : objects) {
    for (const ObjectSymbol& symbol : object.symbols) {
      if (symbol.name.empty() || symbol.shndx == kShnUndef) continue;
      if ((symbol.info & 0x0F) == kSttSection) continue;
      if ((symbol.info & 0x0F) == kSttFile) continue;
      if (symbol.shndx == kShnAbs || symbol.shndx == kShnCommon) {
        throw LinkError("symbol '" + symbol.name +
                        "' has an unsupported section index");
      }
      if (symbol.shndx >= object.sectionKinds.size()) {
        throw LinkError("symbol '" + symbol.name +
                        "' has an out-of-range section index");
      }
      const SectionKind kind = object.sectionKinds[symbol.shndx];
      if (kind == SectionKind::Ignored) {
        std::string section = "an unknown section";
        if (symbol.shndx < object.sectionNames.size()) {
          section = "'" + object.sectionNames[symbol.shndx] + "'";
        }
        throw LinkError("object '" + object.name + "' defines '" + symbol.name +
                        "' in " + section + ", which the linker does not load");
      }
      Definition definition;
      definition.section = kind;
      definition.offset = object.sectionOffsets[symbol.shndx] + symbol.value;
      if (kind == SectionKind::Text) {
        definition.offset += object.textOffset;
      } else if (kind == SectionKind::Rodata) {
        definition.offset += object.rodataOffset;
      } else if (kind == SectionKind::Data) {
        definition.offset += object.dataOffset;
      } else if (kind == SectionKind::InitArray) {
        definition.offset += object.initArrayOffset;
      } else if (kind == SectionKind::FiniArray) {
        definition.offset += object.finiArrayOffset;
      } else if (kind == SectionKind::Tdata) {
        definition.offset += object.tdataOffset;
      } else if (kind == SectionKind::Tbss) {
        definition.offset += object.tbssOffset;
      } else if (kind == SectionKind::EhFrame) {
        definition.offset += object.ehFrameOffset;
      } else {
        definition.offset += object.bssOffset;
      }
      definition.binding = static_cast<std::uint8_t>(symbol.info >> 4);
      definition.type = static_cast<std::uint8_t>(symbol.info & 0x0F);
      definition.size = symbol.size;
      object.definitions.emplace(symbol.name, definition);
      if (definition.binding != kStbGlobal && definition.binding != kStbWeak) {
        continue;
      }
      auto found = global.find(symbol.name);
      if (found == global.end()) {
        global.emplace(symbol.name, definition);
      } else if (found->second.binding == kStbWeak &&
                 definition.binding == kStbGlobal) {
        found->second = definition;
      } else if (found->second.binding == kStbGlobal &&
                 definition.binding == kStbWeak) {
        // The strong definition wins.
      } else {
        throw LinkError("duplicate symbol '" + symbol.name + "'");
      }
    }
  }
  return global;
}

std::vector<std::uint8_t> readFileBytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  in.seekg(0, std::ios::end);
  const std::streamoff size = in.tellg();
  if (size <= 0) return {};
  in.seekg(0, std::ios::beg);
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  in.read(reinterpret_cast<char*>(bytes.data()), size);
  if (!in) return {};
  return bytes;
}

bool fileExists(const std::string& path) {
  std::ifstream probe(path, std::ios::binary);
  return probe.good();
}

std::string baseName(const std::string& path) {
  const std::size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

struct LibrarySymbol {
  std::uint8_t type = kSttNotype;
  std::uint64_t size = 0;
};

struct SharedLibrary {
  std::string fileName;
  std::string soname;
  // The libraries this one loads itself. `libstdc++` keeps `__gxx_personality_v0`
  // but not the unwinder, which lives in `libgcc_s`, so a symbol name is looked
  // up in the closure and only the directly named libraries become DT_NEEDED.
  std::vector<std::string> needed;
  std::unordered_set<std::string> exports;
  // A defined data symbol needs a copy relocation in a non-PIE executable, so
  // its type and size travel with the export list.
  std::unordered_map<std::string, LibrarySymbol> symbols;
};

SharedLibrary loadSharedLibrary(const std::string& path) {
  const std::vector<std::uint8_t> bytes = readFileBytes(path);
  if (bytes.empty()) throw LinkError("cannot read '" + path + "'");
  if (bytes.size() < kEhdrSize) throw LinkError("'" + path + "' is too small");
  const Reader reader(bytes);
  if (reader.u8(0) != 0x7F || reader.u8(1) != 'E' || reader.u8(2) != 'L' ||
      reader.u8(3) != 'F') {
    throw LinkError("'" + path + "' is not an ELF file");
  }
  if (reader.u8(4) != kElfClass64 || reader.u8(5) != kElfDataLsb) {
    throw LinkError("'" + path + "' is not a little-endian ELF64 file");
  }
  const std::uint16_t type = reader.u16(16);
  if (type != kEtDyn && type != kEtExec) {
    throw LinkError("'" + path + "' is not a shared object");
  }
  if (reader.u16(18) != kEmX86_64) throw LinkError("'" + path + "' is not x86-64");

  const std::uint64_t shoff = reader.u64(40);
  const std::uint16_t shentsize = reader.u16(58);
  const std::uint16_t shnum = reader.u16(60);
  const std::uint16_t shstrndx = reader.u16(62);
  if (shnum == 0 || shentsize < kShdrSize || shstrndx >= shnum) {
    throw LinkError("'" + path + "' has no usable section table");
  }
  const std::vector<Section> sections =
      readSections(reader, shoff, shentsize, shnum, shstrndx);
  const Section* dynsym = findSection(sections, ".dynsym");
  const Section* dynstr = findSection(sections, ".dynstr");
  const Section* dynamic = findSection(sections, ".dynamic");
  if (dynsym == nullptr || dynstr == nullptr) {
    throw LinkError("'" + path + "' has no dynamic symbol table");
  }
  requireSectionInFile(*dynsym, bytes.size(), ".dynsym");
  requireSectionInFile(*dynstr, bytes.size(), ".dynstr");
  if (dynamic != nullptr) requireSectionInFile(*dynamic, bytes.size(), ".dynamic");
  if (dynsym->size % kSymSize != 0) {
    throw LinkError("'" + path + "' has a malformed dynamic symbol table");
  }

  SharedLibrary library;
  library.fileName = baseName(path);
  const std::uint64_t count = dynsym->size / kSymSize;
  for (std::uint64_t i = 0; i < count; ++i) {
    const std::uint64_t base = dynsym->offset + i * kSymSize;
    const std::uint32_t nameOffset = reader.u32(base);
    const std::uint16_t shndx = reader.u16(base + 6);
    if (nameOffset == 0 || shndx == kShnUndef || nameOffset >= dynstr->size) {
      continue;
    }
    std::string name = readCString(reader, dynstr->offset + nameOffset);
    library.exports.insert(name);
    LibrarySymbol symbol;
    symbol.type = static_cast<std::uint8_t>(reader.u8(base + 4) & 0x0F);
    symbol.size = reader.u64(base + 16);
    library.symbols.emplace(std::move(name), symbol);
  }

  if (dynamic != nullptr && dynamic->size % kDynSize == 0) {
    const std::uint64_t entries = dynamic->size / kDynSize;
    for (std::uint64_t i = 0; i < entries; ++i) {
      const std::uint64_t base = dynamic->offset + i * kDynSize;
      const std::int64_t tag = static_cast<std::int64_t>(reader.u64(base));
      const std::uint64_t value = reader.u64(base + 8);
      if (tag == kDtNull) break;
      if (tag == kDtSoname && value < dynstr->size) {
        library.soname = readCString(reader, dynstr->offset + value);
      } else if (tag == kDtNeeded && value < dynstr->size) {
        library.needed.push_back(readCString(reader, dynstr->offset + value));
      }
    }
  }
  return library;
}

void appendPathList(std::vector<std::string>& out, const char* value) {
  if (value == nullptr) return;
  const std::string list(value);
  std::size_t start = 0;
  while (start <= list.size()) {
    const std::size_t end = list.find(':', start);
    const std::string dir =
        list.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (!dir.empty()) out.push_back(dir);
    if (end == std::string::npos) break;
    start = end + 1;
  }
}

std::string findLibraryFile(const std::string& fileName,
                            const std::vector<std::string>& directories) {
  for (const std::string& directory : directories) {
    if (directory.empty()) continue;
    std::string candidate = directory;
    if (candidate.back() != '/' && candidate.back() != '\\') candidate += '/';
    candidate += fileName;
    if (fileExists(candidate)) return candidate;
  }
  return {};
}

// `-l<name>` needs the dev symlink (`lib<name>.so`) to know the file, and a
// program needs only the runtime file to run. A C++ toolchain keeps
// `libstdc++.so` in its private directory, so accepting `lib<name>.so.6` is what
// makes the commonest C++ runtime findable without teaching the linker every
// toolchain's layout. The shortest match wins (`libstdc++.so.6` over
// `libstdc++.so.6.0.33`) because that is the name the loader resolves.
std::string findVersionedLibrary(const std::string& fileName,
                                 const std::vector<std::string>& directories) {
  const std::string prefix = fileName + ".";
  std::string best;
  std::size_t bestParts = 0;
  for (const std::string& directory : directories) {
    if (directory.empty()) continue;
    std::error_code error;
    std::filesystem::directory_iterator entry(directory, error);
    if (error) continue;
    for (; entry != std::filesystem::directory_iterator(); entry.increment(error)) {
      if (error) break;
      const std::string name = entry->path().filename().string();
      if (name.size() <= prefix.size() || name.compare(0, prefix.size(), prefix) != 0) {
        continue;
      }
      bool versioned = true;
      std::size_t parts = 1;
      for (std::size_t i = prefix.size(); i < name.size(); ++i) {
        if (name[i] == '.') {
          ++parts;
        } else if (name[i] < '0' || name[i] > '9') {
          versioned = false;
          break;
        }
      }
      if (!versioned) continue;
      if (best.empty() || parts < bestParts ||
          (parts == bestParts && name > std::filesystem::path(best).filename().string())) {
        best = entry->path().string();
        bestParts = parts;
      }
    }
  }
  return best;
}

bool isSafeLibraryName(const std::string& name) {
  if (name.empty()) return false;
  for (const char c : name) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '+' ||
                    c == '-' || c == '.';
    if (!ok) return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// `.eh_frame` / `.eh_frame_hdr` (DWARF call frame information).
//
// The own linker reads the frame records twice: before the layout, only to
// count them -- the header's size follows from the count -- and after the
// patches, when the encoded addresses are final, to build the binary-search
// table `PT_GNU_EH_FRAME` names. Only the compact 32-bit form and the pointer
// encodings a C++ object actually uses are read; anything else is reported
// rather than guessed, because a wrong table makes the unwinder mis-read a
// frame instead of failing cleanly.
// ---------------------------------------------------------------------------
struct EhFrameEntry {
  std::uint64_t initialLocation = 0;
  std::uint64_t record = 0;  // the FDE's offset inside `.eh_frame`
};

std::uint16_t ehRead16(const std::vector<std::uint8_t>& bytes, std::size_t at) {
  if (at + 2 > bytes.size()) throw LinkError("`.eh_frame` has a truncated record");
  return static_cast<std::uint16_t>(bytes[at]) | static_cast<std::uint16_t>(bytes[at + 1] << 8);
}

std::uint32_t ehRead32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
  if (at + 4 > bytes.size()) throw LinkError("`.eh_frame` has a truncated record");
  std::uint32_t value = 0;
  for (int i = 3; i >= 0; --i) value = (value << 8) | bytes[at + static_cast<std::size_t>(i)];
  return value;
}

std::uint64_t ehRead64(const std::vector<std::uint8_t>& bytes, std::size_t at) {
  if (at + 8 > bytes.size()) throw LinkError("`.eh_frame` has a truncated record");
  std::uint64_t value = 0;
  for (int i = 7; i >= 0; --i) value = (value << 8) | bytes[at + static_cast<std::size_t>(i)];
  return value;
}

std::uint64_t ehUleb(const std::vector<std::uint8_t>& bytes, std::size_t& at) {
  std::uint64_t value = 0;
  int shift = 0;
  while (true) {
    if (at >= bytes.size()) throw LinkError("`.eh_frame` has a truncated LEB128 value");
    const std::uint8_t byte = bytes[at++];
    value |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
    if ((byte & 0x80) == 0) return value;
    shift += 7;
    if (shift > 63) throw LinkError("`.eh_frame` has a malformed LEB128 value");
  }
}

std::int64_t ehSleb(const std::vector<std::uint8_t>& bytes, std::size_t& at) {
  std::int64_t value = 0;
  int shift = 0;
  std::uint8_t byte = 0;
  do {
    if (at >= bytes.size()) throw LinkError("`.eh_frame` has a truncated LEB128 value");
    byte = bytes[at++];
    value |= static_cast<std::int64_t>(byte & 0x7F) << shift;
    shift += 7;
    if (shift > 63) throw LinkError("`.eh_frame` has a malformed LEB128 value");
  } while ((byte & 0x80) != 0);
  if (shift < 64 && (byte & 0x40) != 0) value |= -(static_cast<std::int64_t>(1) << shift);
  return value;
}

// Reads one encoded pointer. `fieldAddress` is the address of the field itself
// (what `pcrel` is relative to) and `dataBase` the one `datarel` uses.
std::uint64_t ehReadEncoded(const std::vector<std::uint8_t>& bytes, std::size_t& at,
                            std::uint8_t encoding, std::uint64_t fieldAddress,
                            std::uint64_t dataBase) {
  if ((encoding & 0x80) != 0) {
    throw LinkError(
        "`.eh_frame` uses an indirect encoded pointer, which the own "
        "linker does not read");
  }
  std::int64_t value = 0;
  switch (encoding & 0x0F) {
    case 0x00:  // absptr
      value = static_cast<std::int64_t>(ehRead64(bytes, at));
      at += 8;
      break;
    case 0x02:  // udata2
      value = ehRead16(bytes, at);
      at += 2;
      break;
    case 0x03:  // udata4
      value = ehRead32(bytes, at);
      at += 4;
      break;
    case 0x04:  // udata8
      value = static_cast<std::int64_t>(ehRead64(bytes, at));
      at += 8;
      break;
    case 0x0A:  // sdata2
      value = static_cast<std::int16_t>(ehRead16(bytes, at));
      at += 2;
      break;
    case 0x0B:  // sdata4
      value = static_cast<std::int32_t>(ehRead32(bytes, at));
      at += 4;
      break;
    case 0x0C:  // sdata8
      value = static_cast<std::int64_t>(ehRead64(bytes, at));
      at += 8;
      break;
    default:
      throw LinkError("`.eh_frame` uses an encoded pointer width the own linker does not read");
  }
  switch (encoding & 0x70) {
    case 0x00:
      return static_cast<std::uint64_t>(value);
    case 0x10:  // pcrel
      return static_cast<std::uint64_t>(value + static_cast<std::int64_t>(fieldAddress));
    case 0x30:  // datarel
      return static_cast<std::uint64_t>(value + static_cast<std::int64_t>(dataBase));
    default:
      throw LinkError("`.eh_frame` uses a pointer encoding the own linker does not read");
  }
}

// `address` is where the block will be mapped. It only affects the decoded
// values, never the record structure, which is why the counting pass can pass
// zero and ignore the results.
std::vector<EhFrameEntry> readEhFrame(const std::vector<std::uint8_t>& bytes,
                                      std::uint64_t address) {
  std::vector<EhFrameEntry> entries;
  std::unordered_map<std::size_t, std::uint8_t> encodings;  // CIE offset -> FDE encoding
  std::size_t at = 0;
  while (at + 4 <= bytes.size()) {
    const std::uint32_t length = ehRead32(bytes, at);
    if (length == 0) break;  // terminator, then padding
    if (length == 0xFFFFFFFFu) {
      throw LinkError("`.eh_frame` uses 64-bit DWARF, which the own linker does not read");
    }
    const std::size_t record = at;
    const std::size_t end = record + 4 + length;
    if (end > bytes.size()) throw LinkError("`.eh_frame` has a truncated record");
    const std::uint32_t id = ehRead32(bytes, record + 4);
    if (id == 0) {
      // CIE: [version][augmentation\0][code align][data align][return reg], then
      // the `z` augmentation block. Only `zR` (the FDE encoding), `zL` (the LSDA
      // encoding), `zP` (the personality, already relocated) and `zS` (a signal
      // frame) are read; the rest is reported by name.
      std::size_t cursor = record + 8;
      if (cursor >= end) throw LinkError("`.eh_frame` has a truncated CIE");
      ++cursor;  // version
      std::string augmentation;
      while (cursor < end && bytes[cursor] != 0) {
        augmentation.push_back(static_cast<char>(bytes[cursor++]));
      }
      if (cursor >= end) {
        throw LinkError("`.eh_frame` has an unterminated CIE augmentation");
      }
      ++cursor;
      ehUleb(bytes, cursor);  // code alignment, unused
      ehSleb(bytes, cursor);  // data alignment, unused
      if (cursor >= end) throw LinkError("`.eh_frame` has a truncated CIE");
      if (bytes[record + 8] == 1) {
        ++cursor;  // the return address register is one byte in version 1
      } else {
        ehUleb(bytes, cursor);
      }
      std::uint8_t encoding = 0x00;  // absptr
      if (!augmentation.empty()) {
        if (augmentation[0] != 'z') {
          throw LinkError("`.eh_frame` uses the '" + augmentation +
                          "' CIE augmentation, which the own linker does not read");
        }
        const std::uint64_t size = ehUleb(bytes, cursor);
        const std::size_t blockEnd = cursor + static_cast<std::size_t>(size);
        if (blockEnd > end) throw LinkError("`.eh_frame` has a malformed CIE augmentation");
        for (std::size_t i = 1; i < augmentation.size(); ++i) {
          const char tag = augmentation[i];
          if (tag == 'R') {
            if (cursor >= blockEnd) throw LinkError("`.eh_frame` has a malformed CIE augmentation");
            encoding = bytes[cursor++];
          } else if (tag == 'L') {
            if (cursor >= blockEnd) throw LinkError("`.eh_frame` has a malformed CIE augmentation");
            ++cursor;  // the LSDA encoding; the FDE data is opaque to the table
          } else if (tag == 'P') {
            if (cursor >= blockEnd) throw LinkError("`.eh_frame` has a malformed CIE augmentation");
            const std::uint8_t personality = bytes[cursor++];
            ehReadEncoded(bytes, cursor, static_cast<std::uint8_t>(personality & 0x7F),
                          address + cursor, address);
          } else if (tag == 'S') {
            // A signal frame changes nothing in the table.
          } else {
            throw LinkError(std::string("`.eh_frame` uses the '") + tag +
                            "' augmentation, which the own linker does not read");
          }
        }
        cursor = blockEnd;
      }
      encodings.emplace(record, encoding);
    } else {
      const std::size_t cie = record + 4 - id;
      const auto found = encodings.find(cie);
      if (found == encodings.end()) {
        throw LinkError("`.eh_frame` has an FDE whose CIE does not precede it");
      }
      std::size_t cursor = record + 8;
      EhFrameEntry entry;
      entry.record = record;
      entry.initialLocation =
          ehReadEncoded(bytes, cursor, found->second, address + cursor, address);
      // The range shares the width, never the rebasing.
      ehReadEncoded(bytes, cursor, static_cast<std::uint8_t>(found->second & 0x0F),
                    address + cursor, address);
      entries.push_back(entry);
    }
    at = end;
  }
  return entries;
}

std::vector<std::uint8_t> mergeEhFrame(const std::vector<ObjectFile>& objects, std::uint64_t size) {
  std::vector<std::uint8_t> merged(static_cast<std::size_t>(size), 0);
  for (const ObjectFile& object : objects) {
    if (object.ehFrame.empty()) continue;
    std::memcpy(merged.data() + object.ehFrameOffset, object.ehFrame.data(), object.ehFrame.size());
  }
  return merged;
}

// Version 1 with `pcrel|sdata4` for the frame pointer, `udata4` for the count and
// a `datarel|sdata4` table of `(initial location, FDE address)` pairs: the same
// shape `ld` writes, and what `_Unwind_Find_FDE` binary-searches.
std::vector<std::uint8_t> buildEhFrameHeader(std::vector<EhFrameEntry> entries,
                                             std::uint64_t ehFrameAddress,
                                             std::uint64_t headerAddress) {
  std::stable_sort(entries.begin(), entries.end(),
                   [](const EhFrameEntry& left, const EhFrameEntry& right) {
                     return left.initialLocation < right.initialLocation;
                   });
  std::vector<std::uint8_t> header(12 + 8 * entries.size(), 0);
  header[0] = 1;     // version
  header[1] = 0x1B;  // eh_frame_ptr_enc: DW_EH_PE_pcrel | DW_EH_PE_sdata4
  header[2] = 0x03;  // fde_count_enc: DW_EH_PE_udata4
  header[3] = 0x3B;  // table_enc: DW_EH_PE_datarel | DW_EH_PE_sdata4
  const auto put32 = [&](std::size_t at, std::int64_t value) {
    for (std::size_t byte = 0; byte < 4; ++byte) {
      header[at + byte] = static_cast<std::uint8_t>((value >> (8 * byte)) & 0xFF);
    }
  };
  put32(4,
        static_cast<std::int64_t>(ehFrameAddress) - static_cast<std::int64_t>(headerAddress + 4));
  put32(8, static_cast<std::int64_t>(entries.size()));
  for (std::size_t i = 0; i < entries.size(); ++i) {
    put32(12 + 8 * i, static_cast<std::int64_t>(entries[i].initialLocation) -
                          static_cast<std::int64_t>(headerAddress));
    put32(16 + 8 * i, static_cast<std::int64_t>(ehFrameAddress + entries[i].record) -
                          static_cast<std::int64_t>(headerAddress));
  }
  return header;
}

}  // namespace

bool parseSubsystemName(const std::string& name, PeSubsystem& out) {
  if (name == "console") {
    out = PeSubsystem::Console;
    return true;
  }
  if (name == "windows") {
    out = PeSubsystem::Windows;
    return true;
  }
  return false;
}

bool isOwnLinkerTarget(const Target& target) {
  if (target.arch == Arch::Aarch64) {
    // The arm64 half is the Mach-O writer, executable and `-r` alike: the merge
    // copies text and rodata and re-emits each relocation with the type, the
    // pcrel bit and the length the input carried.
    return target.os == Os::MacOs && target.abi == Abi::Aapcs64;
  }
  if (target.arch != Arch::X86_64) return false;
  if (target.os == Os::Linux && target.abi == Abi::SysV) return true;
  if (target.os == Os::Windows && target.abi == Abi::Win64) return true;
  if (target.os == Os::MacOs && target.abi == Abi::SysV) return true;
  return false;
}

std::vector<std::uint8_t> linkHostedExecutable(
    const std::vector<LinkInput>& inputs, const LinkOptions& options) {
  if (options.shared && options.target.os != Os::Linux && options.target.os != Os::Windows &&
      options.target.os != Os::MacOs) {
    throw LinkError(
        "the own linker writes a shared library for x86_64-linux-sysv, "
        "x86_64-windows-win64 and x86_64-macos-sysv only");
  }
  if (options.shared && options.pie) {
    throw LinkError(
        "'--pie' writes an executable; a shared library is position independent already");
  }
  if (options.target.os == Os::MacOs) {
    return linkMachOExecutable(inputs, options);
  }
  if (options.target.os == Os::Windows) {
    return linkWindowsExecutable(inputs, options);
  }
  if (!isOwnLinkerTarget(options.target)) {
    throw LinkError(
        "the own linker supports x86_64-linux-sysv, x86_64-windows-win64 and x86_64-macos-sysv");
  }
  // A position-independent image is loaded wherever the kernel's ASLR puts it,
  // so every address in it is relative to a base this link does not choose.
  // Only the ELF writer speaks `ET_DYN`; the PE and Mach-O images have their own
  // base rules and no `R_X86_64_RELATIVE`.
  if (options.pie && options.target.os != Os::Linux) {
    throw LinkError("--pie writes a position-independent image for x86_64-linux-sysv only");
  }
  // A shared library is position independent for the same reason and by the
  // same machinery: base 0, `ET_DYN`, and an `R_X86_64_RELATIVE` for every
  // absolute word the image stores.
  const bool positionIndependent = options.pie || options.shared;
  const std::uint64_t imageBase = positionIndependent ? 0 : kBaseAddress;
  // An executable is seeded with `main`, because the `_start` this linker writes
  // calls it. A shared library has no entry point and no `_start`, so a consumer
  // reference is the only thing that can pull a member out of an archive.
  std::vector<ObjectFile> objects = resolveInputs(
      inputs, options.shared ? std::vector<std::string>{} : std::vector<std::string>{"main"});
  if (objects.empty()) throw LinkError("no input objects");

  std::uint64_t textSize = 0;
  std::uint64_t rodataSize = 0;
  std::uint64_t dataSize = 0;
  std::uint64_t bssSize = 0;
  std::uint64_t initArraySize = 0;
  std::uint64_t finiArraySize = 0;
  std::uint64_t tdataSize = 0;
  std::uint64_t tbssStart = 0;
  std::uint64_t tbssSize = 0;
  std::uint64_t tlsTdataAlign = 1;
  std::uint64_t tlsTbssAlign = 1;
  for (ObjectFile& object : objects) {
    object.textOffset = alignUp(textSize, 16);
    textSize = object.textOffset + object.text.size();
    object.rodataOffset = alignUp(rodataSize, 16);
    rodataSize = object.rodataOffset + object.rodata.size();
    object.dataOffset = alignUp(dataSize, 16);
    dataSize = object.dataOffset + object.data.size();
    object.initArrayOffset = alignUp(initArraySize, 8);
    initArraySize = object.initArrayOffset + object.initArray.size();
    object.finiArrayOffset = alignUp(finiArraySize, 8);
    finiArraySize = object.finiArrayOffset + object.finiArray.size();
    object.bssOffset = alignUp(bssSize, 8);
    bssSize = object.bssOffset + object.bssSize;
    object.tdataOffset = alignUp(tdataSize, object.tdataAlign);
    tdataSize = object.tdataOffset + object.tdata.size();
    tlsTdataAlign = std::max(tlsTdataAlign, object.tdataAlign);
    tlsTbssAlign = std::max(tlsTbssAlign, object.tbssAlign);
  }
  std::uint64_t ehFrameSize = 0;
  for (ObjectFile& object : objects) {
    object.ehFrameOffset = alignUp(ehFrameSize, 8);
    ehFrameSize = object.ehFrameOffset + object.ehFrame.size();
  }
  // The thread-local block is every object's `.tdata`, then its `.tbss`: the
  // two are separate allocations, so the zero-initialised half starts where the
  // initialised one ends.
  tbssStart = alignUp(tdataSize, tlsTbssAlign);
  std::uint64_t tbssCursor = tbssStart;
  for (ObjectFile& object : objects) {
    tbssCursor = alignUp(tbssCursor, object.tbssAlign);
    object.tbssOffset = tbssCursor;
    tbssCursor += object.tbssSize;
  }
  tbssSize = tbssCursor - tbssStart;
  const std::uint64_t tlsAlign = std::max(tlsTdataAlign, tlsTbssAlign);
  const std::uint64_t tlsMemSize = tbssCursor;
  const std::uint64_t tlsTpOffset = alignUp(tlsMemSize, tlsAlign);

  const std::unordered_map<std::string, Definition> definitions =
      buildDefinitions(objects);
  // An executable's `_start` calls `main`, so the link needs it. A shared
  // library defines no `main`: its surface is the `export fn` list, checked
  // below.
  const auto mainDefinition = definitions.find("main");
  if (!options.shared) {
    if (mainDefinition == definitions.end()) {
      throw LinkError("the inputs do not export 'main'");
    }
    if (mainDefinition->second.section != SectionKind::Text) {
      throw LinkError("'main' is not in .text");
    }
  }

  // --- Relocations, and the PLT/GOT slots they need ---
  struct Patch {
    std::uint64_t writeOffset = 0;
    SectionKind writeSection = SectionKind::Text;
    std::uint32_t type = 0;
    std::string symbol;
    bool defined = false;
    bool localGot = false;
    std::uint32_t localGotIndex = 0;
    bool tlsPair = false;
    std::uint32_t tlsPairIndex = 0;
    bool tlsOffsetSlot = false;
    std::uint32_t tlsOffsetSlotIndex = 0;
    Definition definition;
    std::int64_t addend = 0;
  };
  std::vector<Patch> patches;
  std::vector<std::string> pltSymbols;
  std::vector<std::string> gotSymbols;
  std::unordered_map<std::string, int> pltIndex;
  std::unordered_map<std::string, int> gotIndex;

  const auto addPlt = [&](const std::string& name) {
    if (pltIndex.count(name) != 0) return;
    pltIndex.emplace(name, static_cast<int>(pltSymbols.size()));
    pltSymbols.push_back(name);
  };
  const auto addGot = [&](const std::string& name) {
    if (gotIndex.count(name) != 0) return;
    gotIndex.emplace(name, static_cast<int>(gotSymbols.size()));
    gotSymbols.push_back(name);
  };
  std::vector<Definition> localGotSymbols;
  const auto addLocalGot = [&](const Definition& definition) {
    localGotSymbols.push_back(definition);
    return static_cast<std::uint32_t>(localGotSymbols.size() - 1);
  };
  // A thread-local reference through `__tls_get_addr` -- the general-dynamic
  // model a `-fPIC` object uses -- reads a two-word `tls_index` from the GOT:
  // the module number, then the offset of the symbol inside that module's
  // block. An executable is one module (number 1, which the loader registers
  // before `main`), so both words are constants known here: the pair needs no
  // dynamic TLS relocation, only the `lea` that names it. The initial-exec
  // model instead reads one word holding the symbol's `TPOFF`, which is the
  // same constant local-exec folds into the instruction.
  std::vector<Definition> tlsPairs;
  std::unordered_map<std::string, std::uint32_t> tlsPairIndex;
  const auto addTlsPair = [&](const Definition& definition, const std::string& name) {
    const auto existing = tlsPairIndex.find(name);
    if (existing != tlsPairIndex.end()) return existing->second;
    tlsPairs.push_back(definition);
    const auto index = static_cast<std::uint32_t>(tlsPairs.size() - 1);
    tlsPairIndex.emplace(name, index);
    return index;
  };
  std::vector<Definition> tlsOffsetSlots;
  std::unordered_map<std::string, std::uint32_t> tlsOffsetSlotIndex;
  const auto addTlsOffsetSlot = [&](const Definition& definition, const std::string& name) {
    const auto existing = tlsOffsetSlotIndex.find(name);
    if (existing != tlsOffsetSlotIndex.end()) return existing->second;
    tlsOffsetSlots.push_back(definition);
    const auto index = static_cast<std::uint32_t>(tlsOffsetSlots.size() - 1);
    tlsOffsetSlotIndex.emplace(name, index);
    return index;
  };
  // `TLSLD` names the block itself rather than a symbol in it, so one shared
  // pair serves every such reference: module 1, offset 0.
  bool hasTlsLdPair = false;
  std::uint32_t tlsLdPairIndex = 0;
  const auto addTlsLdPair = [&]() {
    if (!hasTlsLdPair) {
      Definition block;
      block.section = SectionKind::Tdata;
      block.offset = 0;
      block.binding = kStbLocal;
      tlsPairs.push_back(block);
      tlsLdPairIndex = static_cast<std::uint32_t>(tlsPairs.size() - 1);
      hasTlsLdPair = true;
    }
    return tlsLdPairIndex;
  };
  const auto isGotPcRel = [](std::uint32_t type) {
    return type == kR_x86_64GotPcRel || type == kR_x86_64GotPcRelX ||
           type == kR_x86_64RexGotPcRelX;
  };
  // Every thread-local relocation, local-exec included: the executable can place
  // its own block statically, but the general and local dynamic models need
  // `__tls_get_addr` and a GOT slot this linker does not build.
  const auto isTlsRelocationType = [](std::uint32_t type) {
    return type >= kR_x86_64DtpMod64 && type <= kR_x86_64Tpoff32;
  };
  const auto isPcRelative = [](std::uint32_t type) {
    return type == kR_x86_64Pc32 || type == kR_x86_64Plt32 ||
           type == kR_x86_64GotPcRel || type == kR_x86_64GotPcRelX ||
           type == kR_x86_64RexGotPcRelX;
  };

  for (const ObjectFile& object : objects) {
    for (const Rela& rela : object.relas) {
      if (rela.symbol >= object.symbols.size()) {
        throw LinkError("relocation names an out-of-range symbol in '" +
                        object.name + "'");
      }
      const ObjectSymbol& symbol = object.symbols[rela.symbol];
      const std::string label =
          symbol.name.empty() ? "<section>" : symbol.name;
      const bool absolute64 = rela.type == kR_x86_64_64;
      const bool absolute32 =
          rela.type == kR_x86_64_32 || rela.type == kR_x86_64_32S;
      // A thread-local reference is checked in full where the patch is built:
      // only the local-exec model resolves, and the others get their own
      // message rather than this one.
      const bool tls = isTlsRelocationType(rela.type);
      // TLSDESC -- the `gnu2` dialect -- calls a resolver through a descriptor
      // whose two words the loader has to author, so it is refused by name
      // instead of guessed. Its numbers sit outside the TLS range, which is why
      // the refusal is not inside the branch that resolves the other models.
      if (rela.type == kR_x86_64GotPc32TlsDesc || rela.type == kR_x86_64TlsDesc ||
          rela.type == kR_x86_64TlsDescCall) {
        throw LinkError("object '" + object.name + "' uses the TLSDESC TLS dialect for '" + label +
                        "'; the own linker reads local-exec, general-dynamic and initial-exec "
                        "-- rebuild it with -mtls-dialect=gnu");
      }
      if (!isPcRelative(rela.type) && !absolute64 && !absolute32 && !tls) {
        throw LinkError("unsupported relocation type " +
                        std::to_string(rela.type) + " for '" + label + "'");
      }
      const bool wide = absolute64 || rela.type == kR_x86_64Tpoff64 ||
                        rela.type == kR_x86_64DtpMod64 || rela.type == kR_x86_64DtpOff64;
      const std::uint64_t width = wide ? 8 : 4;
      if (rela.offset > rela.sectionSize ||
          width > rela.sectionSize - rela.offset) {
        throw LinkError("relocation for '" + label +
                        "' lies outside its section");
      }
      Definition definition;
      bool isDefined = false;
      if (symbol.name.empty()) {
        if ((symbol.info & 0x0F) != kSttSection) {
          throw LinkError("relocation names an unnamed symbol in '" +
                          object.name + "'");
        }
        if (symbol.shndx >= object.sectionKinds.size()) {
          throw LinkError("relocation names an out-of-range section in '" +
                          object.name + "'");
        }
        const SectionKind kind = object.sectionKinds[symbol.shndx];
        if (kind == SectionKind::Ignored) {
          throw LinkError("relocation names an unsupported section in '" +
                          object.name + "'");
        }
        definition.section = kind;
        definition.offset = object.sectionOffsets[symbol.shndx];
        if (kind == SectionKind::Text) {
          definition.offset += object.textOffset;
        } else if (kind == SectionKind::Rodata) {
          definition.offset += object.rodataOffset;
        } else if (kind == SectionKind::Data) {
          definition.offset += object.dataOffset;
        } else if (kind == SectionKind::InitArray) {
          definition.offset += object.initArrayOffset;
        } else if (kind == SectionKind::FiniArray) {
          definition.offset += object.finiArrayOffset;
        } else if (kind == SectionKind::Tdata) {
          definition.offset += object.tdataOffset;
        } else if (kind == SectionKind::Tbss) {
          definition.offset += object.tbssOffset;
        } else {
          definition.offset += object.bssOffset;
        }
        definition.binding = kStbLocal;
        isDefined = true;
      } else {
        const auto local = object.definitions.find(symbol.name);
        if (local != object.definitions.end()) {
          definition = local->second;
          isDefined = true;
        } else {
          const auto global = definitions.find(symbol.name);
          if (global != definitions.end()) {
            definition = global->second;
            isDefined = true;
          }
        }
      }
      Patch patch;
      patch.writeOffset = rela.offset;
      patch.writeSection = rela.section;
      if (rela.section == SectionKind::Text) {
        patch.writeOffset += object.textOffset + rela.sectionOffset;
      } else if (rela.section == SectionKind::Rodata) {
        patch.writeOffset += object.rodataOffset + rela.sectionOffset;
      } else if (rela.section == SectionKind::InitArray) {
        patch.writeOffset += object.initArrayOffset + rela.sectionOffset;
      } else if (rela.section == SectionKind::FiniArray) {
        patch.writeOffset += object.finiArrayOffset + rela.sectionOffset;
      } else if (rela.section == SectionKind::Tdata) {
        patch.writeOffset += object.tdataOffset + rela.sectionOffset;
      } else if (rela.section == SectionKind::EhFrame) {
        patch.writeOffset += object.ehFrameOffset + rela.sectionOffset;
      } else {
        patch.writeOffset += object.dataOffset + rela.sectionOffset;
      }
      patch.type = rela.type;
      patch.symbol = label;
      patch.addend = rela.addend;
      if (isDefined) {
        if (isGotPcRel(rela.type)) {
          patch.localGot = true;
          patch.localGotIndex = addLocalGot(definition);
        } else {
          patch.defined = true;
          patch.definition = definition;
        }
      }
      if (isTlsRelocationType(rela.type)) {
        // A thread-local reference has four shapes. Local-exec (`TPOFF32/64`)
        // folds the offset from the thread pointer into the instruction.
        // General dynamic (`TLSGD`) and initial-exec (`GOTTPOFF`) read a word
        // from the GOT instead, which this linker fills with the same
        // constants. Local dynamic (`TLSLD` plus `DTPMOD/DTPOFF`) names the
        // block and then the symbol inside it.
        const bool threadLocal = isDefined && (definition.section == SectionKind::Tdata ||
                                               definition.section == SectionKind::Tbss);
        if (!threadLocal && rela.type != kR_x86_64TlsLd && rela.type != kR_x86_64DtpMod64) {
          throw LinkError("TLS relocation for '" + label + "' does not name a thread-local symbol");
        }
        if (rela.type == kR_x86_64TlsGd || rela.type == kR_x86_64TlsLd) {
          patch.tlsPair = true;
          patch.tlsPairIndex =
              rela.type == kR_x86_64TlsLd ? addTlsLdPair() : addTlsPair(definition, label);
          patch.defined = false;
        } else if (rela.type == kR_x86_64GotTpOff) {
          patch.tlsOffsetSlot = true;
          patch.tlsOffsetSlotIndex = addTlsOffsetSlot(definition, label);
          patch.defined = false;
        }
      }
      patches.push_back(std::move(patch));
    }
  }

  // --- Locate the libraries ---
  std::vector<std::string> searchPaths = options.libraryPaths;
  appendPathList(searchPaths, std::getenv("LIBRARY_PATH"));
  appendPathList(searchPaths, std::getenv("LD_LIBRARY_PATH"));
  searchPaths.push_back("/lib/x86_64-linux-gnu");
  searchPaths.push_back("/usr/lib/x86_64-linux-gnu");
  searchPaths.push_back("/lib64");
  searchPaths.push_back("/usr/lib64");
  searchPaths.push_back("/lib");
  searchPaths.push_back("/usr/lib");
  searchPaths.push_back("/usr/local/lib");

  const std::string libcPath = findLibraryFile("libc.so.6", searchPaths);
  if (libcPath.empty()) {
    throw LinkError("cannot find libc.so.6; pass -L <directory>");
  }
  const SharedLibrary libc = loadSharedLibrary(libcPath);

  std::vector<SharedLibrary> extras;
  for (const std::string& name : options.libraries) {
    if (!isSafeLibraryName(name)) {
      throw LinkError("invalid library name '" + name + "'");
    }
    const std::string fileName = "lib" + name + ".so";
    std::string path = findLibraryFile(fileName, searchPaths);
    if (path.empty()) path = findVersionedLibrary(fileName, searchPaths);
    if (path.empty()) {
      throw LinkError("cannot find " + fileName + "; pass -L <directory>");
    }
    extras.push_back(loadSharedLibrary(path));
  }

  bool libmLoaded = false;
  SharedLibrary libm;

  // The closure of libraries the image will load: `libstdc++` exports
  // `__gxx_personality_v0` and lists `libgcc_s` in its own DT_NEEDED, so a
  // `-lstdc++` program's `_Unwind_*` and `__cxa_*` names have to be findable
  // without naming a second library that the loader would not need anyway.
  // Only the lookup uses the closure; DT_NEEDED records the direct request.
  std::vector<SharedLibrary> closure;
  std::unordered_set<std::string> closureNames;
  std::vector<std::string> pending;
  const auto drainClosure = [&]() {
    while (!pending.empty()) {
      const std::string name = pending.back();
      pending.pop_back();
      if (!closureNames.insert(name).second) continue;
      const std::string path = findLibraryFile(name, searchPaths);
      if (path.empty()) continue;  // not a lookup source; the loader reports it
      SharedLibrary dependency;
      try {
        dependency = loadSharedLibrary(path);
      } catch (const LinkError&) {
        continue;
      }
      for (const std::string& next : dependency.needed) pending.push_back(next);
      closure.push_back(std::move(dependency));
    }
  };
  for (const std::string& name : libc.needed) pending.push_back(name);
  for (const SharedLibrary& extra : extras) {
    for (const std::string& name : extra.needed) pending.push_back(name);
  }
  drainClosure();
  const auto ensureLibm = [&]() {
    if (libmLoaded) return;
    libmLoaded = true;
    const std::string path = findLibraryFile("libm.so.6", searchPaths);
    if (path.empty()) return;
    libm = loadSharedLibrary(path);
    for (const std::string& name : libm.needed) pending.push_back(name);
    drainClosure();
  };
  const auto librarySymbol = [&](const std::string& name) -> const LibrarySymbol* {
    const auto own = libc.symbols.find(name);
    if (own != libc.symbols.end()) return &own->second;
    for (const SharedLibrary& extra : extras) {
      const auto hit = extra.symbols.find(name);
      if (hit != extra.symbols.end()) return &hit->second;
    }
    ensureLibm();
    const auto hit = libm.symbols.find(name);
    if (hit != libm.symbols.end()) return &hit->second;
    for (const SharedLibrary& dependency : closure) {
      const auto shared = dependency.symbols.find(name);
      if (shared != dependency.symbols.end()) return &shared->second;
    }
    return nullptr;
  };

  // --- Resolve every relocation that names an undefined symbol ---
  //
  // A function takes a PLT entry whatever form the reference has: in a
  // non-PIE image the function's address *is* its stub, which is what `ld`
  // does for an absolute or PC-relative reference too. A data symbol
  // (`stdout`, `environ`, `optind`) cannot work that way -- the instruction
  // reads the variable itself -- so the executable gets its own copy in
  // `.bss` and the loader fills it before the entry point with an
  // `R_X86_64_COPY` relocation. Defining the symbol here is what lets libc's
  // own references resolve to that one copy.
  struct CopySymbol {
    std::string name;
    std::uint64_t size = 0;
    std::uint64_t offset = 0;  // within .bss
  };
  std::vector<CopySymbol> copySymbols;
  std::unordered_map<std::string, std::size_t> copyIndex;
  for (const Patch& patch : patches) {
    if (patch.defined || patch.localGot) continue;
    // A thread-local reference was resolved to its GOT pair or slot while the
    // relocation was read, so it is not an undefined symbol at all: the pair
    // holds the module number and the offset, never an import.
    if (patch.tlsPair || patch.tlsOffsetSlot) continue;
    if (patch.type == kR_x86_64Plt32) {
      addPlt(patch.symbol);
      continue;
    }
    if (isGotPcRel(patch.type)) {
      addGot(patch.symbol);
      continue;
    }
    const LibrarySymbol* symbol = librarySymbol(patch.symbol);
    if (symbol == nullptr) {
      throw LinkError("undefined symbol '" + patch.symbol + "'");
    }
    if (symbol->type != kSttObject) {
      addPlt(patch.symbol);
      continue;
    }
    // A shared library cannot define a copy of the data it imports: the copy is
    // what an executable does to give libc's own references one address, and a
    // library has no business owning a variable another object defines. The
    // reference has to read the address out of the GOT instead, which is the
    // shape a `-fPIC` object emits.
    if (options.shared) {
      throw LinkError("'" + patch.symbol +
                      "' is a data symbol; a shared library cannot copy it -- reference it "
                      "through the GOT (-fPIC)");
    }
    if (copyIndex.count(patch.symbol) != 0) continue;
    copyIndex.emplace(patch.symbol, copySymbols.size());
    CopySymbol copy;
    copy.name = patch.symbol;
    copy.size = symbol->size;
    copySymbols.push_back(std::move(copy));
  }

  // The copies live past the objects' own `.bss`, so reserving them never
  // shifts a symbol an object defined.
  const std::uint64_t copyBase = alignUp(bssSize, 16);
  std::uint64_t copyBytes = 0;
  for (CopySymbol& copy : copySymbols) {
    copyBytes = alignUp(copyBytes, 16);
    copy.offset = copyBase + copyBytes;
    copyBytes += std::max<std::uint64_t>(copy.size, 1);
  }
  if (!copySymbols.empty()) bssSize = copyBase + alignUp(copyBytes, 8);

  // `_start` calls libc's entry point, which the program itself never names.
  // It is added here, after the program's own references, so the PLT order --
  // and with it the image bytes -- depends only on the object. A shared library
  // has no `_start` and therefore no reason to import it.
  if (!options.shared) addPlt("__libc_start_main");

  // --- Dynamic symbols (PLT order, then GOT-only order, then copies) ---
  std::vector<std::string> dynSymbols = pltSymbols;
  std::unordered_map<std::string, std::uint32_t> dynIndex;
  for (std::size_t i = 0; i < dynSymbols.size(); ++i) {
    dynIndex.emplace(dynSymbols[i], static_cast<std::uint32_t>(i + 1));
  }
  for (const std::string& name : gotSymbols) {
    if (dynIndex.count(name) != 0) continue;
    dynIndex.emplace(name, static_cast<std::uint32_t>(dynSymbols.size() + 1));
    dynSymbols.push_back(name);
  }
  for (const CopySymbol& copy : copySymbols) {
    if (dynIndex.count(copy.name) != 0) continue;
    dynIndex.emplace(copy.name, static_cast<std::uint32_t>(dynSymbols.size() + 1));
    dynSymbols.push_back(copy.name);
  }

  // --- The library's own surface ---
  //
  // A shared library is only useful through the names it defines, so each one
  // the caller asked for becomes a *defined* entry in `.dynsym`: the consumer's
  // relocation and `dlsym` both find it there, through `.hash`. They come after
  // the imports so every PLT/GOT index above stays where it was.
  struct ExportSymbol {
    std::string name;
    Definition definition;
    std::uint8_t type = kSttFunc;
    std::uint64_t size = 0;
  };
  std::vector<ExportSymbol> exportSymbols;
  std::unordered_map<std::string, std::size_t> exportIndex;
  for (const std::string& name : options.exports) {
    const auto found = definitions.find(name);
    if (found == definitions.end()) {
      throw LinkError("the inputs do not define exported symbol '" + name + "'");
    }
    if (found->second.section == SectionKind::Tdata || found->second.section == SectionKind::Tbss) {
      throw LinkError("exported symbol '" + name +
                      "' is thread-local, which a shared library cannot export");
    }
    if (dynIndex.count(name) != 0) {
      // The same name both imported and exported is a re-export this writer
      // does not implement; naming it beats silently publishing the import.
      throw LinkError("exported symbol '" + name +
                      "' is also imported, which this linker does not support");
    }
    ExportSymbol entry;
    entry.name = name;
    entry.definition = found->second;
    entry.type = found->second.type == kSttObject ? kSttObject : kSttFunc;
    entry.size = found->second.size;
    exportIndex.emplace(name, exportSymbols.size());
    exportSymbols.push_back(std::move(entry));
    dynIndex.emplace(name, static_cast<std::uint32_t>(dynSymbols.size() + 1));
    dynSymbols.push_back(name);
  }

  // --- Validate every dynamic symbol and decide whether libm is needed ---
  bool needLibm = false;
  for (const std::string& name : dynSymbols) {
    // An export is defined by this image, so no library has to provide it.
    if (exportIndex.count(name) != 0) continue;
    if (libc.exports.count(name) != 0) continue;
    ensureLibm();
    if (libm.exports.count(name) != 0) {
      needLibm = true;
      continue;
    }
    bool found = false;
    for (const SharedLibrary& extra : extras) {
      if (extra.exports.count(name) != 0) {
        found = true;
        break;
      }
    }
    for (const SharedLibrary& dependency : closure) {
      if (found) break;
      if (dependency.exports.count(name) != 0) found = true;
    }
    if (!found) {
      throw LinkError("undefined symbol '" + name +
                      "' (not in libc, libm or a --link-lib library)");
    }
  }

  std::vector<std::string> needed;
  needed.push_back(libc.soname.empty() ? "libc.so.6" : libc.soname);
  if (needLibm) {
    needed.push_back(libm.soname.empty() ? "libm.so.6" : libm.soname);
  }
  for (const SharedLibrary& extra : extras) {
    needed.push_back(extra.soname.empty() ? extra.fileName : extra.soname);
  }

  // --- Sizes ---
  StringTable dynstr;
  for (const std::string& name : dynSymbols) dynstr.add(name);
  std::vector<std::uint32_t> neededOffsets;
  for (const std::string& name : needed) neededOffsets.push_back(dynstr.add(name));
  // The name a consumer records in its own `DT_NEEDED`, and what `ldd` reports.
  const std::uint32_t sonameOffset =
      options.shared && !options.soname.empty() ? dynstr.add(options.soname) : 0;

  // A shared library has no `PT_INTERP` (the program that loads it does) and no
  // `_start` (the loader calls nothing: a consumer calls the exports).
  const std::uint64_t interpSize = options.shared ? 0 : std::strlen(kInterpreter) + 1;
  const std::uint64_t startSize = options.shared ? 0 : kStartSize;
  const std::uint64_t dynstrSize = dynstr.data.size();
  const std::uint64_t dynsymSize = (1 + dynSymbols.size()) * kSymSize;
  const std::uint64_t chainCount = 1 + dynSymbols.size();
  const std::uint64_t bucketCount = std::max<std::uint64_t>(1, chainCount);
  const std::uint64_t hashSize = 8 + 4 * bucketCount + 4 * chainCount;
  // A position-independent image cannot write a final address into a file: the
  // base is the kernel's choice. Every absolute word the image itself stores --
  // the `_DYNAMIC` pointer in GOT slot 0, each local GOT slot, and each
  // 64-bit relocation -- becomes an `R_X86_64_RELATIVE` whose addend is the
  // value already in the field, so the layout stays identical and only the
  // loader's arithmetic differs.
  std::uint64_t relativeCount = 0;
  if (positionIndependent) {
    relativeCount = 1 + localGotSymbols.size();
    for (const Patch& patch : patches) {
      if (patch.type == kR_x86_64_64) ++relativeCount;
    }
  }
  const std::uint64_t relaPltSize = pltSymbols.size() * kRelaSize;
  const std::uint64_t relaDynSize =
      (gotSymbols.size() + copySymbols.size() + relativeCount) * kRelaSize;
  const std::uint64_t pltSize = 16 * (1 + pltSymbols.size());
  // The GOT is three header words, one PLT slot per imported function, one
  // GLOB_DAT slot per imported datum, one address per local symbol, and then the
  // thread-local words: two per `__tls_get_addr` pair and one per initial-exec
  // offset. Every entry is 8 bytes and the table starts 8-aligned, so a pair
  // never straddles an alignment boundary.
  const std::uint64_t tlsGotWords = 2 * tlsPairs.size() + tlsOffsetSlots.size();
  const std::uint64_t gotSize =
      8 * (3 + pltSymbols.size() + gotSymbols.size() + localGotSymbols.size() + tlsGotWords);
  const std::uint64_t dynamicEntries = needed.size() + 12 + (relaDynSize == 0 ? 0 : 3) +
                                       (initArraySize == 0 ? 0 : 2) + (finiArraySize == 0 ? 0 : 2) +
                                       (positionIndependent ? 1 : 0) + (sonameOffset != 0 ? 1 : 0);
  const std::uint64_t dynamicSize = (dynamicEntries + 1) * kDynSize;
  const bool hasRodata = rodataSize != 0;
  const bool hasData = dataSize != 0;
  const bool hasBss = bssSize != 0;
  const bool hasInitArray = initArraySize != 0;
  const bool hasFiniArray = finiArraySize != 0;
  const bool hasTls = tlsMemSize != 0;
  const bool hasTdata = tdataSize != 0;
  const bool hasTbss = tbssSize != 0;
  const bool hasEhFrame = ehFrameSize != 0;
  // `.eh_frame_hdr` is what lets the loader's unwinder find an FDE without
  // anything registering the frame at run time, so it exists exactly when there
  // is a `.eh_frame` to index. Its size depends only on the FDE count, which the
  // record structure already gives; the encoded addresses are patched later.
  const std::size_t fdeCount =
      hasEhFrame ? readEhFrame(mergeEhFrame(objects, ehFrameSize), 0).size() : 0;
  const std::uint64_t ehFrameHdrSize = hasEhFrame ? 12 + 8 * fdeCount : 0;
  const bool hasRoSection = hasRodata || hasEhFrame;
  const std::uint64_t phnum = 6 + (options.shared ? 0 : 1) + (hasRoSection ? 1 : 0) +
                              (hasTls ? 1 : 0) + (hasEhFrame ? 1 : 0);

  // --- Layout. `vaddr(offset) == imageBase + offset` for every allocated
  // block, because each segment starts page-aligned with p_offset == p_vaddr -
  // imageBase. ---
  std::uint64_t offset = kEhdrSize + phnum * kPhdrSize;
  const std::uint64_t interpOff = offset;
  offset += interpSize;
  const std::uint64_t dynstrOff = offset;
  offset += dynstrSize;
  offset = alignUp(offset, 8);
  const std::uint64_t dynsymOff = offset;
  offset += dynsymSize;
  offset = alignUp(offset, 8);
  const std::uint64_t hashOff = offset;
  offset += hashSize;
  offset = alignUp(offset, 8);
  const std::uint64_t relaPltOff = offset;
  offset += relaPltSize;
  offset = alignUp(offset, 8);
  const std::uint64_t relaDynOff = offset;
  offset += relaDynSize;
  const std::uint64_t readOnlyEnd = offset;

  const std::uint64_t rxStart = alignUp(readOnlyEnd, kPageSize);
  const std::uint64_t textOff = rxStart;
  offset = textOff + textSize;
  offset = alignUp(offset, 16);
  const std::uint64_t pltOff = offset;
  offset += pltSize;
  const std::uint64_t startOff = offset;
  offset += startSize;
  const std::uint64_t rxEnd = offset;

  const std::uint64_t roStart = alignUp(rxEnd, kPageSize);
  const std::uint64_t rodataOff = roStart;
  std::uint64_t ehFrameOff = 0;
  std::uint64_t ehFrameHdrOff = 0;
  offset = roStart + rodataSize;
  if (hasEhFrame) {
    offset = alignUp(offset, 8);
    ehFrameOff = offset;
    offset = ehFrameOff + ehFrameSize;
    offset = alignUp(offset, 4);
    ehFrameHdrOff = offset;
    offset = ehFrameHdrOff + ehFrameHdrSize;
  }
  const std::uint64_t roEnd = offset;

  const std::uint64_t rwStart = alignUp(offset, kPageSize);
  const std::uint64_t gotOff = rwStart;
  offset = gotOff + gotSize;
  offset = alignUp(offset, 8);
  const std::uint64_t dynamicOff = offset;
  offset += dynamicSize;
  std::uint64_t dataOff = offset;
  if (hasData) {
    offset = alignUp(offset, 16);
    dataOff = offset;
    offset += dataSize;
  }
  std::uint64_t initArrayOff = 0;
  if (hasInitArray) {
    offset = alignUp(offset, 8);
    initArrayOff = offset;
    offset += initArraySize;
  }
  std::uint64_t finiArrayOff = 0;
  if (hasFiniArray) {
    offset = alignUp(offset, 8);
    finiArrayOff = offset;
    offset += finiArraySize;
  }
  // `.tdata` is the thread-local block's initialised half and lives in the file;
  // `.tbss` follows it as a hole the loader never maps, so the block's offsets
  // stay contiguous for `TPOFF`.
  std::uint64_t tdataOff = 0;
  std::uint64_t tbssOff = 0;
  if (hasTls) {
    offset = alignUp(offset, tlsAlign);
    tdataOff = offset;
    offset += tdataSize;
    tbssOff = tdataOff + tbssStart;
    offset = tbssOff + tbssSize;
  }
  std::uint64_t bssOff = offset;
  if (hasBss) {
    offset = alignUp(offset, 16);
    bssOff = offset;
  }
  const std::uint64_t rwEnd = offset;  // `.bss` occupies no file bytes
  const std::uint64_t rwMemSize = (rwEnd - rwStart) + bssSize;

  // --- Section table ---
  struct SectionSpec {
    std::string name;
    std::uint32_t nameOffset = 0;
    std::uint32_t type = kShtNull;
    std::uint64_t flags = 0;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    std::uint32_t link = 0;
    std::uint32_t info = 0;
    std::uint64_t addralign = 1;
    std::uint64_t entsize = 0;
  };
  std::vector<SectionSpec> sections(1);  // index 0: the null section
  const auto addSection = [&](const std::string& name, std::uint32_t type,
                              std::uint64_t flags, std::uint64_t sectionOffset,
                              std::uint64_t size, std::uint64_t alignment,
                              std::uint64_t entsize) {
    SectionSpec spec;
    spec.name = name;
    spec.type = type;
    spec.flags = flags;
    spec.offset = sectionOffset;
    spec.size = size;
    spec.addralign = alignment;
    spec.entsize = entsize;
    sections.push_back(std::move(spec));
    return static_cast<std::uint32_t>(sections.size() - 1);
  };

  if (!options.shared) {
    addSection(".interp", kShtProgbits, kShfAlloc, interpOff, interpSize, 1, 0);
  }
  const std::uint32_t dynstrSection =
      addSection(".dynstr", kShtStrtab, kShfAlloc, dynstrOff, dynstrSize, 1, 0);
  const std::uint32_t dynsymSection =
      addSection(".dynsym", kShtDynsym, kShfAlloc, dynsymOff, dynsymSize, 8, kSymSize);
  const std::uint32_t hashSection =
      addSection(".hash", kShtHash, kShfAlloc, hashOff, hashSize, 8, 4);
  const std::uint32_t relaPltSection =
      addSection(".rela.plt", kShtRela, kShfAlloc, relaPltOff, relaPltSize, 8, kRelaSize);
  std::uint32_t relaDynSection = 0;
  if (relaDynSize != 0) {
    relaDynSection =
        addSection(".rela.dyn", kShtRela, kShfAlloc, relaDynOff, relaDynSize, 8, kRelaSize);
  }
  const std::uint32_t textSection =
      addSection(".text", kShtProgbits, kShfAlloc | kShfExecInstr, textOff, textSize, 16, 0);
  addSection(".plt", kShtProgbits, kShfAlloc | kShfExecInstr, pltOff, pltSize, 16, 16);
  if (!options.shared) {
    addSection(".text.start", kShtProgbits, kShfAlloc | kShfExecInstr, startOff, startSize, 16, 0);
  }
  std::uint32_t rodataSection = 0;
  if (hasRodata) {
    rodataSection = addSection(".rodata", kShtProgbits, kShfAlloc, rodataOff, rodataSize, 8, 0);
  }
  std::uint32_t dataSection = 0;
  if (hasData) {
    dataSection =
        addSection(".data", kShtProgbits, kShfAlloc | kShfWrite, dataOff, dataSize, 16, 0);
  }
  std::uint32_t initArraySection = 0;
  if (hasInitArray) {
    initArraySection = addSection(".init_array", kShtInitArray, kShfAlloc | kShfWrite, initArrayOff,
                                  initArraySize, 8, 8);
  }
  std::uint32_t finiArraySection = 0;
  if (hasFiniArray) {
    finiArraySection = addSection(".fini_array", kShtFiniArray, kShfAlloc | kShfWrite, finiArrayOff,
                                  finiArraySize, 8, 8);
  }
  std::uint32_t bssSection = 0;
  if (hasBss) {
    bssSection = addSection(".bss", kShtNobits, kShfAlloc | kShfWrite, bssOff, bssSize, 16, 0);
  }
  if (hasTdata) {
    addSection(".tdata", kShtProgbits, kShfAlloc | kShfWrite | kShfTls, tdataOff, tdataSize,
               tlsTdataAlign, 0);
  }
  if (hasTbss) {
    addSection(".tbss", kShtNobits, kShfAlloc | kShfWrite | kShfTls, tbssOff, tbssSize,
               tlsTbssAlign, 0);
  }
  if (hasEhFrame) {
    addSection(".eh_frame", kShtProgbits, kShfAlloc, ehFrameOff, ehFrameSize, 8, 0);
    addSection(".eh_frame_hdr", kShtProgbits, kShfAlloc, ehFrameHdrOff, ehFrameHdrSize, 4, 0);
  }
  const std::uint32_t gotSection =
      addSection(".got.plt", kShtProgbits, kShfAlloc | kShfWrite, gotOff, gotSize, 8, 8);
  const std::uint32_t dynamicSection = addSection(
      ".dynamic", kShtDynamic, kShfAlloc | kShfWrite, dynamicOff, dynamicSize, 8, kDynSize);
  const std::uint64_t shstrOff = rwEnd;
  const std::uint32_t shstrSection =
      addSection(".shstrtab", kShtStrtab, 0, shstrOff, 0, 1, 0);

  StringTable shstr;
  for (SectionSpec& spec : sections) {
    spec.nameOffset = spec.name.empty() ? 0 : shstr.add(spec.name);
  }
  sections[shstrSection].size = shstr.data.size();
  const std::uint64_t shoff = alignUp(shstrOff + shstr.data.size(), 8);
  const std::uint64_t fileSize = shoff + sections.size() * kShdrSize;

  // --- Section links ---
  sections[dynsymSection].link = dynstrSection;
  sections[dynsymSection].info = 1;  // the first non-local symbol
  sections[hashSection].link = dynsymSection;
  sections[relaPltSection].link = dynsymSection;
  sections[relaPltSection].info = gotSection;
  if (relaDynSection != 0) sections[relaDynSection].link = dynsymSection;
  if (initArraySection != 0) sections[initArraySection].link = dynsymSection;
  if (finiArraySection != 0) sections[finiArraySection].link = dynsymSection;
  sections[dynamicSection].link = dynstrSection;

  // --- Emit ---
  std::vector<std::uint8_t> out(fileSize, 0);

  // ELF header.
  put8(out, 0, 0x7F);
  put8(out, 1, 'E');
  put8(out, 2, 'L');
  put8(out, 3, 'F');
  put8(out, 4, kElfClass64);
  put8(out, 5, kElfDataLsb);
  put8(out, 6, kEvCurrent);
  put8(out, 7, 0);
  // `ET_DYN` with a base of 0 is what makes the image position independent: the
  // loader picks where it lands and `DF_1_PIE` says the entry point is an
  // offset, not an address. A shared library is `ET_DYN` for the same reason and
  // has no entry point at all -- the loader never calls it.
  put16(out, 16, positionIndependent ? kEtDyn : kEtExec);
  put16(out, 18, kEmX86_64);
  put32(out, 20, kEvCurrent);
  put64(out, 24, options.shared ? 0 : imageBase + startOff);  // e_entry
  put64(out, 32, kEhdrSize);                // e_phoff
  put64(out, 40, shoff);                    // e_shoff
  put32(out, 48, 0);                        // e_flags
  put16(out, 52, static_cast<std::uint16_t>(kEhdrSize));
  put16(out, 54, static_cast<std::uint16_t>(kPhdrSize));
  put16(out, 56, static_cast<std::uint16_t>(phnum));
  put16(out, 58, static_cast<std::uint16_t>(kShdrSize));
  put16(out, 60, static_cast<std::uint16_t>(sections.size()));
  put16(out, 62, static_cast<std::uint16_t>(shstrSection));

  // Program headers.
  std::uint64_t ph = kEhdrSize;
  const auto phdr = [&](std::uint32_t type, std::uint32_t flags,
                        std::uint64_t fileOffset, std::uint64_t vaddr,
                        std::uint64_t filesz, std::uint64_t memsz,
                        std::uint64_t alignment) {
    put32(out, ph, type);
    put32(out, ph + 4, flags);
    put64(out, ph + 8, fileOffset);
    put64(out, ph + 16, vaddr);
    put64(out, ph + 24, vaddr);
    put64(out, ph + 32, filesz);
    put64(out, ph + 40, memsz);
    put64(out, ph + 48, alignment);
    ph += kPhdrSize;
  };
  phdr(kPtPhdr, kPfR, kEhdrSize, imageBase + kEhdrSize, phnum * kPhdrSize, phnum * kPhdrSize, 8);
  if (!options.shared) {
    phdr(kPtInterp, kPfR, interpOff, imageBase + interpOff, interpSize, interpSize, 1);
  }
  phdr(kPtLoad, kPfR, 0, imageBase, readOnlyEnd, readOnlyEnd, kPageSize);
  phdr(kPtLoad, kPfR | kPfX, rxStart, imageBase + rxStart, rxEnd - rxStart, rxEnd - rxStart,
       kPageSize);
  if (hasRoSection) {
    phdr(kPtLoad, kPfR, roStart, imageBase + roStart, roEnd - roStart, roEnd - roStart, kPageSize);
  }
  if (hasEhFrame) {
    // The table names where each FDE starts, so the unwinder finds one without
    // anything registering the frame: glibc asks this segment before falling
    // back to a run-time registration this image never performs.
    phdr(kPtGnuEhFrame, kPfR, ehFrameHdrOff, imageBase + ehFrameHdrOff, ehFrameHdrSize,
         ehFrameHdrSize, 8);
  }
  phdr(kPtLoad, kPfR | kPfW, rwStart, imageBase + rwStart, rwEnd - rwStart, rwMemSize, kPageSize);
  phdr(kPtDynamic, kPfR | kPfW, dynamicOff, imageBase + dynamicOff, dynamicSize, dynamicSize, 8);
  if (hasTls) {
    // The loader copies `p_filesz` bytes out of the mapped `.tdata` and zeroes
    // the rest of the block, then places it relative to the thread pointer:
    // `TPOFF` is measured from the end of the block rounded to `p_align`.
    phdr(kPtTls, kPfR, tdataOff, imageBase + tdataOff, tdataSize, tlsMemSize, tlsAlign);
  }
  phdr(kPtGnuStack, kPfR | kPfW, 0, 0, 0, 0, 0x10);

  // .interp
  if (!options.shared) std::memcpy(out.data() + interpOff, kInterpreter, interpSize - 1);

  // .dynstr
  std::memcpy(out.data() + dynstrOff, dynstr.data.data(), dynstr.data.size());

  // Where each kind of loaded block begins in the file. Every allocated block's
  // address is `imageBase + file offset`, because each segment starts
  // page-aligned with `p_offset == p_vaddr - imageBase`.
  const auto sectionBase = [&](SectionKind kind) -> std::uint64_t {
    switch (kind) {
      case SectionKind::Text:
        return textOff;
      case SectionKind::Rodata:
        return rodataOff;
      case SectionKind::Data:
        return dataOff;
      case SectionKind::Bss:
        return bssOff;
      case SectionKind::InitArray:
        return initArrayOff;
      case SectionKind::FiniArray:
        return finiArrayOff;
      case SectionKind::Tdata:
        return tdataOff;
      case SectionKind::Tbss:
        return tbssOff;
      case SectionKind::EhFrame:
        return ehFrameOff;
      default:
        return 0;
    }
  };

  // .dynsym. A symbol with a copy relocation is defined here, in `.bss`: that
  // is what makes libc's own reference resolve to the executable's copy. An
  // exported name is defined in the section its object put it in, at the offset
  // the layout gave it, which is the address a consumer and `dlsym` receive.
  const auto exportSection = [&](SectionKind kind) -> std::uint16_t {
    switch (kind) {
      case SectionKind::Text:
        return static_cast<std::uint16_t>(textSection);
      case SectionKind::Rodata:
        return static_cast<std::uint16_t>(rodataSection);
      case SectionKind::Data:
        return static_cast<std::uint16_t>(dataSection);
      case SectionKind::Bss:
        return static_cast<std::uint16_t>(bssSection);
      case SectionKind::InitArray:
        return static_cast<std::uint16_t>(initArraySection);
      case SectionKind::FiniArray:
        return static_cast<std::uint16_t>(finiArraySection);
      default:
        return kShnUndef;
    }
  };
  std::uint64_t sym = dynsymOff + kSymSize;
  for (const std::string& name : dynSymbols) {
    put32(out, sym, dynstr.offsets.at(name));
    const auto copy = copyIndex.find(name);
    const auto exported = exportIndex.find(name);
    if (copy != copyIndex.end()) {
      const CopySymbol& entry = copySymbols[copy->second];
      put8(out, sym + 4, static_cast<std::uint8_t>((kStbGlobal << 4) | kSttObject));
      put8(out, sym + 5, 0);
      put16(out, sym + 6, static_cast<std::uint16_t>(bssSection));
      put64(out, sym + 8, imageBase + bssOff + entry.offset);
      put64(out, sym + 16, entry.size);
    } else if (exported != exportIndex.end()) {
      const ExportSymbol& entry = exportSymbols[exported->second];
      put8(out, sym + 4, static_cast<std::uint8_t>((kStbGlobal << 4) | entry.type));
      put8(out, sym + 5, 0);
      put16(out, sym + 6, exportSection(entry.definition.section));
      put64(out, sym + 8,
            imageBase + sectionBase(entry.definition.section) + entry.definition.offset);
      put64(out, sym + 16, entry.size);
    } else {
      put8(out, sym + 4, static_cast<std::uint8_t>((kStbGlobal << 4) | kSttNotype));
      put8(out, sym + 5, 0);
      put16(out, sym + 6, kShnUndef);
      put64(out, sym + 8, 0);
      put64(out, sym + 16, 0);
    }
    sym += kSymSize;
  }

  // .hash. The loader looks a name up here, so an executable indexes every
  // entry (its own undefined names included, which is harmless) while a shared
  // library indexes only what it defines: a consumer asking for a name this
  // image imports must not be handed the import.
  std::vector<std::uint32_t> buckets(bucketCount, 0);
  std::vector<std::uint32_t> chain(chainCount, 0);
  for (std::uint32_t i = 1; i <= static_cast<std::uint32_t>(dynSymbols.size()); ++i) {
    if (options.shared && exportIndex.count(dynSymbols[i - 1]) == 0) continue;
    const std::uint32_t bucket =
        elfHash(dynSymbols[i - 1]) % static_cast<std::uint32_t>(bucketCount);
    chain[i] = buckets[bucket];
    buckets[bucket] = i;
  }
  put32(out, hashOff, static_cast<std::uint32_t>(bucketCount));
  put32(out, hashOff + 4, static_cast<std::uint32_t>(chainCount));
  const std::uint64_t bucketsOff = hashOff + 8;
  const std::uint64_t chainOff = bucketsOff + 4 * bucketCount;
  for (std::uint64_t i = 0; i < bucketCount; ++i) {
    put32(out, bucketsOff + 4 * i, buckets[i]);
  }
  for (std::uint64_t i = 0; i < chainCount; ++i) {
    put32(out, chainOff + 4 * i, chain[i]);
  }

  // .rela.plt and .rela.dyn
  std::uint64_t relaOff = relaPltOff;
  for (std::size_t i = 0; i < pltSymbols.size(); ++i) {
    put64(out, relaOff, imageBase + gotOff + 8 * (3 + i));
    put64(out, relaOff + 8,
          (static_cast<std::uint64_t>(dynIndex.at(pltSymbols[i])) << 32) |
              kR_x86_64JumpSlot);
    put64(out, relaOff + 16, 0);
    relaOff += kRelaSize;
  }
  relaOff = relaDynOff;
  for (std::size_t i = 0; i < gotSymbols.size(); ++i) {
    put64(out, relaOff, imageBase + gotOff + 8 * (3 + pltSymbols.size() + i));
    put64(out, relaOff + 8,
          (static_cast<std::uint64_t>(dynIndex.at(gotSymbols[i])) << 32) |
              kR_x86_64GlobDat);
    put64(out, relaOff + 16, 0);
    relaOff += kRelaSize;
  }
  for (const CopySymbol& copy : copySymbols) {
    put64(out, relaOff, imageBase + bssOff + copy.offset);
    put64(out, relaOff + 8,
          (static_cast<std::uint64_t>(dynIndex.at(copy.name)) << 32) | kR_x86_64Copy);
    put64(out, relaOff + 16, 0);
    relaOff += kRelaSize;
  }

  // .text, .rodata and .data must be copied before the patches are applied:
  // a relocation in .data (a pointer table) would otherwise be overwritten by
  // the copy that follows.
  for (const ObjectFile& object : objects) {
    if (!object.text.empty()) {
      std::memcpy(out.data() + textOff + object.textOffset, object.text.data(),
                  object.text.size());
    }
    if (hasRodata && !object.rodata.empty()) {
      std::memcpy(out.data() + rodataOff + object.rodataOffset,
                  object.rodata.data(), object.rodata.size());
    }
    if (hasData && !object.data.empty()) {
      std::memcpy(out.data() + dataOff + object.dataOffset, object.data.data(),
                  object.data.size());
    }
    if (hasInitArray && !object.initArray.empty()) {
      std::memcpy(out.data() + initArrayOff + object.initArrayOffset, object.initArray.data(),
                  object.initArray.size());
    }
    if (hasFiniArray && !object.finiArray.empty()) {
      std::memcpy(out.data() + finiArrayOff + object.finiArrayOffset, object.finiArray.data(),
                  object.finiArray.size());
    }
    if (hasTdata && !object.tdata.empty()) {
      std::memcpy(out.data() + tdataOff + object.tdataOffset, object.tdata.data(),
                  object.tdata.size());
    }
    if (hasEhFrame && !object.ehFrame.empty()) {
      std::memcpy(out.data() + ehFrameOff + object.ehFrameOffset, object.ehFrame.data(),
                  object.ehFrame.size());
    }
  }
  const std::uint64_t tlsGotStart =
      gotOff + 8 * (3 + pltSymbols.size() + gotSymbols.size() + localGotSymbols.size());
  // Every absolute word this loop stores, plus GOT slot 0 and the local GOT
  // slots, is an `R_X86_64_RELATIVE` in a position-independent image. The value
  // written is already relative to the image's base (that base is 0), so the
  // entry only records where the loader has to add its own.
  std::vector<std::pair<std::uint64_t, std::uint64_t>> relativeWrites;
  const auto recordRelative = [&](std::uint64_t at, std::uint64_t value) {
    if (positionIndependent) relativeWrites.emplace_back(at, value);
  };
  for (const Patch& patch : patches) {
    const std::uint64_t base = sectionBase(patch.writeSection);
    const std::uint64_t place = imageBase + base + patch.writeOffset;
    std::uint64_t target = 0;
    if (patch.tlsPair) {
      target = imageBase + tlsGotStart + 16 * patch.tlsPairIndex;
    } else if (patch.tlsOffsetSlot) {
      target = imageBase + tlsGotStart + 16 * tlsPairs.size() + 8 * patch.tlsOffsetSlotIndex;
    } else if (patch.defined) {
      target = imageBase + sectionBase(patch.definition.section) + patch.definition.offset;
    } else if (patch.localGot) {
      target = imageBase + gotOff +
               8 * (3 + pltSymbols.size() + gotSymbols.size() + patch.localGotIndex);
    } else {
      const auto copy = copyIndex.find(patch.symbol);
      if (copy != copyIndex.end()) {
        target = imageBase + bssOff + copySymbols[copy->second].offset;
      } else if (pltIndex.count(patch.symbol) != 0) {
        target = imageBase + pltOff + 16 * (1 + pltIndex.at(patch.symbol));
      } else {
        target = imageBase + gotOff + 8 * (3 + pltSymbols.size() + gotIndex.at(patch.symbol));
      }
    }
    // A thread-local symbol names an offset inside the block, never a process
    // address: an absolute or plain PC-relative reference to one has no meaning,
    // so it is refused instead of patched with `target`. The dynamic models
    // were resolved above -- their GOT pair or slot is the target -- and the
    // local-dynamic pair's offset words carry the block's own numbers.
    if (patch.defined &&
        (patch.definition.section == SectionKind::Tdata ||
         patch.definition.section == SectionKind::Tbss) &&
        patch.type != kR_x86_64Tpoff32 && patch.type != kR_x86_64Tpoff64 &&
        patch.type != kR_x86_64DtpMod64 && patch.type != kR_x86_64DtpOff32 &&
        patch.type != kR_x86_64DtpOff64) {
      throw LinkError("'" + patch.symbol +
                      "' is thread-local; an absolute or PC-relative reference to it has no "
                      "meaning -- use TPOFF32/TPOFF64, TLSGD or GOTTPOFF");
    }
    if (patch.type == kR_x86_64DtpMod64 || patch.type == kR_x86_64DtpOff32 ||
        patch.type == kR_x86_64DtpOff64) {
      // Local dynamic: the module number is 1 for the executable, and DTPOFF is
      // the symbol's position inside the block -- the positive offset
      // `__tls_get_addr` adds to the block it was handed, unlike `TPOFF`, which
      // is measured back from the thread pointer.
      const std::int64_t value =
          patch.type == kR_x86_64DtpMod64
              ? 1
              : static_cast<std::int64_t>(patch.definition.offset) + patch.addend;
      if (patch.type == kR_x86_64DtpOff32) {
        if (value < std::numeric_limits<std::int32_t>::min() ||
            value > std::numeric_limits<std::int32_t>::max()) {
          throw LinkError("TLS relocation for '" + patch.symbol + "' does not fit in 32 bits");
        }
        put32(out, base + patch.writeOffset, static_cast<std::uint32_t>(value));
        continue;
      }
      put64(out, base + patch.writeOffset, static_cast<std::uint64_t>(value));
      continue;
    }
    if (patch.type == kR_x86_64Tpoff32 || patch.type == kR_x86_64Tpoff64) {
      // A thread-local symbol is addressed relative to the thread pointer, and
      // the executable's block ends `tlsTpOffset` bytes before it (the loader
      // places the block below the TCB). The offset is therefore the symbol's
      // position in the block minus that rounded block size; `definition.offset`
      // is already measured from the block's start, so no segment base enters.
      if (!patch.defined || (patch.definition.section != SectionKind::Tdata &&
                             patch.definition.section != SectionKind::Tbss)) {
        throw LinkError("TLS relocation for '" + patch.symbol +
                        "' does not name a thread-local symbol");
      }
      const std::int64_t value = static_cast<std::int64_t>(patch.definition.offset) + patch.addend -
                                 static_cast<std::int64_t>(tlsTpOffset);
      if (patch.type == kR_x86_64Tpoff64) {
        put64(out, base + patch.writeOffset, static_cast<std::uint64_t>(value));
        continue;
      }
      if (value < std::numeric_limits<std::int32_t>::min() ||
          value > std::numeric_limits<std::int32_t>::max()) {
        throw LinkError("TLS relocation for '" + patch.symbol + "' does not fit in 32 bits");
      }
      put32(out, base + patch.writeOffset, static_cast<std::uint32_t>(value));
      continue;
    }
    if (patch.type == kR_x86_64_64) {
      const std::uint64_t value =
          static_cast<std::uint64_t>(static_cast<std::int64_t>(target) + patch.addend);
      put64(out, base + patch.writeOffset, value);
      recordRelative(base + patch.writeOffset, value);
      continue;
    }
    // `TLSGD`, `TLSLD` and `GOTTPOFF` are `R_X86_64_PC32` against a GOT word,
    // so the displacement is measured from the instruction like every other
    // PC-relative form.
    const bool pcRelative = patch.type == kR_x86_64Pc32 || patch.type == kR_x86_64Plt32 ||
                            patch.type == kR_x86_64GotPcRel || patch.type == kR_x86_64GotPcRelX ||
                            patch.type == kR_x86_64RexGotPcRelX || patch.type == kR_x86_64TlsGd ||
                            patch.type == kR_x86_64TlsLd || patch.type == kR_x86_64GotTpOff;
    const std::int64_t value =
        static_cast<std::int64_t>(target) + patch.addend -
        (pcRelative ? static_cast<std::int64_t>(place) : 0);
    if (positionIndependent && (patch.type == kR_x86_64_32 || patch.type == kR_x86_64_32S)) {
      throw LinkError("relocation for '" + patch.symbol +
                      "' is a 32-bit absolute address, which a position-independent image "
                      "cannot re-base; build the object with -fPIC or -fPIE");
    }
    if (patch.type == kR_x86_64_32) {
      if (value < 0 ||
          value > static_cast<std::int64_t>(
                      std::numeric_limits<std::uint32_t>::max())) {
        throw LinkError("relocation for '" + patch.symbol +
                        "' does not fit in 32 bits");
      }
    } else if (value < std::numeric_limits<std::int32_t>::min() ||
               value > std::numeric_limits<std::int32_t>::max()) {
      throw LinkError("relocation for '" + patch.symbol +
                      "' does not fit in 32 bits");
    }
    put32(out, base + patch.writeOffset, static_cast<std::uint32_t>(value));
  }

  if (hasEhFrame) {
    const std::uint64_t ehFrameAddress = imageBase + ehFrameOff;
    const std::uint64_t headerAddress = imageBase + ehFrameHdrOff;
    const std::vector<std::uint8_t> frames(
        out.begin() + static_cast<std::ptrdiff_t>(ehFrameOff),
        out.begin() + static_cast<std::ptrdiff_t>(ehFrameOff + ehFrameSize));
    const std::vector<std::uint8_t> header =
        buildEhFrameHeader(readEhFrame(frames, ehFrameAddress), ehFrameAddress, headerAddress);
    if (header.size() != ehFrameHdrSize) {
      throw LinkError("internal: `.eh_frame_hdr` size changed after the layout");
    }
    std::memcpy(out.data() + ehFrameHdrOff, header.data(), header.size());
  }

  // .plt
  const std::uint64_t pltVaddr = imageBase + pltOff;
  const std::uint64_t gotVaddr = imageBase + gotOff;
  put8(out, pltOff + 0, 0xFF);
  put8(out, pltOff + 1, 0x35);
  put32(out, pltOff + 2, static_cast<std::uint32_t>((gotVaddr + 8) - (pltVaddr + 6)));
  put8(out, pltOff + 6, 0xFF);
  put8(out, pltOff + 7, 0x25);
  put32(out, pltOff + 8, static_cast<std::uint32_t>((gotVaddr + 16) - (pltVaddr + 12)));
  put8(out, pltOff + 12, 0x0F);
  put8(out, pltOff + 13, 0x1F);
  put8(out, pltOff + 14, 0x40);
  put8(out, pltOff + 15, 0x00);
  for (std::size_t i = 0; i < pltSymbols.size(); ++i) {
    const std::uint64_t entry = pltOff + 16 * (1 + i);
    const std::uint64_t entryVaddr = pltVaddr + 16 * (1 + i);
    put8(out, entry + 0, 0xFF);
    put8(out, entry + 1, 0x25);
    put32(out, entry + 2,
          static_cast<std::uint32_t>((gotVaddr + 8 * (3 + i)) - (entryVaddr + 6)));
    put8(out, entry + 6, 0x68);
    put32(out, entry + 7, static_cast<std::uint32_t>(i));
    put8(out, entry + 11, 0xE9);
    put32(out, entry + 12,
          static_cast<std::uint32_t>(pltVaddr - (entryVaddr + 16)));
  }

  // .text.start: the canonical crt1 `_start`, so libc is initialised before the
  // program's `malloc` runs. A shared library has none: nothing calls it, and an
  // entry point would make the image look like a program to the loader.
  if (!options.shared) {
    const std::uint64_t startVaddr = imageBase + startOff;
    const std::uint64_t mainVaddr = imageBase + textOff + mainDefinition->second.offset;
    const std::uint64_t startGot =
        gotVaddr + 8 * (3 + static_cast<std::uint64_t>(pltIndex.at("__libc_start_main")));
    const std::uint8_t startBytes[kStartSize] = {
        0x31, 0xED,                       // xor ebp, ebp
        0x49, 0x89, 0xD1,                 // mov r9, rdx
        0x5E,                             // pop rsi
        0x48, 0x89, 0xE2,                 // mov rdx, rsp
        0x48, 0x83, 0xE4, 0xF0,           // and rsp, -16
        0x50,                             // push rax
        0x54,                             // push rsp
        0x45, 0x31, 0xC0,                 // xor r8d, r8d
        0x31, 0xC9,                       // xor ecx, ecx
        0x48, 0x8D, 0x3D, 0,    0, 0, 0,  // lea rdi, [rip + main]
        0xFF, 0x15, 0,    0,    0, 0,     // call qword ptr [rip + __libc_start_main@got]
        0xF4                              // hlt
    };
    std::memcpy(out.data() + startOff, startBytes, kStartSize);
    put32(out, startOff + 23, static_cast<std::uint32_t>(mainVaddr - (startVaddr + 27)));
    put32(out, startOff + 29, static_cast<std::uint32_t>(startGot - (startVaddr + 33)));
  }

  // .got.plt. Slot 0 is the address of `_DYNAMIC`; slots 1 and 2 are the
  // resolver's, filled by the loader. Binding is eager (`DT_BIND_NOW`), so the
  // PLT slots can start at zero.
  put64(out, gotOff, imageBase + dynamicOff);
  recordRelative(gotOff, imageBase + dynamicOff);
  for (std::size_t i = 0; i < localGotSymbols.size(); ++i) {
    const std::uint64_t at = gotOff + 8 * (3 + pltSymbols.size() + gotSymbols.size() + i);
    const std::uint64_t value =
        imageBase + sectionBase(localGotSymbols[i].section) + localGotSymbols[i].offset;
    put64(out, at, value);
    recordRelative(at, value);
  }
  // The thread-local words. A pair is `{module, offset}`: the executable is
  // module 1, and the offset is the symbol's position at the start of the block,
  // which is what `__tls_get_addr` adds to the block the loader gives the
  // thread. An initial-exec slot holds the `TPOFF` the instruction would have
  // carried, measured back from the thread pointer like local-exec's.
  for (std::size_t i = 0; i < tlsPairs.size(); ++i) {
    put64(out, tlsGotStart + 16 * i, 1);
    put64(out, tlsGotStart + 16 * i + 8, tlsPairs[i].offset);
  }
  for (std::size_t i = 0; i < tlsOffsetSlots.size(); ++i) {
    put64(out, tlsGotStart + 16 * tlsPairs.size() + 8 * i,
          static_cast<std::uint64_t>(static_cast<std::int64_t>(tlsOffsetSlots[i].offset) -
                                     static_cast<std::int64_t>(tlsTpOffset)));
  }

  // The `.rela.dyn` entries for everything above that stores an absolute
  // address. They come last in the table, after the loader-resolved ones, so the
  // symbol index is 0 and the addend is the value already in the field.
  if (positionIndependent) {
    if (relativeWrites.size() != relativeCount) {
      throw LinkError("internal: `.rela.dyn` relative count changed after the layout");
    }
    std::uint64_t at = relaDynOff + (gotSymbols.size() + copySymbols.size()) * kRelaSize;
    for (const auto& entry : relativeWrites) {
      put64(out, at, imageBase + entry.first);
      put64(out, at + 8, kR_x86_64Relative);
      put64(out, at + 16, entry.second);
      at += kRelaSize;
    }
  }

  // .dynamic
  std::uint64_t dynamic = dynamicOff;
  const auto dyn = [&](std::int64_t tag, std::uint64_t value) {
    put64(out, dynamic, static_cast<std::uint64_t>(tag));
    put64(out, dynamic + 8, value);
    dynamic += kDynSize;
  };
  for (const std::uint32_t neededOffset : neededOffsets) {
    dyn(kDtNeeded, neededOffset);
  }
  if (sonameOffset != 0) dyn(kDtSoname, sonameOffset);
  dyn(kDtHash, imageBase + hashOff);
  dyn(kDtStrtab, imageBase + dynstrOff);
  dyn(kDtSymtab, imageBase + dynsymOff);
  dyn(kDtStrsz, dynstrSize);
  dyn(kDtSyment, kSymSize);
  dyn(kDtPltGot, gotVaddr);
  dyn(kDtPltRelSz, relaPltSize);
  dyn(kDtPltRel, kDtRela);
  dyn(kDtJmprel, imageBase + relaPltOff);
  if (relaDynSize != 0) {
    dyn(kDtRela, imageBase + relaDynOff);
    dyn(kDtRelaSz, relaDynSize);
    dyn(kDtRelaEnt, kRelaSize);
  }
  if (hasInitArray) {
    dyn(kDtInitArray, imageBase + initArrayOff);
    dyn(kDtInitArraySz, initArraySize);
  }
  if (hasFiniArray) {
    dyn(kDtFiniArray, imageBase + finiArrayOff);
    dyn(kDtFiniArraySz, finiArraySize);
  }
  dyn(kDtBindNow, 0);
  dyn(kDtFlags, kDfBindNow);
  // `DF_1_PIE` says the entry point is an offset the kernel may rebase; a
  // library has no entry point and says instead that the loader must resolve
  // every relocation before a consumer calls into it.
  if (options.pie) dyn(kDtFlags1, kDf1Pie);
  if (options.shared) dyn(kDtFlags1, kDf1Now);
  dyn(kDtDebug, 0);
  dyn(kDtNull, 0);

  // .shstrtab
  std::memcpy(out.data() + shstrOff, shstr.data.data(), shstr.data.size());

  // Section headers.
  std::uint64_t sh = shoff;
  for (const SectionSpec& spec : sections) {
    put32(out, sh + 0, spec.nameOffset);
    put32(out, sh + 4, spec.type);
    put64(out, sh + 8, spec.flags);
    put64(out, sh + 16, (spec.flags & kShfAlloc) != 0 ? imageBase + spec.offset : 0);
    put64(out, sh + 24, spec.offset);
    put64(out, sh + 32, spec.size);
    put32(out, sh + 40, spec.link);
    put32(out, sh + 44, spec.info);
    put64(out, sh + 48, spec.addralign);
    put64(out, sh + 56, spec.entsize);
    sh += kShdrSize;
  }

  return out;
}

std::vector<std::uint8_t> linkRelocatable(
    const std::vector<LinkInput>& inputs, const LinkOptions& options) {
  if (options.target.os == Os::MacOs) {
    return linkRelocatableMachO(inputs, options);
  }
  if (options.target.os == Os::Windows) {
    return linkRelocatableCoff(inputs, options);
  }
  if (!isOwnLinkerTarget(options.target)) {
    throw LinkError(
        "the own linker supports x86_64-linux-sysv, x86_64-windows-win64 and x86_64-macos-sysv");
  }
  std::vector<ObjectFile> objects = resolveInputs(inputs);
  if (objects.empty()) throw LinkError("no input objects");

  std::uint64_t textSize = 0;
  std::uint64_t rodataSize = 0;
  std::uint64_t dataSize = 0;
  std::uint64_t bssSize = 0;
  std::uint64_t initArraySize = 0;
  std::uint64_t finiArraySize = 0;
  std::uint64_t tdataSize = 0;
  std::uint64_t tbssStart = 0;
  std::uint64_t tbssSize = 0;
  std::uint64_t tlsTdataAlign = 1;
  std::uint64_t tlsTbssAlign = 1;
  for (ObjectFile& object : objects) {
    object.textOffset = alignUp(textSize, 16);
    textSize = object.textOffset + object.text.size();
    object.rodataOffset = alignUp(rodataSize, 16);
    rodataSize = object.rodataOffset + object.rodata.size();
    object.dataOffset = alignUp(dataSize, 16);
    dataSize = object.dataOffset + object.data.size();
    object.initArrayOffset = alignUp(initArraySize, 8);
    initArraySize = object.initArrayOffset + object.initArray.size();
    object.finiArrayOffset = alignUp(finiArraySize, 8);
    finiArraySize = object.finiArrayOffset + object.finiArray.size();
    object.bssOffset = alignUp(bssSize, 8);
    bssSize = object.bssOffset + object.bssSize;
    object.tdataOffset = alignUp(tdataSize, object.tdataAlign);
    tdataSize = object.tdataOffset + object.tdata.size();
    tlsTdataAlign = std::max(tlsTdataAlign, object.tdataAlign);
    tlsTbssAlign = std::max(tlsTbssAlign, object.tbssAlign);
  }
  tbssStart = alignUp(tdataSize, tlsTbssAlign);
  // The symbols of the merged object carry offsets inside their own section, so
  // the `.tbss` cursor starts at zero; where the section lands in the block is
  // the second link's decision, derived the same way from `.tdata`'s size.
  std::uint64_t tbssCursor = 0;
  for (ObjectFile& object : objects) {
    tbssCursor = alignUp(tbssCursor, object.tbssAlign);
    object.tbssOffset = tbssCursor;
    tbssCursor += object.tbssSize;
  }
  tbssSize = tbssCursor;
  std::uint64_t ehFrameSize = 0;
  for (ObjectFile& object : objects) {
    object.ehFrameOffset = alignUp(ehFrameSize, 8);
    ehFrameSize = object.ehFrameOffset + object.ehFrame.size();
  }
  buildDefinitions(objects);  // fills definitions, rejects duplicate globals

  const bool hasRodata = rodataSize != 0;
  const bool hasData = dataSize != 0;
  const bool hasBss = bssSize != 0;
  const bool hasInitArray = initArraySize != 0;
  const bool hasFiniArray = finiArraySize != 0;
  const bool hasTdata = tdataSize != 0;
  const bool hasTbss = tbssSize != 0;
  const bool hasEhFrame = ehFrameSize != 0;

  std::uint32_t sectionIndex = 1;
  const std::uint32_t textSection = sectionIndex++;
  std::uint32_t rodataSection = 0;
  if (hasRodata) rodataSection = sectionIndex++;
  std::uint32_t dataSection = 0;
  if (hasData) dataSection = sectionIndex++;
  std::uint32_t initArraySection = 0;
  if (hasInitArray) initArraySection = sectionIndex++;
  std::uint32_t finiArraySection = 0;
  if (hasFiniArray) finiArraySection = sectionIndex++;
  std::uint32_t bssSection = 0;
  if (hasBss) bssSection = sectionIndex++;
  std::uint32_t tdataSection = 0;
  if (hasTdata) tdataSection = sectionIndex++;
  std::uint32_t tbssSection = 0;
  if (hasTbss) tbssSection = sectionIndex++;
  std::uint32_t ehFrameSection = 0;
  if (hasEhFrame) ehFrameSection = sectionIndex++;

  const auto sectionIndexFor = [&](SectionKind kind) -> std::uint32_t {
    switch (kind) {
      case SectionKind::Text: return textSection;
      case SectionKind::Rodata: return rodataSection;
      case SectionKind::Data: return dataSection;
      case SectionKind::Bss: return bssSection;
      case SectionKind::InitArray:
        return initArraySection;
      case SectionKind::FiniArray:
        return finiArraySection;
      case SectionKind::Tdata:
        return tdataSection;
      case SectionKind::Tbss:
        return tbssSection;
      case SectionKind::EhFrame:
        return ehFrameSection;
      default: return 0;
    }
  };

  struct OutSymbol {
    std::string name;
    std::uint8_t info = 0;
    std::uint16_t shndx = kShnUndef;
    std::uint64_t value = 0;
  };
  std::vector<OutSymbol> locals;
  std::vector<OutSymbol> globals;
  std::unordered_map<std::string, std::uint32_t> globalIndex;
  std::unordered_map<std::string, std::uint32_t> undefinedIndex;
  std::vector<std::vector<std::uint32_t>> symbolMap(objects.size());
  for (std::size_t i = 0; i < objects.size(); ++i) {
    symbolMap[i].assign(objects[i].symbols.size(), 0);
  }

  const std::uint32_t firstLocal = 1 + 1 + (hasRodata ? 1u : 0u) + (hasData ? 1u : 0u) +
                                   (hasInitArray ? 1u : 0u) + (hasFiniArray ? 1u : 0u) +
                                   (hasBss ? 1u : 0u) + (hasTdata ? 1u : 0u) + (hasTbss ? 1u : 0u) +
                                   (hasEhFrame ? 1u : 0u);

  // Section symbols point at the output section with the same kind.
  for (std::size_t o = 0; o < objects.size(); ++o) {
    const ObjectFile& object = objects[o];
    for (std::size_t i = 1; i < object.symbols.size(); ++i) {
      const ObjectSymbol& symbol = object.symbols[i];
      if ((symbol.info & 0x0F) != kSttSection) continue;
      if (symbol.shndx >= object.sectionKinds.size()) continue;
      const SectionKind kind = object.sectionKinds[symbol.shndx];
      if (kind == SectionKind::Ignored) continue;
      symbolMap[o][i] = sectionIndexFor(kind);
    }
  }

  // Local definitions keep their own symbol-table entries.
  for (std::size_t o = 0; o < objects.size(); ++o) {
    const ObjectFile& object = objects[o];
    for (std::size_t i = 1; i < object.symbols.size(); ++i) {
      const ObjectSymbol& symbol = object.symbols[i];
      if (symbol.name.empty()) continue;
      if ((symbol.info & 0x0F) == kSttSection) continue;
      if (static_cast<std::uint8_t>(symbol.info >> 4) != kStbLocal) continue;
      if (symbol.shndx == kShnUndef) continue;
      const auto definition = object.definitions.find(symbol.name);
      if (definition == object.definitions.end()) continue;
      OutSymbol out;
      out.name = symbol.name;
      out.info = symbol.info;
      out.shndx = static_cast<std::uint16_t>(sectionIndexFor(definition->second.section));
      out.value = definition->second.offset;
      symbolMap[o][i] = firstLocal + static_cast<std::uint32_t>(locals.size());
      locals.push_back(std::move(out));
    }
  }
  const std::uint32_t firstGlobal =
      firstLocal + static_cast<std::uint32_t>(locals.size());

  // Every global definition first, so an undefined reference in an earlier
  // object still points at the definition, not at a duplicate undefined slot.
  for (std::size_t o = 0; o < objects.size(); ++o) {
    const ObjectFile& object = objects[o];
    for (std::size_t i = 1; i < object.symbols.size(); ++i) {
      const ObjectSymbol& symbol = object.symbols[i];
      if (symbol.name.empty() || symbol.shndx == kShnUndef) continue;
      if ((symbol.info & 0x0F) == kSttSection) continue;
      const std::uint8_t binding = static_cast<std::uint8_t>(symbol.info >> 4);
      if (binding != kStbGlobal && binding != kStbWeak) continue;
      const auto definition = object.definitions.find(symbol.name);
      if (definition == object.definitions.end()) {
        throw LinkError("object '" + object.name + "' has a defined symbol '" +
                        symbol.name + "' the linker could not place");
      }
      auto found = globalIndex.find(symbol.name);
      if (found == globalIndex.end()) {
        OutSymbol out;
        out.name = symbol.name;
        out.info = symbol.info;
        out.shndx = static_cast<std::uint16_t>(sectionIndexFor(definition->second.section));
        out.value = definition->second.offset;
        globalIndex.emplace(symbol.name,
                            static_cast<std::uint32_t>(globals.size()));
        symbolMap[o][i] = firstGlobal + static_cast<std::uint32_t>(globals.size());
        globals.push_back(std::move(out));
      } else {
        symbolMap[o][i] = firstGlobal + found->second;
      }
    }
  }

  // Undefined references, deduplicated and resolved to a definition when one
  // exists in another object.
  for (std::size_t o = 0; o < objects.size(); ++o) {
    const ObjectFile& object = objects[o];
    for (std::size_t i = 1; i < object.symbols.size(); ++i) {
      const ObjectSymbol& symbol = object.symbols[i];
      if (symbol.name.empty() || symbol.shndx != kShnUndef) continue;
      if ((symbol.info & 0x0F) == kSttSection) continue;
      const auto defined = globalIndex.find(symbol.name);
      if (defined != globalIndex.end()) {
        symbolMap[o][i] = firstGlobal + defined->second;
        continue;
      }
      const auto existing = undefinedIndex.find(symbol.name);
      if (existing != undefinedIndex.end()) {
        symbolMap[o][i] = firstGlobal + existing->second;
        continue;
      }
      OutSymbol out;
      out.name = symbol.name;
      out.info = symbol.info;
      out.shndx = kShnUndef;
      out.value = 0;
      undefinedIndex.emplace(symbol.name,
                             static_cast<std::uint32_t>(globals.size()));
      symbolMap[o][i] = firstGlobal + static_cast<std::uint32_t>(globals.size());
      globals.push_back(std::move(out));
    }
  }

  std::vector<OutSymbol> symbols;
  symbols.push_back(OutSymbol{});
  symbols.push_back(OutSymbol{
      "", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
      static_cast<std::uint16_t>(textSection), 0});
  if (hasRodata) {
    symbols.push_back(OutSymbol{
        "", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
        static_cast<std::uint16_t>(rodataSection), 0});
  }
  if (hasData) {
    symbols.push_back(OutSymbol{
        "", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
        static_cast<std::uint16_t>(dataSection), 0});
  }
  if (hasInitArray) {
    symbols.push_back(OutSymbol{"", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
                                static_cast<std::uint16_t>(initArraySection), 0});
  }
  if (hasFiniArray) {
    symbols.push_back(OutSymbol{"", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
                                static_cast<std::uint16_t>(finiArraySection), 0});
  }
  if (hasBss) {
    symbols.push_back(OutSymbol{
        "", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
        static_cast<std::uint16_t>(bssSection), 0});
  }
  if (hasTdata) {
    symbols.push_back(OutSymbol{"", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
                                static_cast<std::uint16_t>(tdataSection), 0});
  }
  if (hasTbss) {
    symbols.push_back(OutSymbol{"", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
                                static_cast<std::uint16_t>(tbssSection), 0});
  }
  if (hasEhFrame) {
    symbols.push_back(OutSymbol{"", static_cast<std::uint8_t>((kStbLocal << 4) | kSttSection),
                                static_cast<std::uint16_t>(ehFrameSection), 0});
  }
  symbols.insert(symbols.end(), locals.begin(), locals.end());
  symbols.insert(symbols.end(), globals.begin(), globals.end());

  struct OutRela {
    std::uint64_t offset = 0;
    std::uint32_t symbol = 0;
    std::uint32_t type = 0;
    std::int64_t addend = 0;
  };
  std::vector<OutRela> textRelas;
  std::vector<OutRela> dataRelas;
  std::vector<OutRela> rodataRelas;
  std::vector<OutRela> initArrayRelas;
  std::vector<OutRela> finiArrayRelas;
  std::vector<OutRela> tdataRelas;
  std::vector<OutRela> ehFrameRelas;
  for (std::size_t o = 0; o < objects.size(); ++o) {
    const ObjectFile& object = objects[o];
    for (const Rela& rela : object.relas) {
      if (rela.symbol >= object.symbols.size()) {
        throw LinkError("relocation names an out-of-range symbol in '" +
                        object.name + "'");
      }
      const std::uint32_t outIndex = symbolMap[o][rela.symbol];
      if (outIndex == 0) {
        throw LinkError("relocation names an unnamed symbol in '" + object.name +
                        "'");
      }
      const ObjectSymbol& symbol = object.symbols[rela.symbol];
      OutRela out;
      out.symbol = outIndex;
      out.type = rela.type;
      out.addend = rela.addend;
      if (rela.section == SectionKind::Text) {
        out.offset = object.textOffset + rela.sectionOffset + rela.offset;
      } else if (rela.section == SectionKind::Rodata) {
        out.offset = object.rodataOffset + rela.sectionOffset + rela.offset;
      } else if (rela.section == SectionKind::InitArray) {
        out.offset = object.initArrayOffset + rela.sectionOffset + rela.offset;
      } else if (rela.section == SectionKind::FiniArray) {
        out.offset = object.finiArrayOffset + rela.sectionOffset + rela.offset;
      } else if (rela.section == SectionKind::Tdata) {
        out.offset = object.tdataOffset + rela.sectionOffset + rela.offset;
      } else if (rela.section == SectionKind::EhFrame) {
        out.offset = object.ehFrameOffset + rela.sectionOffset + rela.offset;
      } else {
        out.offset = object.dataOffset + rela.sectionOffset + rela.offset;
      }
      if (symbol.name.empty()) {
        std::uint64_t base = object.sectionOffsets[symbol.shndx];
        const SectionKind kind = object.sectionKinds[symbol.shndx];
        if (kind == SectionKind::Text) {
          base += object.textOffset;
        } else if (kind == SectionKind::Rodata) {
          base += object.rodataOffset;
        } else if (kind == SectionKind::Data) {
          base += object.dataOffset;
        } else if (kind == SectionKind::InitArray) {
          base += object.initArrayOffset;
        } else if (kind == SectionKind::FiniArray) {
          base += object.finiArrayOffset;
        } else if (kind == SectionKind::Tdata) {
          base += object.tdataOffset;
        } else if (kind == SectionKind::Tbss) {
          base += object.tbssOffset;
        } else if (kind == SectionKind::EhFrame) {
          base += object.ehFrameOffset;
        } else if (kind == SectionKind::Bss) {
          base += object.bssOffset;
        }
        out.addend += static_cast<std::int64_t>(base);
      }
      if (rela.section == SectionKind::Text) {
        textRelas.push_back(out);
      } else if (rela.section == SectionKind::Rodata) {
        rodataRelas.push_back(out);
      } else if (rela.section == SectionKind::InitArray) {
        initArrayRelas.push_back(out);
      } else if (rela.section == SectionKind::FiniArray) {
        finiArrayRelas.push_back(out);
      } else if (rela.section == SectionKind::Tdata) {
        tdataRelas.push_back(out);
      } else if (rela.section == SectionKind::EhFrame) {
        ehFrameRelas.push_back(out);
      } else {
        dataRelas.push_back(out);
      }
    }
  }

  StringTable strtab;
  for (const OutSymbol& symbol : symbols) {
    if (!symbol.name.empty()) strtab.add(symbol.name);
  }

  std::vector<std::string> sectionNames;
  sectionNames.push_back(".text");
  if (hasRodata) sectionNames.push_back(".rodata");
  if (hasData) sectionNames.push_back(".data");
  if (hasInitArray) sectionNames.push_back(".init_array");
  if (hasFiniArray) sectionNames.push_back(".fini_array");
  if (hasBss) sectionNames.push_back(".bss");
  if (hasTdata) sectionNames.push_back(".tdata");
  if (hasTbss) sectionNames.push_back(".tbss");
  if (hasEhFrame) sectionNames.push_back(".eh_frame");
  if (!textRelas.empty()) sectionNames.push_back(".rela.text");
  if (!dataRelas.empty()) sectionNames.push_back(".rela.data");
  if (!rodataRelas.empty()) sectionNames.push_back(".rela.rodata");
  if (!initArrayRelas.empty()) sectionNames.push_back(".rela.init_array");
  if (!finiArrayRelas.empty()) sectionNames.push_back(".rela.fini_array");
  if (!tdataRelas.empty()) sectionNames.push_back(".rela.tdata");
  if (!ehFrameRelas.empty()) sectionNames.push_back(".rela.eh_frame");
  sectionNames.push_back(".symtab");
  sectionNames.push_back(".strtab");
  sectionNames.push_back(".shstrtab");
  StringTable shstr;
  for (const std::string& name : sectionNames) shstr.add(name);

  std::uint64_t offset = kEhdrSize;
  const std::uint64_t textOff = offset;
  offset += textSize;
  offset = alignUp(offset, 16);
  std::uint64_t rodataOff = 0;
  if (hasRodata) {
    rodataOff = offset;
    offset += rodataSize;
    offset = alignUp(offset, 16);
  }
  std::uint64_t dataOff = 0;
  if (hasData) {
    dataOff = offset;
    offset += dataSize;
    offset = alignUp(offset, 16);
  }
  std::uint64_t initArrayOff = 0;
  if (hasInitArray) {
    initArrayOff = offset;
    offset += initArraySize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t finiArrayOff = 0;
  if (hasFiniArray) {
    finiArrayOff = offset;
    offset += finiArraySize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t bssOff = 0;
  if (hasBss) {
    bssOff = offset;
    offset = alignUp(offset, 8);
  }
  std::uint64_t tdataOff = 0;
  if (hasTdata) {
    tdataOff = offset;
    offset += tdataSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t ehFrameOff = 0;
  if (hasEhFrame) {
    ehFrameOff = offset;
    offset += ehFrameSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaTextOff = 0;
  if (!textRelas.empty()) {
    relaTextOff = offset;
    offset += textRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaDataOff = 0;
  if (!dataRelas.empty()) {
    relaDataOff = offset;
    offset += dataRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaRodataOff = 0;
  if (!rodataRelas.empty()) {
    relaRodataOff = offset;
    offset += rodataRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaInitArrayOff = 0;
  if (!initArrayRelas.empty()) {
    relaInitArrayOff = offset;
    offset += initArrayRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaFiniArrayOff = 0;
  if (!finiArrayRelas.empty()) {
    relaFiniArrayOff = offset;
    offset += finiArrayRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaTdataOff = 0;
  if (!tdataRelas.empty()) {
    relaTdataOff = offset;
    offset += tdataRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  std::uint64_t relaEhFrameOff = 0;
  if (!ehFrameRelas.empty()) {
    relaEhFrameOff = offset;
    offset += ehFrameRelas.size() * kRelaSize;
    offset = alignUp(offset, 8);
  }
  const std::uint64_t symtabOff = offset;
  offset += symbols.size() * kSymSize;
  offset = alignUp(offset, 8);
  const std::uint64_t strtabOff = offset;
  offset += strtab.data.size();
  const std::uint64_t shstrOff = offset;
  offset += shstr.data.size();
  const std::uint64_t shoff = alignUp(offset, 8);
  const std::uint64_t fileSize =
      shoff + (sectionNames.size() + 1) * kShdrSize;

  std::uint32_t relaTextSection = 0;
  if (!textRelas.empty()) relaTextSection = sectionIndex++;
  std::uint32_t relaDataSection = 0;
  if (!dataRelas.empty()) relaDataSection = sectionIndex++;
  std::uint32_t relaRodataSection = 0;
  if (!rodataRelas.empty()) relaRodataSection = sectionIndex++;
  std::uint32_t relaInitArraySection = 0;
  if (!initArrayRelas.empty()) relaInitArraySection = sectionIndex++;
  std::uint32_t relaFiniArraySection = 0;
  if (!finiArrayRelas.empty()) relaFiniArraySection = sectionIndex++;
  std::uint32_t relaTdataSection = 0;
  if (!tdataRelas.empty()) relaTdataSection = sectionIndex++;
  std::uint32_t relaEhFrameSection = 0;
  if (!ehFrameRelas.empty()) relaEhFrameSection = sectionIndex++;
  const std::uint32_t symtabSection = sectionIndex++;
  const std::uint32_t strtabSection = sectionIndex++;
  const std::uint32_t shstrSection = sectionIndex++;
  (void)relaTextSection;
  (void)relaDataSection;
  (void)relaRodataSection;
  (void)relaInitArraySection;
  (void)relaFiniArraySection;
  (void)relaTdataSection;
  (void)relaEhFrameSection;

  std::vector<std::uint8_t> out(fileSize, 0);
  put8(out, 0, 0x7F);
  put8(out, 1, 'E');
  put8(out, 2, 'L');
  put8(out, 3, 'F');
  put8(out, 4, kElfClass64);
  put8(out, 5, kElfDataLsb);
  put8(out, 6, kEvCurrent);
  put8(out, 7, 0);
  put16(out, 16, kEtRel);
  put16(out, 18, kEmX86_64);
  put32(out, 20, kEvCurrent);
  put64(out, 24, 0);      // e_entry
  put64(out, 32, 0);      // e_phoff
  put64(out, 40, shoff);  // e_shoff
  put32(out, 48, 0);      // e_flags
  put16(out, 52, static_cast<std::uint16_t>(kEhdrSize));
  put16(out, 54, 0);  // e_phentsize
  put16(out, 56, 0);  // e_phnum
  put16(out, 58, static_cast<std::uint16_t>(kShdrSize));
  put16(out, 60, static_cast<std::uint16_t>(sectionIndex));
  put16(out, 62, static_cast<std::uint16_t>(shstrSection));

  for (const ObjectFile& object : objects) {
    if (!object.text.empty()) {
      std::memcpy(out.data() + textOff + object.textOffset, object.text.data(),
                  object.text.size());
    }
    if (hasRodata && !object.rodata.empty()) {
      std::memcpy(out.data() + rodataOff + object.rodataOffset,
                  object.rodata.data(), object.rodata.size());
    }
    if (hasData && !object.data.empty()) {
      std::memcpy(out.data() + dataOff + object.dataOffset, object.data.data(),
                  object.data.size());
    }
    if (hasInitArray && !object.initArray.empty()) {
      std::memcpy(out.data() + initArrayOff + object.initArrayOffset, object.initArray.data(),
                  object.initArray.size());
    }
    if (hasFiniArray && !object.finiArray.empty()) {
      std::memcpy(out.data() + finiArrayOff + object.finiArrayOffset, object.finiArray.data(),
                  object.finiArray.size());
    }
    if (hasTdata && !object.tdata.empty()) {
      std::memcpy(out.data() + tdataOff + object.tdataOffset, object.tdata.data(),
                  object.tdata.size());
    }
    if (hasEhFrame && !object.ehFrame.empty()) {
      std::memcpy(out.data() + ehFrameOff + object.ehFrameOffset, object.ehFrame.data(),
                  object.ehFrame.size());
    }
  }
  const auto writeRelas = [&](const std::vector<OutRela>& list,
                              std::uint64_t sectionOffset) {
    for (std::size_t i = 0; i < list.size(); ++i) {
      const std::uint64_t base = sectionOffset + i * kRelaSize;
      put64(out, base, list[i].offset);
      put64(out, base + 8,
            (static_cast<std::uint64_t>(list[i].symbol) << 32) | list[i].type);
      put64(out, base + 16, static_cast<std::uint64_t>(list[i].addend));
    }
  };
  writeRelas(textRelas, relaTextOff);
  writeRelas(dataRelas, relaDataOff);
  writeRelas(rodataRelas, relaRodataOff);
  writeRelas(initArrayRelas, relaInitArrayOff);
  writeRelas(finiArrayRelas, relaFiniArrayOff);
  writeRelas(tdataRelas, relaTdataOff);
  writeRelas(ehFrameRelas, relaEhFrameOff);
  for (std::size_t i = 0; i < symbols.size(); ++i) {
    const std::uint64_t base = symtabOff + i * kSymSize;
    const std::uint32_t nameOffset =
        symbols[i].name.empty() ? 0 : strtab.offsets.at(symbols[i].name);
    put32(out, base, nameOffset);
    put8(out, base + 4, symbols[i].info);
    put8(out, base + 5, 0);
    put16(out, base + 6, symbols[i].shndx);
    put64(out, base + 8, symbols[i].value);
    put64(out, base + 16, 0);
  }
  std::memcpy(out.data() + strtabOff, strtab.data.data(), strtab.data.size());
  std::memcpy(out.data() + shstrOff, shstr.data.data(), shstr.data.size());

  struct Header {
    std::string name;
    std::uint32_t type;
    std::uint64_t flags;
    std::uint64_t offset;
    std::uint64_t size;
    std::uint32_t link;
    std::uint32_t info;
    std::uint64_t addralign;
    std::uint64_t entsize;
  };
  std::vector<Header> headers;
  headers.push_back({"", kShtNull, 0, 0, 0, 0, 0, 0, 0});
  headers.push_back({".text", kShtProgbits, kShfAlloc | kShfExecInstr, textOff,
                     textSize, 0, 0, 16, 0});
  if (hasRodata) {
    headers.push_back({".rodata", kShtProgbits, kShfAlloc, rodataOff, rodataSize,
                       0, 0, 16, 0});
  }
  if (hasData) {
    headers.push_back({".data", kShtProgbits, kShfAlloc | kShfWrite, dataOff,
                       dataSize, 0, 0, 16, 0});
  }
  if (hasInitArray) {
    headers.push_back({".init_array", kShtInitArray, kShfAlloc | kShfWrite, initArrayOff,
                       initArraySize, 0, 0, 8, 8});
  }
  if (hasFiniArray) {
    headers.push_back({".fini_array", kShtFiniArray, kShfAlloc | kShfWrite, finiArrayOff,
                       finiArraySize, 0, 0, 8, 8});
  }
  if (hasBss) {
    headers.push_back({".bss", kShtNobits, kShfAlloc | kShfWrite, bssOff, bssSize,
                       0, 0, 8, 0});
  }
  if (hasTdata) {
    headers.push_back({".tdata", kShtProgbits, kShfAlloc | kShfWrite | kShfTls, tdataOff, tdataSize,
                       0, 0, tlsTdataAlign, 0});
  }
  if (hasTbss) {
    headers.push_back({".tbss", kShtNobits, kShfAlloc | kShfWrite | kShfTls, tdataOff + tbssStart,
                       tbssSize, 0, 0, tlsTbssAlign, 0});
  }
  if (hasEhFrame) {
    headers.push_back({".eh_frame", kShtProgbits, kShfAlloc, ehFrameOff, ehFrameSize, 0, 0, 8, 0});
  }
  if (!textRelas.empty()) {
    headers.push_back({".rela.text", kShtRela, 0, relaTextOff,
                       textRelas.size() * kRelaSize, symtabSection, textSection,
                       8, kRelaSize});
  }
  if (!dataRelas.empty()) {
    headers.push_back({".rela.data", kShtRela, 0, relaDataOff,
                       dataRelas.size() * kRelaSize, symtabSection, dataSection,
                       8, kRelaSize});
  }
  if (!rodataRelas.empty()) {
    headers.push_back({".rela.rodata", kShtRela, 0, relaRodataOff,
                       rodataRelas.size() * kRelaSize, symtabSection,
                       rodataSection, 8, kRelaSize});
  }
  if (!initArrayRelas.empty()) {
    headers.push_back({".rela.init_array", kShtRela, 0, relaInitArrayOff,
                       initArrayRelas.size() * kRelaSize, symtabSection, initArraySection, 8,
                       kRelaSize});
  }
  if (!finiArrayRelas.empty()) {
    headers.push_back({".rela.fini_array", kShtRela, 0, relaFiniArrayOff,
                       finiArrayRelas.size() * kRelaSize, symtabSection, finiArraySection, 8,
                       kRelaSize});
  }
  if (!tdataRelas.empty()) {
    headers.push_back({".rela.tdata", kShtRela, 0, relaTdataOff, tdataRelas.size() * kRelaSize,
                       symtabSection, tdataSection, 8, kRelaSize});
  }
  if (!ehFrameRelas.empty()) {
    headers.push_back({".rela.eh_frame", kShtRela, 0, relaEhFrameOff,
                       ehFrameRelas.size() * kRelaSize, symtabSection, ehFrameSection, 8,
                       kRelaSize});
  }
  headers.push_back({".symtab", kShtSymtab, 0, symtabOff,
                     symbols.size() * kSymSize, strtabSection,
                     static_cast<std::uint32_t>(firstGlobal), 8, kSymSize});
  headers.push_back({".strtab", kShtStrtab, 0, strtabOff, strtab.data.size(), 0,
                     0, 1, 0});
  headers.push_back({".shstrtab", kShtStrtab, 0, shstrOff, shstr.data.size(), 0,
                     0, 1, 0});
  if (headers.size() != sectionIndex) {
    throw LinkError("internal: section table index mismatch");
  }
  for (std::size_t i = 0; i < headers.size(); ++i) {
    const std::uint64_t base = shoff + i * kShdrSize;
    put32(out, base,
          headers[i].name.empty() ? 0 : shstr.offsets.at(headers[i].name));
    put32(out, base + 4, headers[i].type);
    put64(out, base + 8, headers[i].flags);
    put64(out, base + 16, 0);  // sh_addr
    put64(out, base + 24, headers[i].offset);
    put64(out, base + 32, headers[i].size);
    put32(out, base + 40, headers[i].link);
    put32(out, base + 44, headers[i].info);
    put64(out, base + 48, headers[i].addralign);
    put64(out, base + 56, headers[i].entsize);
  }
  return out;
}

std::vector<std::uint8_t> linkHostedExecutable(
    const std::vector<std::uint8_t>& object, const LinkOptions& options) {
  return linkHostedExecutable(std::vector<LinkInput>{{"<object>", object}},
                              options);
}
