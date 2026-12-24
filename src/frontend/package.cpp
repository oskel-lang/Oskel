#include "package.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace oskel::package {
namespace {

constexpr std::uint32_t kLocal = 0x04034B50;
constexpr std::uint32_t kCentral = 0x02014B50;
constexpr std::uint32_t kEnd = 0x06054B50;
constexpr std::uint16_t kVersion = 20;
constexpr std::uint16_t kDosDate = 0x0021;

std::uint32_t crc32(const std::string& data) {
  static const std::array<std::uint32_t, 256> table = [] {
    std::array<std::uint32_t, 256> values{};
    for (std::uint32_t i = 0; i < values.size(); ++i) {
      std::uint32_t value = i;
      for (int bit = 0; bit < 8; ++bit) {
        value = (value & 1) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
      }
      values[i] = value;
    }
    return values;
  }();
  std::uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) {
    crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

void put16(std::string& out, std::uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void put32(std::string& out, std::uint32_t value) {
  out.push_back(static_cast<char>(value & 0xFF));
  out.push_back(static_cast<char>((value >> 8) & 0xFF));
  out.push_back(static_cast<char>((value >> 16) & 0xFF));
  out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

std::uint16_t get16(const std::string& data, std::size_t at) {
  return static_cast<std::uint16_t>(static_cast<unsigned char>(data[at]) |
                                    (static_cast<unsigned char>(data[at + 1]) << 8));
}

std::uint32_t get32(const std::string& data, std::size_t at) {
  return static_cast<std::uint32_t>(static_cast<unsigned char>(data[at])) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + 1])) << 8) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + 2])) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + 3])) << 24);
}

std::size_t endRecord(const std::string& data) {
  if (data.size() < 22) throw std::runtime_error("not a package archive");
  std::size_t at = data.size() - 22;
  const std::size_t lowest = data.size() > 22 + 65535 ? data.size() - 22 - 65535 : 0;
  while (true) {
    if (get32(data, at) == kEnd) return at;
    if (at == lowest) break;
    --at;
  }
  throw std::runtime_error("not a package archive (no end of central directory)");
}

std::size_t checkedOffset(std::uint32_t value, std::size_t limit, const char* what) {
  if (value > limit)
    throw std::runtime_error(std::string("package archive has a ") + what + " outside the file");
  return value;
}

}  // namespace

std::string buildArchive(std::vector<Entry> entries) {
  std::sort(entries.begin(), entries.end(),
            [](const Entry& left, const Entry& right) { return left.name < right.name; });
  std::unordered_set<std::string> seen;
  for (const Entry& entry : entries) {
    if (entry.name.empty()) throw std::runtime_error("package archive has an empty entry name");
    if (!seen.insert(entry.name).second) {
      throw std::runtime_error("package archive has two entries named '" + entry.name + "'");
    }
  }
  if (entries.size() > 65535) throw std::runtime_error("package archive has too many entries");

  std::string out;
  std::string central;
  for (const Entry& entry : entries) {
    if (entry.name.size() > 65535) throw std::runtime_error("package entry name is too long");
    if (entry.data.size() > 0xFFFFFFFFu)
      throw std::runtime_error("package entry '" + entry.name + "' is too large");
    if (out.size() > 0xFFFFFFFFu) throw std::runtime_error("package archive is too large");
    const std::uint32_t crc = crc32(entry.data);
    const std::uint32_t size = static_cast<std::uint32_t>(entry.data.size());
    const std::uint32_t offset = static_cast<std::uint32_t>(out.size());

    put32(out, kLocal);
    put16(out, kVersion);
    put16(out, 0);
    put16(out, 0);
    put16(out, 0);
    put16(out, kDosDate);
    put32(out, crc);
    put32(out, size);
    put32(out, size);
    put16(out, static_cast<std::uint32_t>(entry.name.size()));
    put16(out, 0);
    out += entry.name;
    out += entry.data;

    put32(central, kCentral);
    put16(central, kVersion);
    put16(central, kVersion);
    put16(central, 0);
    put16(central, 0);
    put16(central, 0);
    put16(central, kDosDate);
    put32(central, crc);
    put32(central, size);
    put32(central, size);
    put16(central, static_cast<std::uint32_t>(entry.name.size()));
    put16(central, 0);
    put16(central, 0);
    put16(central, 0);
    put16(central, 0);
    put32(central, 0);
    put32(central, offset);
    central += entry.name;
  }
  if (central.size() > 0xFFFFFFFFu || out.size() > 0xFFFFFFFFu) {
    throw std::runtime_error("package archive is too large");
  }
  const std::uint32_t centralOffset = static_cast<std::uint32_t>(out.size());
  out += central;
  put32(out, kEnd);
  put16(out, 0);
  put16(out, 0);
  put16(out, static_cast<std::uint32_t>(entries.size()));
  put16(out, static_cast<std::uint32_t>(entries.size()));
  put32(out, static_cast<std::uint32_t>(central.size()));
  put32(out, centralOffset);
  put16(out, 0);
  return out;
}

