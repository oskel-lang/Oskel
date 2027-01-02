#include "native/macho.h"

#include "native/object.h"

#include "native/codesign.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::uint32_t kMagic64 = 0xFEEDFACF;
constexpr std::uint32_t kCpuX86_64 = 0x01000007;
constexpr std::uint32_t kCpuSubtypeX86_64All = 3;
constexpr std::uint32_t kFileTypeObject = 1;
constexpr std::uint32_t kFileTypeExecute = 2;
constexpr std::uint32_t kFileTypeDylib = 6;
constexpr std::uint32_t kSegment64 = 0x19;
constexpr std::uint32_t kSymtab = 0x2;
constexpr std::uint32_t kLcFunctionStarts = 0x26;
constexpr std::uint32_t kDysymtab = 0xB;
constexpr std::uint32_t kLoadDylib = 0xC;
constexpr std::uint32_t kIdDylib = 0xD;
constexpr std::uint32_t kLoadDylinker = 0xE;
constexpr std::uint32_t kUuid = 0x1B;
constexpr std::uint32_t kBuildVersion = 0x32;
constexpr std::uint32_t kMain = 0x80000028;
constexpr std::uint32_t kDyldInfoOnly = 0x80000022;
constexpr std::uint32_t kCodeSignature = 0x1D;
constexpr std::uint32_t kLinkeditDataCommandSize = 16;
constexpr std::uint32_t kHeaderSize = 32;
constexpr std::uint32_t kSegmentCommandSize = 72;
constexpr std::uint32_t kSectionSize = 80;
constexpr std::uint32_t kPageSize = 0x1000;
// arm64 macOS maps memory in 16 KiB pages, so a segment boundary that is only
// 4 KiB aligned puts two protections inside one hardware page: the kernel
// cannot map `__TEXT` executable and `__DATA` writable over the same page and
// kills the image at exec, while `codesign` still calls it valid because it
// hashes 4 KiB pages. Apple's `ld` aligns arm64 segments to 16 KiB and keeps
// the signature's own page size at 4096, which is what these two constants
// keep apart.
constexpr std::uint32_t kArm64SegmentAlignment = 0x4000;
constexpr std::uint64_t kTextVmaddr = 0x100000000;
constexpr std::uint32_t kSectionTypeNonLazySymbolPointers = 6;
constexpr std::uint32_t kSectionTypeSymbolStubs = 8;
constexpr std::uint32_t kSectionAttributesPureInstructions = 0x80000000;
constexpr std::uint32_t kSectionAttributesSomeInstructions = 0x400;
constexpr std::uint32_t kTextAttributes =
    kSectionAttributesPureInstructions | kSectionAttributesSomeInstructions;
constexpr std::uint32_t kCpuArm64 = 0x0100000C;
constexpr std::uint32_t kCpuSubtypeArm64All = 0;
constexpr std::uint32_t kStubSizeX86 = 6;
constexpr std::uint32_t kStubSizeArm64 = 12;
constexpr std::uint32_t kArm64BrX16 = 0xD61F0200;
constexpr std::uint32_t kPlatformMacOs = 1;
constexpr std::uint32_t kMacOs10_15 = (10u << 16) | (15u << 8);
// 11 is the first macOS release that runs arm64, so an arm64 image tagged below
// it is refused by the loader; x86-64 keeps 10.15.
constexpr std::uint32_t kMacOs11_0 = (11u << 16);
constexpr std::uint32_t kMhFlags = 0x4 | 0x80;  // MH_DYLDLINK | MH_TWOLEVEL
// arm64 macOS requires position independence: `ld` refuses `-no_pie` for the
// architecture and the kernel kills a non-PIE `MH_EXECUTE` at exec with SIGKILL
// and no diagnostic -- no AMFI entry, no dyld message -- while `codesign` calls
// the same image valid, because the header flag is not part of the signature.
// The x86-64 half keeps its historical flags byte for byte; an arm64 image is
// slid by dyld, which is safe here because every reference is RIP-relative, a
// `__got` slot is bound rather than rebased, and `LC_MAIN.entryoff` is relative.
constexpr std::uint32_t kMhArm64Flags =
    0x1 | 0x4 | 0x80 | 0x200000;  // MH_NOUNDEFS | MH_DYLDLINK | MH_TWOLEVEL | MH_PIE
constexpr std::uint8_t kNExt = 0x01;
constexpr std::uint8_t kNUndef = 0x00;
constexpr std::uint8_t kNSect = 0x0E;
constexpr std::uint8_t kRelocBranch = 2;
// The identity an ad-hoc signature records. It is a label, not a certificate:
// nothing signs it, and `codesign -dv` reports it as the image's identifier.
constexpr const char* kSignatureIdentifier = "oskel";

