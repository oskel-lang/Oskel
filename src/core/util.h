#pragma once

#include <cctype>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

/**
 * Collects the `operator()` of every callable it is built from, so a
 * `std::visit` can be written inline:
 *
 * @code
 * std::visit(Overloaded{[](const A&) {...}, [](const B&) {...}}, node);
 * @endcode
 */
template <class... Ts>
struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

/**
 * Escapes a string for a JSON string literal (the quotes are not added).
 *
 * Every byte below 0x20 becomes `\u00XX`; `"` and `\\` are escaped, and the
 * UTF-8 continuation bytes of a multibyte character pass through unchanged, so
 * a non-ASCII message stays readable in the document.
 *
 * @param text the raw bytes to escape
 * @return the escaped text, without the surrounding quotes
 */
inline std::string jsonEscape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (char raw : text) {
    const unsigned char c = static_cast<unsigned char>(raw);
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          char buffer[7];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
          out += buffer;
        } else {
          out += raw;
        }
        break;
    }
  }
  return out;
}

/**
 * Removes the leading and trailing whitespace.
 *
 * @param s the text to trim
 * @return the text between the first and last non-space byte
 */
inline std::string trim(const std::string& s) {
  size_t begin = 0;
  size_t end = s.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
  while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
  return s.substr(begin, end - begin);
}

/**
 * True when `s` begins with `prefix`.
 *
 * @param s the text to inspect
 * @param prefix the bytes to look for; empty matches every string
 */
inline bool startsWith(const std::string& s, const std::string& prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

/**
 * Directory part of a path (`a/b/c.oskl` -> `a/b`, `c.oskl` -> `.`).
 *
 * Used to resolve an import relative to the file that declares it. Both
 * separators are accepted, so a Windows path works on every host.
 *
 * @param path the file path
 * @return the directory, `.` when the path has none
 */
inline std::string directoryOf(const std::string& path) {
  size_t slash = path.find_last_of("/\\");
  if (slash == std::string::npos) return ".";
  if (slash == 0) return "/";
  return path.substr(0, slash);
}

/**
 * Reads a source file into `out`, dropping a UTF-8 BOM if the file has one.
 *
 * @param path the file to read
 * @param out receives the contents; untouched when the read fails
 * @return false when the file cannot be opened
 */
inline bool readSourceFile(const std::string& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  std::ostringstream buffer;
  buffer << file.rdbuf();
  out = buffer.str();
  // Skip a UTF-8 BOM if present.
  if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF &&
      static_cast<unsigned char>(out[1]) == 0xBB &&
      static_cast<unsigned char>(out[2]) == 0xBF) {
    out.erase(0, 3);
  }
  return true;
}

/**
 * Writes raw bytes to `path`, creating or truncating it.
 *
 * Used by `oskel build` to drop a generated executable; `data` is already the
 * complete image.
 *
 * @param path the file to write
 * @param data the bytes to write
 * @return false when the file cannot be opened or the write fails
 */
inline bool writeBinaryFile(const std::string& path,
                            const std::vector<std::uint8_t>& data) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) return false;
  file.write(reinterpret_cast<const char*>(data.data()),
             static_cast<std::streamsize>(data.size()));
  return static_cast<bool>(file);
}

/**
 * The path without its extension (`a/b.oskl` -> `a/b`, `a/b` -> `a/b`).
 *
 * A dot in a directory component is not an extension, so only the last
 * component is inspected.
 *
 * @param path the file path
 * @return the path up to its last dot, or unchanged when it has none
 */
inline std::string stripExtension(const std::string& path) {
  size_t slash = path.find_last_of("/\\");
  size_t start = slash == std::string::npos ? 0 : slash + 1;
  size_t dot = path.find_last_of('.');
  if (dot == std::string::npos || dot < start) return path;
  return path.substr(0, dot);
}