std::vector<Entry> readArchive(const std::string& archive) {
  const std::size_t end = endRecord(archive);
  if (end + 22 > archive.size()) throw std::runtime_error("truncated package archive");
  const std::uint16_t count = get16(archive, end + 10);
  const std::uint32_t centralSize = get32(archive, end + 12);
  const std::uint32_t centralOffset = get32(archive, end + 16);
  const std::size_t start =
      checkedOffset(centralOffset, archive.size(), "central directory offset");
  if (centralSize > archive.size() - start) {
    throw std::runtime_error("package archive has a central directory outside the file");
  }

  std::vector<Entry> entries;
  std::size_t at = start;
  for (std::uint16_t index = 0; index < count; ++index) {
    if (at + 46 > start + centralSize || get32(archive, at) != kCentral) {
      throw std::runtime_error("package archive has a corrupt central directory");
    }
    const std::uint16_t flags = get16(archive, at + 8);
    const std::uint16_t method = get16(archive, at + 10);
    const std::uint32_t crc = get32(archive, at + 16);
    const std::uint32_t compressed = get32(archive, at + 20);
    const std::uint32_t size = get32(archive, at + 24);
    const std::uint16_t nameLength = get16(archive, at + 28);
    const std::uint16_t extraLength = get16(archive, at + 30);
    const std::uint16_t commentLength = get16(archive, at + 32);
    const std::uint32_t localOffset = get32(archive, at + 42);
    if (at + 46 + nameLength + extraLength + commentLength > start + centralSize) {
      throw std::runtime_error("package archive has a truncated central directory entry");
    }
    if ((flags & 1) != 0) throw std::runtime_error("package archive has an encrypted entry");
    if (method != 0)
      throw std::runtime_error(
          "package archive has a compressed entry; only stored entries are supported");
    if (compressed == 0xFFFFFFFFu || size == 0xFFFFFFFFu || localOffset == 0xFFFFFFFFu) {
      throw std::runtime_error("package archive is ZIP64, which is not supported");
    }
    if (compressed != size)
      throw std::runtime_error("package archive has a stored entry whose sizes disagree");
    const std::string name = archive.substr(at + 46, nameLength);
    const std::size_t local = checkedOffset(localOffset, archive.size(), "local header offset");
    if (local + 30 > archive.size() || get32(archive, local) != kLocal) {
      throw std::runtime_error("package archive has a corrupt local header");
    }
    const std::uint16_t localName = get16(archive, local + 26);
    const std::uint16_t localExtra = get16(archive, local + 28);
    if (local + 30 + localName + localExtra > archive.size()) {
      throw std::runtime_error("package archive has a truncated local header");
    }
    if ((get16(archive, local + 6) & 1) != 0) {
      throw std::runtime_error("package archive has an encrypted entry");
    }
    if (get16(archive, local + 8) != 0) {
      throw std::runtime_error(
          "package archive has a compressed entry; only stored entries are supported");
    }
    if (archive.compare(local + 30, localName, name) != 0) {
      throw std::runtime_error("package archive entry '" + name +
                               "' disagrees with its local header");
    }
    const std::size_t dataStart = local + 30 + localName + localExtra;
    if (size > archive.size() - dataStart) {
      throw std::runtime_error("package archive entry '" + name + "' is truncated");
    }
    std::string payload = archive.substr(dataStart, size);
    if (crc32(payload) != crc) {
      throw std::runtime_error("package archive entry '" + name + "' failed its CRC check");
    }
    entries.push_back({name, std::move(payload)});
    at += 46 + nameLength + extraLength + commentLength;
  }
  return entries;
}

bool isPackagePath(const std::string& path) {
  constexpr const char* kExtension = ".oskpkg";
  constexpr std::size_t kLength = 7;
  if (path.size() <= kLength) return false;
  for (std::size_t i = 0; i < kLength; ++i) {
    char actual = path[path.size() - kLength + i];
    if (actual >= 'A' && actual <= 'Z') actual = static_cast<char>(actual - 'A' + 'a');
    if (actual != kExtension[i]) return false;
  }
  return true;
}

}  // namespace oskel::package
