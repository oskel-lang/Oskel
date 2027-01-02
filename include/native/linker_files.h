#pragma once

#include <cstdint>
#include <string>
#include <vector>

/**
 * The file-system half of the two linkers (PHASE 10).
 *
 * Neither linker is handed everything it needs on the command line: the ELF
 * writer reads `libc.so.6` and every `--link-lib` shared object to check the
 * symbols it leaves undefined, and the PE writer reads the DLL a `--link-lib`
 * names for its export table. The helpers live in one place so "the file is
 * there" and "this is the file's name" mean the same thing on both paths.
 */
namespace oskel::linkfs {

/** The whole file, or an empty vector when it cannot be read. */
std::vector<std::uint8_t> readFile(const std::string& path);

bool exists(const std::string& path);

/** The last path segment (`a/b/c.so` -> `c.so`). */
std::string baseName(const std::string& path);

/** `directory/fileName` for the first directory that holds it, else empty. */
std::string findFile(const std::string& fileName, const std::vector<std::string>& directories);

/**
 * The non-empty entries of a path list (`PATH`, `LIBRARY_PATH`, `-L`).
 * The separator is the host's: `;` on Windows, `:` everywhere else, because a
 * list is written by the shell that runs the linker.
 */
std::vector<std::string> splitPathList(const std::string& list);

}  // namespace oskel::linkfs
