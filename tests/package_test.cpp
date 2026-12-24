// The `.oskpkg` container: the stored ZIP the compiler writes and the VM reads.
// The writer is deterministic, the reader rejects a corrupted CRC, a compressed
// entry and a truncated central directory, and the manifest names the entry.

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#include "package.h"

static int failures = 0;

static void check(bool condition, const char* what) {
  if (!condition) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}

static std::string find(const std::vector<oskel::package::Entry>& entries,
                        const std::string& name) {
  for (const auto& entry : entries) {
    if (entry.name == name) return entry.data;
  }
  return "<missing>";
}

int main() {
  const std::vector<oskel::package::Entry> input = {
      {"META-INF/MANIFEST.MF", "Manifest-Version: 1.0\nEntry: bin/main.oskc\n"},
      {"bin/main.oskc", std::string("\0OSKC\1\2\3", 8)},
      {"resources/a.txt", "text\n"},
  };
  const std::string archive = oskel::package::buildArchive(input);
  check(archive.size() > 22, "archive is non-empty");
  check(archive.substr(0, 4) == std::string("PK\3\4", 4), "archive starts with a local header");
  check(oskel::package::buildArchive(input) == archive, "the writer is deterministic");

  const auto entries = oskel::package::readArchive(archive);
  check(entries.size() == 3, "every entry is read back");
  check(find(entries, "META-INF/MANIFEST.MF") == input[0].data, "the manifest round-trips");
  check(find(entries, "bin/main.oskc") == input[1].data, "binary entry data round-trips");
  check(find(entries, "resources/a.txt") == input[2].data, "a resource round-trips");

  std::string corrupted = archive;
  corrupted[corrupted.size() - 30] ^= 1;
  bool rejected = false;
  try {
    oskel::package::readArchive(corrupted);
  } catch (const std::runtime_error&) {
    rejected = true;
  }
  check(rejected, "a corrupted archive is rejected");

  std::string truncated = archive.substr(0, archive.size() - 10);
  rejected = false;
  try {
    oskel::package::readArchive(truncated);
  } catch (const std::runtime_error&) {
    rejected = true;
  }
  check(rejected, "a truncated archive is rejected");

  std::string compressed = archive;
  const std::size_t local = compressed.find("PK\3\4", 0);
  compressed[local + 8] = 8;
  rejected = false;
  try {
    oskel::package::readArchive(compressed);
  } catch (const std::runtime_error&) {
    rejected = true;
  }
  check(rejected, "a compressed entry is rejected");

  check(oskel::package::isPackagePath("app.oskpkg"), "the extension is recognised");
  check(oskel::package::isPackagePath("APP.OSKPKG"), "the extension is case-insensitive");
  check(!oskel::package::isPackagePath("app.oskc"), "a bytecode image is not a package");

  if (failures != 0) {
    std::printf("%d package checks failed\n", failures);
    return 1;
  }
  return 0;
}