std::uint64_t alignUp(std::uint64_t value, std::uint64_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

void put16(std::vector<std::uint8_t>& out, std::size_t offset, std::uint16_t value) {
  out[offset] = static_cast<std::uint8_t>(value);
  out[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void put32(std::vector<std::uint8_t>& out, std::size_t offset, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) out[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

void put64(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value) {
  for (int i = 0; i < 8; ++i) out[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

void appendFixedName(std::vector<std::uint8_t>& out, const std::string& name, std::size_t width) {
  for (std::size_t i = 0; i < width; ++i) {
    out.push_back(i < name.size() ? static_cast<std::uint8_t>(name[i]) : 0);
  }
}

void padTo(std::vector<std::uint8_t>& out, std::size_t alignment) {
  while (out.size() % alignment != 0) out.push_back(0);
}

class Reader {
 public:
  explicit Reader(const std::vector<std::uint8_t>& data) : data_(data) {}
  std::uint8_t u8(std::uint64_t offset) const {
    check(offset, 1);
    return data_[offset];
  }
  std::uint16_t u16(std::uint64_t offset) const {
    check(offset, 2);
    return static_cast<std::uint16_t>(data_[offset] | (data_[offset + 1] << 8));
  }
  std::uint32_t u32(std::uint64_t offset) const {
    check(offset, 4);
    return static_cast<std::uint32_t>(data_[offset]) |
           (static_cast<std::uint32_t>(data_[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data_[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data_[offset + 3]) << 24);
  }
  std::uint64_t u64(std::uint64_t offset) const {
    check(offset, 8);
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
      value |= static_cast<std::uint64_t>(data_[offset + i]) << (8 * i);
    }
    return value;
  }
  std::string string(std::uint64_t offset) const {
    std::string value;
    while (offset < data_.size() && data_[offset] != 0) {
      value.push_back(static_cast<char>(data_[offset++]));
    }
    return value;
  }
  // A fixed-width Mach-O name field is 16 bytes and need not be NUL-terminated
  // when the name fills it (`__compact_unwind` is exactly 16), so the read must
  // stop at the field's end rather than run into the next field.
  std::string fixedString(std::uint64_t offset, std::size_t width) const {
    std::string value;
    for (std::size_t i = 0; i < width; ++i) {
      if (offset + i >= data_.size() || data_[offset + i] == 0) break;
      value.push_back(static_cast<char>(data_[offset + i]));
    }
    return value;
  }
  std::vector<std::uint8_t> bytes(std::uint64_t offset, std::uint64_t size) const {
    check(offset, size);
    return std::vector<std::uint8_t>(data_.begin() + offset, data_.begin() + offset + size);
  }

 private:
  void check(std::uint64_t offset, std::uint64_t size) const {
    if (offset > data_.size() || size > data_.size() - offset) {
      throw LinkError("truncated Mach-O data");
    }
  }
  const std::vector<std::uint8_t>& data_;
};

struct MachReloc {
  std::uint32_t address = 0;
  std::string symbol;
  bool branch = false;
  std::uint8_t type = kRelocBranch;
  bool pcrel = true;
  std::uint8_t length = 2;
};

struct MachSymbol {
  std::string name;
  bool defined = false;
  bool local = false;
  std::uint8_t section = 0;
  std::uint64_t value = 0;
};

// One `__compact_unwind` entry resolved to a `__text`-relative offset.
struct MachCompact {
  std::uint32_t textOffset = 0;
  std::uint32_t length = 0;
  std::uint32_t encoding = 0;
};

struct MachObject {
  std::vector<std::uint8_t> text;
  std::vector<std::uint8_t> rodata;
  std::vector<std::uint8_t> data;
  std::uint8_t dataSection = 0;  // the `__data` ordinal, 0 when absent
  std::vector<MachReloc> relocs;
  std::vector<MachSymbol> symbols;
  std::vector<MachCompact> compact;
  std::vector<std::string> imports;
  std::uint32_t entryOffset = 0;
  std::uint64_t textOffset = 0;    // assigned by the relocatable link
  std::uint64_t rodataOffset = 0;  // assigned by the relocatable link
  std::uint64_t dataOffset = 0;    // assigned by the relocatable link
};

MachObject parseMachObject(const LinkInput& input) {
  const Reader reader(input.bytes);
  if (reader.u32(0) != kMagic64) {
    throw LinkError("'" + input.name + "' is not a 64-bit Mach-O object");
  }
  if (reader.u32(12) != kFileTypeObject) {
    throw LinkError("'" + input.name + "' is not an MH_OBJECT");
  }
  const std::uint32_t commandCount = reader.u32(16);
  std::uint64_t command = kHeaderSize;
  std::uint64_t textOffset = 0;
  std::uint64_t textSize = 0;
  std::uint64_t constOffset = 0;
  std::uint64_t constSize = 0;
  std::uint64_t relocOffset = 0;
  std::uint32_t relocCount = 0;
  std::uint64_t symOffset = 0;
  std::uint64_t symCount = 0;
  std::uint64_t strOffset = 0;
  std::uint64_t dataOffset = 0;
  std::uint64_t dataSize = 0;
  std::uint8_t dataSection = 0;
  // Section ordinals are counted across every segment in load-command order,
  // which is what an `n_sect` names. They are 1-based: `__text` is 1.
  std::uint8_t sectionOrdinal = 1;
  std::uint64_t compactOffset = 0;
  std::uint64_t compactSize = 0;
  std::uint64_t compactRelocOffset = 0;
  std::uint32_t compactRelocCount = 0;
  bool haveText = false;
  for (std::uint32_t i = 0; i < commandCount; ++i) {
    const std::uint32_t cmd = reader.u32(command);
    const std::uint32_t size = reader.u32(command + 4);
    if (size < 8 || command + size > input.bytes.size()) {
      throw LinkError("'" + input.name + "' has a malformed load command");
    }
    if (cmd == kSegment64) {
      const std::uint32_t sectionCount = reader.u32(command + 64);
      std::uint64_t section = command + kSegmentCommandSize;
      for (std::uint32_t s = 0; s < sectionCount; ++s) {
        const std::string sectionName = reader.fixedString(section, 16);
        const std::string segmentName = reader.fixedString(section + 16, 16);
        const std::uint32_t offset = reader.u32(section + 48);
        const std::uint32_t bytes = reader.u32(section + 40);
        if (segmentName == "__TEXT" && sectionName == "__text") {
          textOffset = offset;
          textSize = bytes;
          relocOffset = reader.u32(section + 56);
          relocCount = reader.u32(section + 60);
          haveText = true;
        } else if (segmentName == "__TEXT" && sectionName == "__const") {
          constOffset = offset;
          constSize = bytes;
        } else if (segmentName == "__DATA" && sectionName == "__data") {
          dataOffset = offset;
          dataSize = bytes;
          dataSection = sectionOrdinal;
        } else if (segmentName == "__LD" && sectionName == "__compact_unwind") {
          compactOffset = offset;
          compactSize = bytes;
          compactRelocOffset = reader.u32(section + 56);
          compactRelocCount = reader.u32(section + 60);
        }
        section += kSectionSize;
        ++sectionOrdinal;
      }
    } else if (cmd == kSymtab) {
      symOffset = reader.u32(command + 8);
      symCount = reader.u32(command + 12);
      strOffset = reader.u32(command + 16);
    }
    command += size;
  }
  if (!haveText) throw LinkError("'" + input.name + "' has no __text section");
  MachObject object;
  object.text = reader.bytes(textOffset, textSize);
  if (constSize != 0) object.rodata = reader.bytes(constOffset, constSize);
  if (dataSize != 0) {
    object.data = reader.bytes(dataOffset, dataSize);
    object.dataSection = dataSection;
  }
  object.symbols.reserve(static_cast<std::size_t>(symCount));
  for (std::uint64_t i = 0; i < symCount; ++i) {
    const std::uint64_t base = symOffset + i * 16;
    const std::uint32_t nameOffset = reader.u32(base);
    const std::uint8_t type = reader.u8(base + 4);
    const std::uint8_t section = reader.u8(base + 5);
    const std::uint64_t value = reader.u64(base + 8);
    std::string name = nameOffset == 0 ? std::string() : reader.string(strOffset + nameOffset);
    if (!name.empty() && name[0] == '_') name.erase(name.begin());
    MachSymbol symbol;
    symbol.name = std::move(name);
    symbol.defined = (type & kNSect) != 0;
    symbol.local = (type & kNExt) == 0;
    symbol.section = section;
    symbol.value = value;
    object.symbols.push_back(symbol);
    if (symbol.defined && symbol.name == "main") {
      if (section != 1) throw LinkError("'main' is not in __text");
      object.entryOffset = static_cast<std::uint32_t>(value);
    }
  }
  for (std::uint64_t i = 0; i < relocCount; ++i) {
    const std::uint64_t base = relocOffset + i * 8;
    const std::uint32_t address = reader.u32(base);
    const std::uint32_t info = reader.u32(base + 4);
    const std::uint32_t symbolIndex = info & 0x00FFFFFF;
    const bool external = ((info >> 27) & 1) != 0;
    const std::uint8_t type = static_cast<std::uint8_t>(info >> 28);
    if (!external) throw LinkError("the Mach-O linker does not support internal relocations yet");
    if (symbolIndex >= object.symbols.size()) {
      throw LinkError("a Mach-O relocation names an out-of-range symbol");
    }
    MachReloc reloc;
    reloc.address = address;
    reloc.symbol = object.symbols[symbolIndex].name;
    reloc.branch = type == kRelocBranch;
    reloc.type = type;
    reloc.pcrel = ((info >> 24) & 1) != 0;
    reloc.length = static_cast<std::uint8_t>((info >> 25) & 0x3);
    object.relocs.push_back(reloc);
  }
  // `__LD,__compact_unwind` (PHASE 10.3e.1): each 32-byte entry's
  // `functionAddress` carries a local relocation to the function's `oskel_fnN`
  // symbol, so resolve it to a `__text`-relative offset. Entries whose symbol
  // is not in `__text` are rejected rather than described wrongly.
  if (compactSize != 0) {
    if (compactSize % 32 != 0) {
      throw LinkError("'" + input.name + "' has a partial __compact_unwind entry");
    }
    const std::uint64_t entryCount = compactSize / 32;
    for (std::uint64_t e = 0; e < entryCount; ++e) {
      const std::uint64_t entry = compactOffset + e * 32;
      MachCompact compact;
      compact.length = reader.u32(entry + 8);
      compact.encoding = reader.u32(entry + 12);
      bool resolved = false;
      for (std::uint64_t r = 0; r < compactRelocCount; ++r) {
        const std::uint64_t base = compactRelocOffset + r * 8;
        if (reader.u32(base) != e * 32) continue;
        const std::uint32_t info = reader.u32(base + 4);
        if (((info >> 27) & 1) != 0) {
          throw LinkError("a __compact_unwind relocation must be local");
        }
        // A local relocation names a *section ordinal*, not a symbol: the
        // target is the section base plus the addend in the field. Reading the
        // field as a symbol index made entry 1 name section 3, which is what
        // `ld` reported as "points to section(3) with no content".
        if ((info & 0x00FFFFFF) != kMachOTextSectionOrdinal) {
          throw LinkError("a __compact_unwind entry does not point into __text");
        }
        compact.textOffset = static_cast<std::uint32_t>(reader.u64(entry));
        resolved = true;
        break;
      }
      if (!resolved) throw LinkError("a __compact_unwind entry has no relocation");
      object.compact.push_back(compact);
    }
  }
  for (const MachSymbol& symbol : object.symbols) {
    if (!symbol.defined && !symbol.name.empty() &&
        std::find(object.imports.begin(), object.imports.end(), symbol.name) ==
            object.imports.end()) {
      object.imports.push_back(symbol.name);
    }
  }
  return object;
}

}  // namespace

static void appendUleb(std::vector<std::uint8_t>& out, std::uint64_t value) {
  do {
    std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
    value >>= 7;
    if (value != 0) byte |= 0x80;
    out.push_back(byte);
  } while (value != 0);
}

std::uint32_t get32(const std::vector<std::uint8_t>& bytes, std::size_t offset) {
  return static_cast<std::uint32_t>(bytes[offset]) |
         (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
         (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
         (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

// `adrp x<rd>, <target>` for a known PC and absolute target: the page delta is
// split into the 2-bit `immlo` and the 19-bit `immhi`.
std::uint32_t arm64AdrpWord(int rd, std::uint64_t pc, std::uint64_t target) {
  const std::int64_t delta = static_cast<std::int64_t>((target & ~0xFFFull) - (pc & ~0xFFFull));
  const std::uint32_t pages = static_cast<std::uint32_t>(delta >> 12);
  const std::uint32_t immlo = pages & 0x3u;
  const std::uint32_t immhi = (pages >> 2) & 0x7FFFFu;
  return 0x90000000u | (immlo << 29) | (immhi << 5) | static_cast<std::uint32_t>(rd);
}

// `ldr x<rt>, [x<rn>, #off]` with the 12-bit scaled unsigned offset.
std::uint32_t arm64LdrWord(int rt, int rn, std::uint32_t off) {
  return 0xF9400000u | ((off / 8) << 10) | (static_cast<std::uint32_t>(rn) << 5) |
         static_cast<std::uint32_t>(rt);
}

// The export trie `LC_DYLD_INFO_ONLY` publishes (`dyld`'s `TrieNode`): a
// prefix-compressed tree of the exported names, one node per byte of the name.
// `dlsym` reads it and nothing else, so a library without one has no exports
// however complete its symbol table is. A node is
//
//   uleb128 terminalSize   // 0 when the node exports nothing
//   uleb128 flags          // EXPORT_SYMBOL_FLAGS_KIND_REGULAR
//   uleb128 address        // image-relative, so `__TEXT` at 0 makes it the offset
//   uint8   childCount
//   { char[] edge; uint8 0; uleb128 childOffset } * childCount
//
// A child offset is measured from the start of the trie and is itself
// ULEB128-encoded, so a node's size depends on where its children land. The
// layout therefore runs to a fixed point: assigning offsets in pre-order makes
// the sizes settle in two or three passes, because an offset only ever moves
// down as the encodings shrink.
struct ExportTrieNode {
  bool terminal = false;
  std::uint64_t address = 0;
  std::vector<std::pair<char, ExportTrieNode>> children;
  std::uint64_t offset = 0;
};

ExportTrieNode* trieChild(ExportTrieNode& node, char edge) {
  const auto find = [&node](char wanted) -> ExportTrieNode* {
    for (auto& child : node.children) {
      if (child.first == wanted) return &child.second;
    }
    return nullptr;
  };
  if (ExportTrieNode* existing = find(edge)) return existing;
  node.children.emplace_back(edge, ExportTrieNode{});
  // `dyld` walks the edges in the order they are written, so the sort has to
  // happen before the new node is looked up again: `back()` is the largest
  // edge, not the one just inserted.
  std::sort(node.children.begin(), node.children.end(),
            [](const std::pair<char, ExportTrieNode>& a, const std::pair<char, ExportTrieNode>& b) {
              return a.first < b.first;
            });
  return find(edge);
}

void insertExportName(ExportTrieNode& root, const std::string& name, std::uint64_t address) {
  ExportTrieNode* node = &root;
  for (char edge : name) node = trieChild(*node, edge);
  node->terminal = true;
  node->address = address;
}

std::uint32_t ulebSize(std::uint64_t value) {
  std::uint32_t size = 1;
  while (value >= 0x80) {
    value >>= 7;
    ++size;
  }
  return size;
}

std::uint32_t exportNodeSize(const ExportTrieNode& node) {
  std::uint32_t size = 1;  // the child count
  if (node.terminal) {
    const std::uint32_t terminal = ulebSize(0) + ulebSize(node.address);  // flags, address
    size += ulebSize(terminal) + terminal;
  } else {
    size += 1;  // terminalSize, which is zero
  }
  for (const auto& child : node.children) {
    size += 1 + 1 + ulebSize(child.second.offset);  // one-byte edge, NUL, offset
  }
  return size;
}

void layoutExportTrie(ExportTrieNode& node, std::uint64_t& cursor) {
  node.offset = cursor;
  cursor += exportNodeSize(node);
  for (auto& child : node.children) layoutExportTrie(child.second, cursor);
}

std::uint64_t exportTrieSize(const ExportTrieNode& node) {
  std::uint64_t size = exportNodeSize(node);
  for (const auto& child : node.children) size += exportTrieSize(child.second);
  return size;
}

void collectExportOffsets(const ExportTrieNode& node, std::vector<std::uint64_t>& out) {
  out.push_back(node.offset);
  for (const auto& child : node.children) collectExportOffsets(child.second, out);
}

void writeExportTrie(const ExportTrieNode& node, std::vector<std::uint8_t>& out) {
  if (node.terminal) {
    const std::uint32_t terminal = ulebSize(0) + ulebSize(node.address);
    appendUleb(out, terminal);
    appendUleb(out, 0);  // EXPORT_SYMBOL_FLAGS_KIND_REGULAR
    appendUleb(out, node.address);
  } else {
    out.push_back(0);
  }
  out.push_back(static_cast<std::uint8_t>(node.children.size()));
  for (const auto& child : node.children) {
    out.push_back(static_cast<std::uint8_t>(child.first));
    out.push_back(0);
    appendUleb(out, child.second.offset);
  }
  for (const auto& child : node.children) writeExportTrie(child.second, out);
}

std::vector<std::uint8_t> linkMachOExecutable(const std::vector<LinkInput>& inputs,
                                              const LinkOptions& options) {
  if (inputs.empty()) throw LinkError("no input objects");
  if (inputs.size() != 1) {
    throw LinkError("the Mach-O linker takes one object for now");
  }
  const bool arm64 = options.target.arch == Arch::Aarch64;
  const std::uint32_t minOs = arm64 ? kMacOs11_0 : kMacOs10_15;
  if ((options.target.arch != Arch::X86_64 && !arm64) || options.target.os != Os::MacOs) {
    throw LinkError("the Mach-O linker supports x86_64-macos-sysv and aarch64-macos-aapcs64 only");
  }
  const bool library = options.shared;
  // A dylib is mapped wherever `dyld` slides it, so its `__TEXT` starts at 0 and
  // every address in it is image-relative -- which is also the form the export
  // trie records. An executable keeps the fixed `0x100000000` base its
  // `__PAGEZERO` guard page is cut below.
  const std::uint64_t textVmaddr = library ? 0 : kTextVmaddr;
  const std::uint32_t stubSize = arm64 ? kStubSizeArm64 : kStubSizeX86;
  const MachObject object = parseMachObject(inputs[0]);
  const std::vector<std::string>& imports = object.imports;
  const bool hasConst = !object.rodata.empty();
  const bool hasImports = !imports.empty();
  const bool hasData = !object.data.empty();
  const bool hasUnwind = !object.compact.empty();
  const std::string dylinkerName = "/usr/lib/dyld";
  const std::string dylibName = "/usr/lib/libSystem.B.dylib";

  const std::uint32_t textSections =
      1u + (hasConst ? 1u : 0u) + (hasImports ? 1u : 0u) + (hasUnwind ? 1u : 0u);
  const std::uint32_t dataSections = (hasImports ? 1u : 0u) + (hasData ? 1u : 0u);
  const std::uint32_t dylinkerSize =
      static_cast<std::uint32_t>(alignUp(12 + dylinkerName.size() + 1, 8));
  const std::uint32_t dylibSize = static_cast<std::uint32_t>(alignUp(24 + dylibName.size() + 1, 8));
  // The install name a consumer records when it links against this library. The
  // writer keeps the bare file name, so `dlopen` finds it by the path it was
  // handed and a linked consumer records the name it was given.
  const std::string installName = options.soname.empty() ? "" : options.soname;
  const std::uint32_t idDylibSize =
      static_cast<std::uint32_t>(alignUp(24 + installName.size() + 1, 8));
  const std::uint32_t sizeofcmds = (library ? 0u : kSegmentCommandSize) +  // `__PAGEZERO`
                                   (kSegmentCommandSize + kSectionSize * textSections) +
                                   (kSegmentCommandSize + kSectionSize * dataSections) +
                                   kSegmentCommandSize +
                                   (library ? idDylibSize : 24 + dylinkerSize) + dylibSize + 24 +
                                   24 + 24 + 80 + 48 + 16 + kLinkeditDataCommandSize;

  // arm64 `adrLong` patched every `adrp`/`add` pair from section offsets, so
  // `__text` has to start on a 4 KiB boundary or each data reference lands one
  // page residue off. The ELF object declares `sh_addralign` 4096 for the same
  // reason; a Mach-O image linked from an object whose section is not page
  // aligned faults on its first global read.
  const std::uint64_t textAlignment = arm64 ? kPageSize : 16;
  const std::uint64_t textFileOffset = alignUp(kHeaderSize + sizeofcmds, textAlignment);
  const std::uint64_t constFileOffset =
      hasConst ? alignUp(textFileOffset + object.text.size(), 8) : 0;
  const std::uint64_t stubsFileOffset =
      hasImports ? alignUp(hasConst ? constFileOffset + object.rodata.size()
                                    : textFileOffset + object.text.size(),
                           8)
                 : 0;
  const std::uint64_t stubsSize = imports.size() * stubSize;
  const std::uint64_t gotSize = imports.size() * 8;
  const std::uint64_t textDataEnd = hasImports ? stubsFileOffset + stubsSize
                                    : hasConst ? constFileOffset + object.rodata.size()
                                               : textFileOffset + object.text.size();
  // `__unwind_info` (PHASE 10.3e.2): the output-only compact unwind table the
  // linker builds from `__compact_unwind`. One regular second-level page holds
  // every function and the index has that page plus a sentinel, so any address
  // in [0, end) selects it. A `functionOffset` is `__TEXT`-relative, i.e. the
  // file offset of `__text` plus the entry's offset (the image maps file 0 to
  // the `__TEXT` vmaddr).
  const std::uint64_t unwindFileOffset = hasUnwind ? alignUp(textDataEnd, 4) : 0;
  std::vector<std::uint8_t> unwindInfo;
  if (hasUnwind) {
    std::vector<MachCompact> entries = object.compact;
    std::sort(entries.begin(), entries.end(), [](const MachCompact& a, const MachCompact& b) {
      return a.textOffset < b.textOffset;
    });
    const std::uint32_t kHeader = 28;
    const std::uint32_t kIndexCount = 2;
    const std::uint32_t kPageOffset = kHeader + kIndexCount * 12;
    const std::uint32_t kPageHeader = 8;
    const std::uint32_t count = static_cast<std::uint32_t>(entries.size());
    unwindInfo.resize(kHeader);
    put32(unwindInfo, 0, 1);             // version
    put32(unwindInfo, 4, kHeader);       // commonEncodingsArraySectionOffset
    put32(unwindInfo, 8, 0);             // commonEncodingsArrayCount
    put32(unwindInfo, 12, kHeader);      // personalityArraySectionOffset
    put32(unwindInfo, 16, 0);            // personalityArrayCount
    put32(unwindInfo, 20, kHeader);      // indexSectionOffset
    put32(unwindInfo, 24, kIndexCount);  // indexCount
    unwindInfo.resize(kHeader + kIndexCount * 12);
    put32(unwindInfo, kHeader + 0, 0);            // first mapped address
    put32(unwindInfo, kHeader + 4, kPageOffset);  // secondLevelPagesSectionOffset
    put32(unwindInfo, kHeader + 8, 0);            // lsdaIndexArraySectionOffset
    std::uint64_t maxEnd = 0;
    for (const MachCompact& e : entries) {
      maxEnd = std::max<std::uint64_t>(
          maxEnd, static_cast<std::uint64_t>(textFileOffset) + e.textOffset + e.length);
    }
    put32(unwindInfo, kHeader + 12, static_cast<std::uint32_t>(maxEnd));  // sentinel
    put32(unwindInfo, kHeader + 16, 0);
    put32(unwindInfo, kHeader + 20, 0);
    unwindInfo.resize(kPageOffset + kPageHeader + count * 8);
    put32(unwindInfo, kPageOffset + 0, 2);            // UNWIND_SECOND_LEVEL_REGULAR
    put16(unwindInfo, kPageOffset + 4, kPageHeader);  // entryPageOffset
    put16(unwindInfo, kPageOffset + 6, static_cast<std::uint16_t>(count));
    for (std::uint32_t i = 0; i < count; ++i) {
      const std::size_t at = kPageOffset + kPageHeader + i * 8;
      put32(unwindInfo, at, static_cast<std::uint32_t>(textFileOffset + entries[i].textOffset));
      put32(unwindInfo, at + 4, entries[i].encoding);
    }
  }
  const std::uint64_t unwindSize = unwindInfo.size();
  const std::uint64_t segmentAlignment = arm64 ? kArm64SegmentAlignment : kPageSize;
  const std::uint64_t textFileSize =
      alignUp(hasUnwind ? unwindFileOffset + unwindSize : textDataEnd, segmentAlignment);
  const std::uint64_t dataFileOffset = textFileSize;
  // `__got` comes first (when there are imports), then the object's `__data`.
  const std::uint64_t dataSectionOffset = hasImports ? gotSize : 0;
  const std::uint64_t dataBytes = hasData ? object.data.size() : 0;
  const std::uint64_t dataFileSize =
      (hasImports || hasData) ? alignUp(dataSectionOffset + dataBytes, segmentAlignment) : 0;
  const std::uint64_t dataVmaddr = textVmaddr + textFileSize;
  const std::uint64_t dataSectionVmaddr = dataVmaddr + dataSectionOffset;
  const std::uint64_t linkeditFileOffset = dataFileOffset + dataFileSize;
  const std::uint64_t linkeditVmaddr = dataVmaddr + dataFileSize;

  std::vector<std::uint8_t> strtab(1, 0);
  const auto addName = [&](const std::string& name) -> std::uint32_t {
    const std::uint32_t offset = static_cast<std::uint32_t>(strtab.size());
    strtab.insert(strtab.end(), name.begin(), name.end());
    strtab.push_back(0);
    return offset;
  };
  struct Sym {
    std::uint32_t name;
    std::uint8_t type;
    std::uint8_t sect;
    std::uint16_t desc;
    std::uint64_t value;
  };
  std::vector<const MachSymbol*> locals;
  for (const MachSymbol& symbol : object.symbols) {
    if (symbol.defined && symbol.local && symbol.section == 1 && !symbol.name.empty()) {
      locals.push_back(&symbol);
    }
  }
  std::sort(locals.begin(), locals.end(),
            [](const MachSymbol* a, const MachSymbol* b) { return a->value < b->value; });
  std::vector<std::uint8_t> functionStarts;
  {
    std::uint64_t previous = 0;
    for (const MachSymbol* symbol : locals) {
      const std::uint64_t address = textFileOffset + symbol->value;
      appendUleb(functionStarts, address - previous);
      previous = address;
    }
    appendUleb(functionStarts, 0);
  }
  std::vector<Sym> symbols;
  symbols.push_back(Sym{0, 0, 0, 0, 0});
  for (const MachSymbol* symbol : locals) {
    symbols.push_back(Sym{addName("_" + symbol->name), kNSect, 1, 0,
                          textVmaddr + textFileOffset + symbol->value});
  }
  // The `export fn` names a library publishes, resolved to their image-relative
  // addresses once: the symbol table and the export trie have to agree, and a
  // name the object does not define is a caller bug rather than a library that
  // silently exports nothing.
  std::vector<std::pair<std::string, std::uint64_t>> libraryExports;
  for (const std::string& name : options.exports) {
    if (!library) break;
    const MachSymbol* found = nullptr;
    for (const MachSymbol& symbol : object.symbols) {
      if (symbol.defined && !symbol.local && symbol.name == name) {
        found = &symbol;
        break;
      }
    }
    if (found == nullptr) {
      throw LinkError("exported symbol '" + name + "' is not defined by the object");
    }
    libraryExports.emplace_back(name, textVmaddr + textFileOffset + found->value);
  }
  // An executable exports its entry point; a library exports those names. The
  // header symbol ld64 writes is `__mh_execute_header` for one and
  // `__mh_dylib_header` for the other.
  std::size_t externalDefined = 0;
  if (library) {
    symbols.push_back(Sym{addName("__mh_dylib_header"), kNExt | kNSect, 1, 0, textVmaddr});
    ++externalDefined;
    for (const auto& entry : libraryExports) {
      symbols.push_back(Sym{addName("_" + entry.first), kNExt | kNSect, 1, 0, entry.second});
      ++externalDefined;
    }
  } else {
    symbols.push_back(Sym{addName("__mh_execute_header"), kNExt | kNSect, 1, 0, textVmaddr});
    symbols.push_back(Sym{addName("_main"), kNExt | kNSect, 1, 0,
                          textVmaddr + textFileOffset + object.entryOffset});
    externalDefined = 2;
  }
  for (const std::string& import : imports) {
    symbols.push_back(Sym{addName("_" + import), kNExt | kNUndef, 0, 1, 0});
  }
  std::vector<std::uint8_t> symtab(symbols.size() * 16, 0);
  for (std::size_t i = 0; i < symbols.size(); ++i) {
    const std::size_t base = i * 16;
    put32(symtab, base, symbols[i].name);
    symtab[base + 4] = symbols[i].type;
    symtab[base + 5] = symbols[i].sect;
    put16(symtab, base + 6, symbols[i].desc);
    put64(symtab, base + 8, symbols[i].value);
  }

  std::vector<std::uint8_t> indirect(imports.size() * 8, 0);
  for (std::size_t i = 0; i < imports.size(); ++i) {
    const std::uint32_t symbolIndex = static_cast<std::uint32_t>(3 + locals.size() + i);
    put32(indirect, i * 4, symbolIndex);
    put32(indirect, (imports.size() + i) * 4, symbolIndex);
  }
  std::vector<std::uint8_t> bind;
  if (hasImports) {
    for (std::size_t i = 0; i < imports.size(); ++i) {
      bind.push_back(0x11);  // SET_DYLIB_ORDINAL_IMM, libSystem
      bind.push_back(0x40);  // SET_SYMBOL_TRAILING_FLAGS_IMM
      const std::string name = "_" + imports[i];
      bind.insert(bind.end(), name.begin(), name.end());
      bind.push_back(0);
      bind.push_back(0x51);  // SET_TYPE_IMM, BIND_TYPE_POINTER
      // SET_SEGMENT_AND_OFFSET_ULEB with segment index 2 (__PAGEZERO, __TEXT,
      // __DATA, __LINKEDIT -- see the segment() calls below). The opcode
      // carries the index in its low nibble; 0x32 is SET_DYLIB_SPECIAL_IMM and
      // would desynchronise the whole stream.
      bind.push_back(0x72);
      std::uint64_t value = i * 8;
      do {
        std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7F);
        value >>= 7;
        if (value != 0) byte |= 0x80;
        bind.push_back(byte);
      } while (value != 0);
      bind.push_back(0x90);  // DO_BIND
    }
    bind.push_back(0x00);  // DONE
  }

  std::vector<std::uint8_t> text = object.text;
  std::unordered_map<std::string, std::size_t> importIndex;
  for (std::size_t i = 0; i < imports.size(); ++i) importIndex.emplace(imports[i], i);
  std::unordered_map<std::string, const MachSymbol*> definedSymbols;
  for (const MachSymbol& symbol : object.symbols) {
    if (symbol.defined && !symbol.name.empty()) {
      definedSymbols.emplace(symbol.name, &symbol);
    }
  }
  for (const MachReloc& reloc : object.relocs) {
    // An x86-64 object has no absolute relocation: its data references are
    // PC-relative. arm64 does (`UNSIGNED` is an eight-byte pointer and
    // `PAGEOFF12` is the second half of an `adrp` pair), so the arm64 switch
    // below is what decides which types it knows.
    if (!reloc.pcrel && !arm64) {
      throw LinkError("the Mach-O linker does not support absolute relocations yet: '" +
                      reloc.symbol + "'");
    }
    std::uint64_t target = 0;
    const auto defined = definedSymbols.find(reloc.symbol);
    if (defined != definedSymbols.end()) {
      const MachSymbol& symbol = *defined->second;
      if (symbol.section == 1) {
        target = textVmaddr + textFileOffset + symbol.value;
      } else if (symbol.section == 2 && hasConst) {
        target = textVmaddr + textFileOffset + symbol.value;
      } else if (symbol.section == object.dataSection && hasData) {
        target = dataSectionVmaddr + symbol.value;
      } else {
        throw LinkError("a Mach-O relocation names '" + reloc.symbol +
                        "', which is not in __text, __const or __data");
      }
    } else {
      const auto found = importIndex.find(reloc.symbol);
      if (found == importIndex.end()) {
        throw LinkError("unresolved Mach-O symbol '" + reloc.symbol + "'");
      }
      // A call reaches the import through __stubs; a data reference reaches the
      // non-lazy symbol pointer in __got, exactly like a C compiler's own
      // Mach-O object.
      target = reloc.branch ? textVmaddr + stubsFileOffset + found->second * stubSize
                            : dataVmaddr + found->second * 8;
    }
    const std::uint64_t field = textVmaddr + textFileOffset + reloc.address;
    if (arm64) {
      if (reloc.type == 2) {  // ARM64_RELOC_BRANCH26
        const std::int64_t delta =
            static_cast<std::int64_t>(target) - static_cast<std::int64_t>(field);
        if (delta % 4 != 0) {
          throw LinkError("an arm64 branch target is not 4-byte aligned");
        }
        const std::uint32_t imm26 = static_cast<std::uint32_t>(delta / 4) & 0x03FFFFFFu;
        put32(text, reloc.address, (get32(text, reloc.address) & 0xFC000000u) | imm26);
      } else if (reloc.type == 0) {  // ARM64_RELOC_UNSIGNED
        if (library) {
          // A dylib is slid, so an absolute word in it needs a rebase opcode
          // and the writer emits none: refuse instead of writing an image that
          // faults the moment dyld moves it.
          throw LinkError("a Mach-O shared library cannot carry the absolute pointer '" +
                          reloc.symbol + "' yet: it would need a rebase entry");
        }
        if (reloc.address + 8 > text.size()) {
          throw LinkError("an arm64 absolute relocation runs past __text");
        }
        put64(text, reloc.address, target);
      } else if (reloc.type == 3) {  // ARM64_RELOC_PAGE21 (`adrp`)
        // The page delta, in 4 KiB pages, split into immlo (bits 1-0) and
        // immhi (bits 20-2). The field carries no addend: an `adrp` names the
        // page of the target, and the offset inside it is the `PAGEOFF12`
        // half's own.
        const std::int64_t pageDelta = static_cast<std::int64_t>(target & ~0xFFFull) -
                                       static_cast<std::int64_t>(field & ~0xFFFull);
        const std::int64_t pages = pageDelta >> 12;
        if (pages < -(1 << 20) || pages >= (1 << 20)) {
          throw LinkError("an arm64 adrp target is out of range");
        }
        const std::uint32_t imm = static_cast<std::uint32_t>(pages);
        const std::uint32_t word = get32(text, reloc.address);
        put32(text, reloc.address,
              (word & 0x9F00001Fu) | ((imm & 3u) << 29) | (((imm >> 2) & 0x7FFFFu) << 5));
      } else if (reloc.type == 4) {  // ARM64_RELOC_PAGEOFF12 (`add`/`ldr`)
        // `imm12` is the offset inside the page. A load or store scales it by
        // the access size it encodes (bits 31-30), an `add`/`sub` immediate
        // does not: `add x0, x0, #N` and `ldr x1, [x0, #N]` share the field
        // position and not the unit.
        const std::uint32_t word = get32(text, reloc.address);
        std::uint32_t offset = static_cast<std::uint32_t>(target & 0xFFFu);
        const bool loadStore = (word & 0x3B000000u) == 0x39000000u;
        if (loadStore) {
          offset >>= (word >> 30) & 3u;
        }
        put32(text, reloc.address, (word & 0xFFC003FFu) | ((offset & 0xFFFu) << 10));
      } else {
        throw LinkError("the arm64 linker does not support relocation type " +
                        std::to_string(reloc.type) + " yet");
      }
    } else {
      // Mach-O carries the addend in the field, so a reference into the middle
      // of a section (`__data + offset`) resolves without a second symbol.
      const std::uint32_t addend = get32(text, reloc.address);
      const std::int32_t displacement = static_cast<std::int32_t>(target + addend - (field + 4));
      put32(text, reloc.address, static_cast<std::uint32_t>(displacement));
    }
  }
  std::vector<std::uint8_t> stubs(stubsSize, 0);
  for (std::size_t i = 0; i < imports.size(); ++i) {
    const std::uint64_t stub = textVmaddr + stubsFileOffset + i * stubSize;
    const std::uint64_t slot = dataVmaddr + i * 8;
    if (arm64) {
      // adrp x16, slot@PAGE; ldr x16, [x16, slot@PAGEOFF]; br x16
      put32(stubs, i * stubSize, arm64AdrpWord(16, stub, slot));
      put32(stubs, i * stubSize + 4,
            arm64LdrWord(16, 16, static_cast<std::uint32_t>(slot & 0xFFFu)));
      put32(stubs, i * stubSize + 8, kArm64BrX16);
    } else {
      const std::int32_t displacement = static_cast<std::int32_t>(slot - (stub + stubSize));
      stubs[i * stubSize] = 0xFF;
      stubs[i * stubSize + 1] = 0x25;
      put32(stubs, i * stubSize + 2, static_cast<std::uint32_t>(displacement));
    }
  }
  const std::vector<std::uint8_t> got(gotSize, 0);
  // The export trie is what `dlsym` reads, so a library without one exports
  // nothing however complete its symbol table is. The names are the mangled
  // ones (`_add`), exactly as `ld64` writes them; `dlsym` adds the underscore a
  // C consumer does not spell.
  std::vector<std::uint8_t> exportTrie;
  if (library) {
    ExportTrieNode root;
    insertExportName(root, "__mh_dylib_header", 0);
    for (const auto& entry : libraryExports) {
      insertExportName(root, "_" + entry.first, entry.second);
    }
    std::vector<std::uint64_t> previous;
    for (int pass = 0; pass < 16; ++pass) {
      std::uint64_t cursor = 0;
      layoutExportTrie(root, cursor);
      std::vector<std::uint64_t> current;
      collectExportOffsets(root, current);
      if (current == previous && cursor == exportTrieSize(root)) break;
      previous = std::move(current);
      if (pass == 15) {
        throw LinkError("internal: the export trie layout did not settle");
      }
    }
    writeExportTrie(root, exportTrie);
    if (exportTrie.size() != exportTrieSize(root)) {
      throw LinkError("internal: the export trie size moved between layout and emission");
    }
  }
  const std::uint64_t symoff = linkeditFileOffset;
  const std::uint64_t stroff = symoff + symtab.size();
  const std::uint64_t indirectsymoff = stroff + strtab.size();
  const std::uint64_t bindoff = indirectsymoff + indirect.size();
  // The signature is the tail of __LINKEDIT, and its offset is also the
  // CodeDirectory's `codeLimit`: it begins after every table it describes, so
  // the offset is known before the signature is built and the slot count
  // follows from it. That is the fixed point, and it settles in one step
  // because nothing below the signature depends on its size.
  const std::uint64_t exportTrieOffset = bindoff + bind.size();
  const std::uint64_t functionStartsOffset = exportTrieOffset + exportTrie.size();
  const std::uint64_t signatureOffset =
      codesign::alignSignatureOffset(functionStartsOffset + functionStarts.size());
  const std::uint32_t signatureSlots = codesign::codeSlots(signatureOffset);
  const std::uint64_t signatureBytes =
      codesign::signatureSize(kSignatureIdentifier, signatureSlots);
  const std::uint64_t linkeditSize = signatureOffset + signatureBytes - linkeditFileOffset;
  const std::uint64_t linkeditVmsize = alignUp(linkeditSize, segmentAlignment);

  std::vector<std::uint8_t> out(static_cast<std::size_t>(signatureOffset + signatureBytes), 0);
  put32(out, 0, kMagic64);
  put32(out, 4, arm64 ? kCpuArm64 : kCpuX86_64);
  put32(out, 8, arm64 ? kCpuSubtypeArm64All : kCpuSubtypeX86_64All);
  put32(out, 12, library ? kFileTypeDylib : kFileTypeExecute);
  // An executable carries `__PAGEZERO`, `LC_MAIN` and `LC_LOAD_DYLINKER`; a
  // library replaces the last two with its `LC_ID_DYLIB` and has no guard page.
  put32(out, 16, library ? 12 : 14);  // ncmds
  put32(out, 20, sizeofcmds);
  put32(out, 24, arm64 ? kMhArm64Flags : kMhFlags);
  put32(out, 28, 0);
  const auto writeName = [&](std::size_t offset, const std::string& name, std::size_t width) {
    for (std::size_t i = 0; i < width; ++i) {
      out[offset + i] = i < name.size() ? static_cast<std::uint8_t>(name[i]) : 0;
    }
  };
  std::size_t cmd = kHeaderSize;
  const auto segment = [&](const std::string& name, std::uint64_t vmaddr, std::uint64_t vmsize,
                           std::uint64_t fileoff, std::uint64_t filesize, std::uint32_t maxprot,
                           std::uint32_t initprot, std::uint32_t nsects) {
    const std::size_t base = cmd;
    put32(out, base, kSegment64);
    put32(out, base + 4, kSegmentCommandSize + kSectionSize * nsects);
    writeName(base + 8, name, 16);
    put64(out, base + 24, vmaddr);
    put64(out, base + 32, vmsize);
    put64(out, base + 40, fileoff);
    put64(out, base + 48, filesize);
    put32(out, base + 56, maxprot);
    put32(out, base + 60, initprot);
    put32(out, base + 64, nsects);
    put32(out, base + 68, 0);
    cmd += kSegmentCommandSize + kSectionSize * nsects;
    return base;
  };
  if (!library) segment("__PAGEZERO", 0, 0x100000000ull, 0, 0, 0, 0, 0);
  const std::size_t textCommand =
      segment("__TEXT", textVmaddr, textFileSize, 0, textFileSize, 5, 5, textSections);
  std::size_t section = textCommand + kSegmentCommandSize;
  const auto writeSection = [&](const std::string& name, const std::string& seg, std::uint64_t addr,
                                std::uint64_t size, std::uint32_t offset, std::uint32_t align,
                                std::uint32_t flags, std::uint32_t reserved1,
                                std::uint32_t reserved2) {
    writeName(section, name, 16);
    writeName(section + 16, seg, 16);
    put64(out, section + 32, addr);
    put64(out, section + 40, size);
    put32(out, section + 48, offset);
    put32(out, section + 52, align);
    put32(out, section + 56, 0);
    put32(out, section + 60, 0);
    put32(out, section + 64, flags);
    put32(out, section + 68, reserved1);
    put32(out, section + 72, reserved2);
    put32(out, section + 76, 0);
    section += kSectionSize;
  };
  writeSection("__text", "__TEXT", textVmaddr + textFileOffset, object.text.size(),
               static_cast<std::uint32_t>(textFileOffset), arm64 ? 12 : 4, kTextAttributes, 0, 0);
  if (hasConst) {
    writeSection("__const", "__TEXT", textVmaddr + constFileOffset, object.rodata.size(),
                 static_cast<std::uint32_t>(constFileOffset), 3, 0, 0, 0);
  }
  if (hasImports) {
    // `reserved1` of a stub section is the index of its first entry in the
    // indirect symbol table, which starts with the stub block, so it is 0.
    // `reserved2` is the stub's stride, which dyld needs to walk the section.
    writeSection("__stubs", "__TEXT", textVmaddr + stubsFileOffset, stubsSize,
                 static_cast<std::uint32_t>(stubsFileOffset), 1,
                 kSectionTypeSymbolStubs | kSectionAttributesPureInstructions |
                     kSectionAttributesSomeInstructions,
                 0, stubSize);
  }
  if (hasUnwind) {
    writeSection("__unwind_info", "__TEXT", textVmaddr + unwindFileOffset, unwindSize,
                 static_cast<std::uint32_t>(unwindFileOffset), 2, 0, 0, 0);
  }
  const std::size_t dataCommand =
      segment("__DATA", dataVmaddr, dataFileSize, dataFileOffset, dataFileSize, 3, 3, dataSections);
  section = dataCommand + kSegmentCommandSize;
  if (hasData) {
    writeSection("__data", "__DATA", dataSectionVmaddr, dataBytes,
                 static_cast<std::uint32_t>(dataFileOffset + dataSectionOffset), 3, 0, 0, 0);
  }
  if (hasImports) {
    // `__got` follows `__stubs` in the indirect symbol table: the first
    // `imports.size()` entries describe the stubs, the next block the GOT
    // pointers. `reserved1` is the index of the section's first entry, so it is
    // `imports.size()`, not 0 -- 0 would name the stub block.
    writeSection("__got", "__DATA", dataVmaddr, gotSize, static_cast<std::uint32_t>(dataFileOffset),
                 3, kSectionTypeNonLazySymbolPointers, static_cast<std::uint32_t>(imports.size()),
                 0);
  }
  segment("__LINKEDIT", linkeditVmaddr, linkeditVmsize, linkeditFileOffset, linkeditSize, 1, 1, 0);

  if (library) {
    // The install name: what a consumer that links against this library records
    // and what `dlopen` reports. The version pair is the one ld64 writes when
    // none was asked for.
    put32(out, cmd, kIdDylib);
    put32(out, cmd + 4, idDylibSize);
    put32(out, cmd + 8, 24);
    put32(out, cmd + 12, 0);        // timestamp
    put32(out, cmd + 16, 0x10000);  // current version
    put32(out, cmd + 20, 0x10000);  // compatibility version
    writeName(cmd + 24, installName, installName.size() + 1);
    cmd += idDylibSize;
  } else {
    put32(out, cmd, kMain);
    put32(out, cmd + 4, 24);
    put64(out, cmd + 8, textFileOffset + object.entryOffset);
    put64(out, cmd + 16, 0);
    cmd += 24;
    put32(out, cmd, kLoadDylinker);
    put32(out, cmd + 4, dylinkerSize);
    put32(out, cmd + 8, 12);
    writeName(cmd + 12, dylinkerName, dylinkerName.size() + 1);
    cmd += dylinkerSize;
  }
  put32(out, cmd, kLoadDylib);
  put32(out, cmd + 4, dylibSize);
  put32(out, cmd + 8, 24);
  put32(out, cmd + 12, 0);
  put32(out, cmd + 16, 0x10000);
  put32(out, cmd + 20, 0x10000);
  writeName(cmd + 24, dylibName, dylibName.size() + 1);
  cmd += dylibSize;
  put32(out, cmd, kUuid);
  put32(out, cmd + 4, 24);
  const std::uint8_t uuid[16] = {0x4f, 0x53, 0x4b, 0x45, 0x4c, 0x2d, 0x4d, 0x41,
                                 0x43, 0x4f, 0x53, 0x2d, 0x31, 0x30, 0x33, 0x64};
  std::memcpy(out.data() + cmd + 8, uuid, 16);
  cmd += 24;
  put32(out, cmd, kBuildVersion);
  put32(out, cmd + 4, 24);
  put32(out, cmd + 8, kPlatformMacOs);
  put32(out, cmd + 12, minOs);
  put32(out, cmd + 16, minOs);
  put32(out, cmd + 20, 0);
  cmd += 24;
  put32(out, cmd, kSymtab);
  put32(out, cmd + 4, 24);
  put32(out, cmd + 8, static_cast<std::uint32_t>(symoff));
  put32(out, cmd + 12, static_cast<std::uint32_t>(symbols.size()));
  put32(out, cmd + 16, static_cast<std::uint32_t>(stroff));
  put32(out, cmd + 20, static_cast<std::uint32_t>(strtab.size()));
  cmd += 24;
  put32(out, cmd, kDysymtab);
  put32(out, cmd + 4, 80);
  put32(out, cmd + 8, 1);                                               // ilocalsym
  put32(out, cmd + 12, static_cast<std::uint32_t>(locals.size()));      // nlocalsym
  put32(out, cmd + 16, static_cast<std::uint32_t>(1 + locals.size()));  // iextdefsym
  put32(out, cmd + 20, static_cast<std::uint32_t>(externalDefined));    // nextdefsym
  put32(out, cmd + 24,
        static_cast<std::uint32_t>(1 + locals.size() + externalDefined));  // iundefsym
  put32(out, cmd + 28, static_cast<std::uint32_t>(imports.size()));
  put32(out, cmd + 32, 0);
  put32(out, cmd + 36, 0);
  put32(out, cmd + 40, 0);
  put32(out, cmd + 44, 0);
  put32(out, cmd + 48, 0);
  put32(out, cmd + 52, 0);
  put32(out, cmd + 56, static_cast<std::uint32_t>(indirectsymoff));
  put32(out, cmd + 60, static_cast<std::uint32_t>(imports.size() * 2));
  put32(out, cmd + 64, 0);
  put32(out, cmd + 68, 0);
  put32(out, cmd + 72, 0);
  put32(out, cmd + 76, 0);
  cmd += 80;
  put32(out, cmd, kDyldInfoOnly);
  put32(out, cmd + 4, 48);
  put32(out, cmd + 8, 0);
  put32(out, cmd + 12, 0);
  put32(out, cmd + 16, static_cast<std::uint32_t>(bindoff));
  put32(out, cmd + 20, static_cast<std::uint32_t>(bind.size()));
  put32(out, cmd + 24, 0);
  put32(out, cmd + 28, 0);
  put32(out, cmd + 32, 0);
  put32(out, cmd + 36, 0);
  put32(out, cmd + 40, static_cast<std::uint32_t>(exportTrieOffset));   // export_off
  put32(out, cmd + 44, static_cast<std::uint32_t>(exportTrie.size()));  // export_size
  cmd += 48;
  put32(out, cmd, kLcFunctionStarts);
  put32(out, cmd + 4, 16);
  put32(out, cmd + 8, static_cast<std::uint32_t>(functionStartsOffset));
  put32(out, cmd + 12, static_cast<std::uint32_t>(functionStarts.size()));
  cmd += 16;
  put32(out, cmd, kCodeSignature);
  put32(out, cmd + 4, kLinkeditDataCommandSize);
  put32(out, cmd + 8, static_cast<std::uint32_t>(signatureOffset));
  put32(out, cmd + 12, static_cast<std::uint32_t>(signatureBytes));
  cmd += kLinkeditDataCommandSize;

  std::memcpy(out.data() + textFileOffset, text.data(), text.size());
  if (hasConst)
    std::memcpy(out.data() + constFileOffset, object.rodata.data(), object.rodata.size());
  if (hasImports) std::memcpy(out.data() + stubsFileOffset, stubs.data(), stubs.size());
  if (hasUnwind) std::memcpy(out.data() + unwindFileOffset, unwindInfo.data(), unwindInfo.size());
  if (hasImports) std::memcpy(out.data() + dataFileOffset, got.data(), got.size());
  if (hasData) {
    std::memcpy(out.data() + dataFileOffset + dataSectionOffset, object.data.data(),
                object.data.size());
  }
  std::memcpy(out.data() + symoff, symtab.data(), symtab.size());
  std::memcpy(out.data() + stroff, strtab.data(), strtab.size());
  if (!indirect.empty()) std::memcpy(out.data() + indirectsymoff, indirect.data(), indirect.size());
  if (!bind.empty()) std::memcpy(out.data() + bindoff, bind.data(), bind.size());
  if (!exportTrie.empty()) {
    std::memcpy(out.data() + exportTrieOffset, exportTrie.data(), exportTrie.size());
  }
  std::memcpy(out.data() + functionStartsOffset, functionStarts.data(), functionStarts.size());

  // The header, every load command and every table above are final, so the
  // pages can be hashed. `code` is the image up to the signature, with its
  // `LC_CODE_SIGNATURE` fields already written: they were derivable before the
  // hash, so no field has to be zeroed or patched afterwards.
  const std::vector<std::uint8_t> code(out.begin(), out.begin() + signatureOffset);
  // The main executable starts at the beginning of __TEXT and spans the same
  // pages; the kernel reads the entry point from these on arm64.
  // Only a main executable carries an exec segment: a dylib has no entry point
  // for the kernel to read out of it.
  const std::vector<std::uint8_t> signature =
      library ? codesign::adHocSignature(code, kSignatureIdentifier, 0, 0, 0)
              : codesign::adHocSignature(code, kSignatureIdentifier, 0, textFileSize,
                                         codesign::kExecSegMainBinary);
  if (signature.size() != signatureBytes) {
    throw LinkError("internal: the signature size moved between layout and emission");
  }
  std::memcpy(out.data() + signatureOffset, signature.data(), signature.size());
  return out;
}

std::vector<std::uint8_t> linkRelocatableMachO(const std::vector<LinkInput>& inputs,
                                               const LinkOptions& options) {
  if (inputs.empty()) throw LinkError("no input objects");
  if (options.target.os != Os::MacOs ||
      (options.target.arch != Arch::X86_64 && options.target.arch != Arch::Aarch64)) {
    throw LinkError(
        "the Mach-O relocatable link supports x86_64-macos-sysv and "
        "aarch64-macos-aapcs64 only");
  }
  // The merge is arch-agnostic: it copies each object's text and rodata,
  // renumbers the symbols and re-emits every relocation with the type, the
  // pcrel bit and the length the input carried, so an arm64 `BRANCH26`,
  // `PAGE21`/`PAGEOFF12` pair or `UNSIGNED` word survives unchanged. Only the
  // header's CPU fields name the arch.
  const bool arm64 = options.target.arch == Arch::Aarch64;
  const std::uint32_t minOs = arm64 ? kMacOs11_0 : kMacOs10_15;
  std::vector<MachObject> objects;
  objects.reserve(inputs.size());
  for (const LinkInput& input : inputs) {
    objects.push_back(parseMachObject(input));
  }

  std::uint64_t textSize = 0;
  std::uint64_t constSize = 0;
  std::uint64_t dataSize = 0;
  const std::uint64_t textAlignment = arm64 ? 4096u : 16u;
  for (MachObject& object : objects) {
    object.textOffset = alignUp(textSize, textAlignment);
    textSize = object.textOffset + object.text.size();
    object.rodataOffset = alignUp(constSize, 8);
    constSize = object.rodataOffset + object.rodata.size();
    object.dataOffset = alignUp(dataSize, 8);
    dataSize = object.dataOffset + object.data.size();
  }
  std::vector<std::uint8_t> text(static_cast<std::size_t>(textSize), 0);
  std::vector<std::uint8_t> rodata(static_cast<std::size_t>(constSize), 0);
  std::vector<std::uint8_t> data(static_cast<std::size_t>(dataSize), 0);
  for (const MachObject& object : objects) {
    std::copy(object.text.begin(), object.text.end(),
              text.begin() + static_cast<std::ptrdiff_t>(object.textOffset));
    std::copy(object.rodata.begin(), object.rodata.end(),
              rodata.begin() + static_cast<std::ptrdiff_t>(object.rodataOffset));
    std::copy(object.data.begin(), object.data.end(),
              data.begin() + static_cast<std::ptrdiff_t>(object.dataOffset));
  }
  // Every object names its own block with the same local `oskel_data` symbol,
  // so the merge renames one per object; a reference resolves through the name
  // of the object that made it.
  std::vector<std::string> dataSymbolName(objects.size());
  for (std::size_t i = 0; i < objects.size(); ++i) {
    if (!objects[i].data.empty()) dataSymbolName[i] = "oskel_data$" + std::to_string(i);
  }

  struct OutSymbol {
    std::string name;
    bool defined = false;
    bool local = false;
    std::uint8_t section = 0;
    std::uint64_t value = 0;
  };
  std::vector<OutSymbol> symbols;
  symbols.push_back(OutSymbol{});
  std::unordered_map<std::string, std::uint32_t> definedIndex;
  const bool hasConst = constSize != 0;
  const bool hasData = dataSize != 0;
  const std::uint64_t constBase = hasConst ? alignUp(textSize, 8) : 0;
  const std::uint64_t dataBase = hasData ? alignUp(constBase + constSize, 8) : 0;
  const std::uint8_t dataSection = static_cast<std::uint8_t>(1 + (hasConst ? 1 : 0) + 1);
  for (std::size_t i = 0; i < objects.size(); ++i) {
    const MachObject& object = objects[i];
    for (const MachSymbol& symbol : object.symbols) {
      if (!symbol.defined || symbol.name.empty()) continue;
      std::string name = symbol.name;
      std::uint64_t value = 0;
      std::uint8_t section = symbol.section;
      // The object's own `__data` ordinal is checked before the `__const` one:
      // an object with no `__const` has `__data` at section 2 as well.
      if (symbol.section == 1) {
        value = object.textOffset + symbol.value;
      } else if (symbol.section == object.dataSection && hasData) {
        name = dataSymbolName[i];
        value = dataBase + object.dataOffset + symbol.value;
        section = dataSection;
      } else if (symbol.section == 2) {
        value = constBase + object.rodataOffset + symbol.value;
      } else {
        throw LinkError("'" + symbol.name + "' is not in __text, __const or __data");
      }
      if (definedIndex.count(name) != 0) {
        throw LinkError("duplicate Mach-O symbol '" + name + "'");
      }
      definedIndex.emplace(name, static_cast<std::uint32_t>(symbols.size()));
      symbols.push_back(OutSymbol{name, true, symbol.local, section, value});
    }
  }
  std::unordered_map<std::string, std::uint32_t> undefinedIndex;
  for (const MachObject& object : objects) {
    for (const MachSymbol& symbol : object.symbols) {
      if (symbol.defined || symbol.name.empty()) continue;
      if (definedIndex.count(symbol.name) != 0 || undefinedIndex.count(symbol.name) != 0) {
        continue;
      }
      undefinedIndex.emplace(symbol.name, static_cast<std::uint32_t>(symbols.size()));
      symbols.push_back(OutSymbol{symbol.name, false, false, 0, 0});
    }
  }

  const auto push8 = [](std::vector<std::uint8_t>& out, std::uint8_t value) {
    out.push_back(value);
  };
  const auto push16 = [](std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
  };
  const auto push32 = [](std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  };
  const auto push64 = [](std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  };

  std::vector<std::uint8_t> relocs;
  for (std::size_t i = 0; i < objects.size(); ++i) {
    const MachObject& object = objects[i];
    for (const MachReloc& reloc : object.relocs) {
      std::uint32_t index = 0;
      const std::string& lookup = reloc.symbol == "oskel_data" && !dataSymbolName[i].empty()
                                      ? dataSymbolName[i]
                                      : reloc.symbol;
      const auto defined = definedIndex.find(lookup);
      if (defined != definedIndex.end()) {
        index = defined->second;
      } else {
        const auto undefined = undefinedIndex.find(lookup);
        if (undefined == undefinedIndex.end()) {
          throw LinkError("unresolved Mach-O symbol '" + reloc.symbol + "'");
        }
        index = undefined->second;
      }
      push32(relocs, static_cast<std::uint32_t>(object.textOffset + reloc.address));
      const std::uint32_t word = index | (reloc.pcrel ? (1u << 24) : 0u) |
                                 (static_cast<std::uint32_t>(reloc.length) << 25) | (1u << 27) |
                                 (static_cast<std::uint32_t>(reloc.type) << 28);
      push32(relocs, word);
    }
  }

  std::vector<std::uint8_t> strtab(1, 0);
  std::vector<std::uint8_t> symtab;
  for (const OutSymbol& symbol : symbols) {
    std::uint32_t nameOffset = 0;
    if (!symbol.name.empty()) {
      nameOffset = static_cast<std::uint32_t>(strtab.size());
      strtab.push_back('_');  // Mach-O external names carry the C underscore
      strtab.insert(strtab.end(), symbol.name.begin(), symbol.name.end());
      strtab.push_back(0);
    }
    push32(symtab, nameOffset);
    push8(symtab, static_cast<std::uint8_t>(symbol.defined ? (kNSect | (symbol.local ? 0 : kNExt))
                                                           : (kNUndef | kNExt)));
    push8(symtab, symbol.defined ? symbol.section : 0);
    push16(symtab, 0);
    push64(symtab, symbol.value);
  }

  const std::uint32_t sectionCount = 1u + (hasConst ? 1u : 0u) + (hasData ? 1u : 0u);
  const std::uint32_t segmentCommandSize = 72u + 80u * sectionCount;
  const std::uint32_t sizeofcmds = segmentCommandSize + 24u + 24u;
  const std::uint64_t textFileOffset = alignUp(32u + sizeofcmds, textAlignment);
  const std::uint64_t constFileOffset = hasConst ? alignUp(textFileOffset + textSize, 8) : 0;
  const std::uint64_t dataFileOffset =
      hasData ? alignUp((hasConst ? constFileOffset + constSize : textFileOffset + textSize), 8)
              : 0;
  const std::uint64_t sectionEnd =
      hasData ? dataFileOffset + dataSize
              : (hasConst ? constFileOffset + constSize : textFileOffset + textSize);
  const std::uint64_t relocOffset = alignUp(sectionEnd, 8);
  const std::uint64_t symtabOffset = alignUp(relocOffset + relocs.size(), 8);
  const std::uint64_t strtabOffset = symtabOffset + symtab.size();
  const std::uint64_t sectionBytes = sectionEnd - textFileOffset;

  std::vector<std::uint8_t> out;
  out.reserve(static_cast<std::size_t>(strtabOffset + strtab.size()));
  push32(out, kMagic64);
  push32(out, arm64 ? kCpuArm64 : kCpuX86_64);
  push32(out, arm64 ? kCpuSubtypeArm64All : kCpuSubtypeX86_64All);
  push32(out, kFileTypeObject);
  push32(out, 3);  // segment, build version, symtab
  push32(out, sizeofcmds);
  push32(out, 0x2000);  // MH_SUBSECTIONS_VIA_SYMBOLS
  push32(out, 0);

  push32(out, kSegment64);
  push32(out, segmentCommandSize);
  appendFixedName(out, "", 16);
  push64(out, 0);  // vmaddr
  push64(out, sectionBytes);
  push64(out, textFileOffset);
  push64(out, sectionBytes);
  push32(out, 7);
  push32(out, 7);
  push32(out, sectionCount);
  push32(out, 0);

  appendFixedName(out, "__text", 16);
  appendFixedName(out, "__TEXT", 16);
  push64(out, 0);
  push64(out, textSize);
  push32(out, static_cast<std::uint32_t>(textFileOffset));
  push32(out, arm64 ? 12 : 4);
  push32(out, static_cast<std::uint32_t>(relocOffset));
  push32(out, static_cast<std::uint32_t>(relocs.size() / 8));
  push32(out, kTextAttributes);
  push32(out, 0);
  push32(out, 0);
  push32(out, 0);

  if (hasConst) {
    appendFixedName(out, "__const", 16);
    appendFixedName(out, "__TEXT", 16);
    push64(out, constFileOffset - textFileOffset);
    push64(out, constSize);
    push32(out, static_cast<std::uint32_t>(constFileOffset));
    push32(out, 3);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
  }

  if (hasData) {
    appendFixedName(out, "__data", 16);
    appendFixedName(out, "__DATA", 16);
    push64(out, dataFileOffset - textFileOffset);
    push64(out, dataSize);
    push32(out, static_cast<std::uint32_t>(dataFileOffset));
    push32(out, 3);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
    push32(out, 0);
  }

  push32(out, kBuildVersion);
  push32(out, 24);
  push32(out, kPlatformMacOs);
  push32(out, minOs);
  push32(out, minOs);
  push32(out, 0);

  push32(out, kSymtab);
  push32(out, 24);
  push32(out, static_cast<std::uint32_t>(symtabOffset));
  push32(out, static_cast<std::uint32_t>(symbols.size()));
  push32(out, static_cast<std::uint32_t>(strtabOffset));
  push32(out, static_cast<std::uint32_t>(strtab.size()));

  padTo(out, textAlignment);
  if (out.size() != textFileOffset) {
    throw std::logic_error("native/macho: internal error, relocatable header size mismatch");
  }
  out.insert(out.end(), text.begin(), text.end());
  padTo(out, 8);
  out.insert(out.end(), rodata.begin(), rodata.end());
  padTo(out, 8);
  out.insert(out.end(), data.begin(), data.end());
  padTo(out, 8);
  out.insert(out.end(), relocs.begin(), relocs.end());
  padTo(out, 8);
  out.insert(out.end(), symtab.begin(), symtab.end());
  out.insert(out.end(), strtab.begin(), strtab.end());
  return out;
}
