#pragma once

#include <string>
#include <vector>

// The `.oskpkg` package archive.
//
// A package is a ZIP file with a fixed, small layout:
//
//   META-INF/MANIFEST.MF   the package identity and its entry point
//   bin/main.oskc          the compiled entry chunk
//   README.md              copied from the source directory when present
//   resources/**           copied from the source directory when present
//
// The writer stores every entry (method 0), so a package is readable without a
// decompressor and two runs over the same source produce the same bytes. The
// reader accepts the same stored form and validates the central directory, the
// local headers and each entry's CRC before it hands a chunk to the VM.
namespace oskel::package {

struct Entry {
  std::string name;
  std::string data;
};

// Builds the archive. Entries are sorted by name, so the result is
// deterministic; a size or an entry count a classic ZIP cannot express is a
// `std::runtime_error`.
std::string buildArchive(std::vector<Entry> entries);

// Reads `archive` into `entries`. A malformed archive, an encrypted entry, a
// compressed entry or a CRC mismatch is a `std::runtime_error` with a message
// that names the condition.
std::vector<Entry> readArchive(const std::string& archive);

// True when `path` names a `.oskpkg` package, by the same rule
// `isBytecodeImagePath` uses for `.oskc`.
bool isPackagePath(const std::string& path);

}  // namespace oskel::package
