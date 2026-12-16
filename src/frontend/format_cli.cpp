// The command line behind `oskel-fmt` and `oskel fmt`. The layout lives in
// `format.cpp`; this file owns the arguments, the file I/O and the exit codes.

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "core/errors.h"
#include "frontend/cli_internal.h"
#include "frontend/format.h"

namespace oskel_fmt {
namespace {

namespace fs = std::filesystem;

// Directories a recursive walk never enters. `build` and `target` hold
// generated trees and `.oskel` the materialised dependencies; formatting any of
// them would rewrite a copy that the next build throws away.
const char* const kSkipDirectories[] = {".git", ".oskel", "build", "node_modules", "target"};

std::string usage(const std::string& program) {
  return "usage: " + program +
         " [-w] <file.oskl>\n"
         "       " +
         program +
         " -w|--check <file.oskl|dir>...\n"
         "       " +
         program +
         " -                  read standard input, write standard output\n"
         "\n"
         "  -w, --write  rewrite the files in place\n"
         "  --check      report the files that would change; write nothing\n"
         "  -h, --help   print this help and stop\n"
         "  --version    print the version and stop\n"
         "\n"
         "Without -w or --check a single file is formatted to standard output.\n"
         "A directory stands for every .oskl file below it and needs one of the two.\n";
}

bool readFile(const std::string& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  try {
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  } catch (const std::ios_base::failure&) {
    // A directory, a device or a file that shrank mid-read throws here; the
    // caller reports it as a plain read error rather than letting the
    // exception reach `main` and abort the process.
    return false;
  }
  return true;
}

bool writeFile(const std::string& path, const std::string& text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) return false;
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return static_cast<bool>(file);
}

std::string readStdin() {
  return std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
}

bool isSkippedDirectory(const fs::path& path) {
  const std::string name = path.filename().string();
  for (const char* skip : kSkipDirectories) {
    if (name == skip) return true;
  }
  return false;
}

// A directory argument stands for every `.oskl` below it. The answer is sorted
// so the report does not depend on the file system's iteration order, which
// differs between Linux, macOS and Windows.
void collectOskelFiles(const fs::path& directory, std::vector<std::string>& out) {
  std::error_code error;
  fs::recursive_directory_iterator entry(directory, fs::directory_options::skip_permission_denied,
                                         error);
  const fs::recursive_directory_iterator end;
  for (; !error && entry != end; entry.increment(error)) {
    std::error_code kindError;
    if (entry->is_directory(kindError)) {
      if (isSkippedDirectory(entry->path())) entry.disable_recursion_pending();
      continue;
    }
    if (entry->path().extension() == ".oskl") out.push_back(entry->path().string());
  }
  std::sort(out.begin(), out.end());
}

}  // namespace

int runCommand(const std::vector<std::string>& args, const std::string& program) {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif

  const std::string help = usage(program);
  bool check = false;
  bool write = false;
  std::vector<std::string> paths;

  for (size_t index = 0; index < args.size(); ++index) {
    const std::string& argument = args[index];
    if (argument == "-h" || argument == "--help") {
      std::cout << help;
      return 0;
    }
    if (argument == "--version") {
      std::cout << program << " " << kVersion << "\n";
      return 0;
    }
    if (argument == "--check") {
      check = true;
      continue;
    }
    if (argument == "-w" || argument == "--write") {
      write = true;
      continue;
    }
    if (argument == "--") {
      for (++index; index < args.size(); ++index) paths.push_back(args[index]);
      break;
    }
    if (!argument.empty() && argument[0] == '-' && argument != "-") {
      std::cerr << program << ": unknown option '" << argument << "'\n" << help;
      return 2;
    }
    paths.push_back(argument);
  }

  if (paths.empty()) {
    std::cerr << program << ": no input file\n" << help;
    return 2;
  }
  if (write && check) {
    std::cerr << program << ": -w and --check are mutually exclusive\n" << help;
    return 2;
  }

  std::vector<std::string> inputs;
  std::string directory;
  for (const std::string& path : paths) {
    if (path == "-") {
      inputs.push_back(path);
      continue;
    }
    std::error_code error;
    if (fs::is_directory(path, error)) {
      directory = path;
      collectOskelFiles(path, inputs);
      continue;
    }
    inputs.push_back(path);
  }

  // Writing in place is the one mode that mutates, so it is the one that needs
  // a flag: `oskel-fmt f.oskl > f.oskl` and `oskel-fmt f.oskl | diff` are the
  // two shapes a caller writes by reflex, and both were silently rewriting the
  // file before this rule existed.
  if (!write && !check) {
    if (!directory.empty()) {
      std::cerr << program << ": '" << directory << "' is a directory; use -w or --check\n" << help;
      return 2;
    }
    if (inputs.size() != 1) {
      std::cerr << program << ": several inputs need -w or --check\n" << help;
      return 2;
    }
  }
  const bool hasStdin = std::find(inputs.begin(), inputs.end(), std::string("-")) != inputs.end();
  if (hasStdin && write) {
    std::cerr << program << ": standard input cannot be written in place\n" << help;
    return 2;
  }
  if (hasStdin && check) {
    std::cerr << program << ": --check cannot be used with standard input\n";
    return 2;
  }

  bool different = false;
  for (const std::string& path : inputs) {
    std::string source;
    if (path == "-") {
      source = readStdin();
    } else if (!readFile(path, source)) {
      std::cerr << program << ": cannot read '" << path << "': " << std::strerror(errno) << "\n";
      return 2;
    }

    std::string formatted;
    try {
      formatted = formatSource(source);
    } catch (const CompileError& error) {
      std::cerr << path << ":" << error.line << ":" << error.col << ": " << error.message << "\n";
      return 65;
    }

    if (path == "-" || (!write && !check)) {
      std::cout << formatted;
      continue;
    }
    if (formatted == source) continue;

    if (check) {
      different = true;
      std::cout << path << "\n";
      continue;
    }
    if (!writeFile(path, formatted)) {
      std::cerr << program << ": cannot write '" << path << "': " << std::strerror(errno) << "\n";
      return 74;
    }
  }

  return check && different ? 1 : 0;
}

}  // namespace oskel_fmt
