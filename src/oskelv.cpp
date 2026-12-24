// `oskelv`: verifies a `.oskc` image (Level 2, semantic).
//
// The loader validates the format, because it must never hand the VM or a
// backend a chunk it cannot walk. This program validates what a loader
// deliberately does not: that every `asm fn` body is one the assembler accepts,
// that the declared types agree with the frames, that the chunk lifts to a
// verifiable SSA, and -- when a policy is given -- that the capabilities the
// image declares about itself are ones the host allows.
//
// It is a separate binary, and that is the point. A verifier inside the
// compiler is a self-check: a bug in the reader would be a bug in the verdict,
// and a host would be trusting the same code that produced the artifact. Here
// the artifact is the input and the compiler is not consulted.
//
// The exit code says which kind of "no" this is, because a host that loads
// plugins has to tell a corrupt artifact from a forbidden one:
//   0  verified (and permitted, when a policy was given)
//   64 usage, or a malformed policy
//   65 the image does not verify
//   66 an input could not be read
//   74 the manifest could not be written
//   77 the image verifies but the policy refuses it

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "bytecode_io.h"
#include "frontend/cli_internal.h"
#include "frontend/verify.h"

namespace {

const char* kUsage =
    "usage:\n"
    "  oskelv <file.oskc> [options]\n"
    "  verify a compiled image without running or recompiling it\n"
    "\n"
    "options:\n"
    "  -h, --help              show this help\n"
    "  -v, --version           show the version\n"
    "  --manifest              print what the image declares it needs\n"
    "  --json                  with --manifest: print it as JSON\n"
    "  -o, --output <file>     write the manifest to a file instead of stdout\n"
    "  --policy <file>         refuse an image the policy does not allow (77)\n"
    "  --no-ir                 skip the SSA lift and its verification\n"
    "\n"
    "The checks are: the image decodes (the loader's own validation), every\n"
    "`asm fn` body is one the assembler accepts, the declared parameter and\n"
    "local types agree with the frame, the chunk lifts to a verifiable SSA, and\n"
    "-- with --policy -- the requirement bits and the C symbols the image\n"
    "declares are ones the policy permits.\n"
    "\n"
    "A policy is one rule per line, `#` starting a comment, and it must state\n"
    "its own default:\n"
    "  default deny\n"
    "  allow needs Sdl Skia Window\n"
    "  allow extern memcpy\n"
    "  deny native system\n";

bool readBytes(const std::string& path, std::vector<std::uint8_t>& bytes) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  in.seekg(0, std::ios::end);
  const std::streamoff size = in.tellg();
  if (size < 0) return false;
  in.seekg(0, std::ios::beg);
  bytes.assign(static_cast<std::size_t>(size), 0);
  if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
  return true;
}

bool readText(const std::string& path, std::string& text) {
  std::vector<std::uint8_t> bytes;
  if (!readBytes(path, bytes)) return false;
  text.assign(bytes.begin(), bytes.end());
  return true;
}

bool writeText(const std::string& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  return out.good();
}

void printViolations(const std::string& file, const std::vector<oskelv::Violation>& violations,
                     const char* label) {
  for (const oskelv::Violation& violation : violations) {
    std::cerr << "oskelv: " << file << ": " << label;
    if (!violation.where.empty()) std::cerr << violation.where << ": ";
    std::cerr << violation.message << "\n";
  }
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> arguments(argv + 1, argv + argc);
  std::string file;
  std::string policyPath;
  std::string output;
  bool manifest = false;
  bool json = false;
  bool checkIr = true;

  for (std::size_t i = 0; i < arguments.size(); ++i) {
    const std::string& arg = arguments[i];
    if (arg == "-h" || arg == "--help") {
      std::cout << "Oskel " << kVersion << "\n\n" << kUsage;
      return 0;
    }
    if (arg == "-v" || arg == "--version") {
      std::cout << "Oskel " << kVersion << '\n';
      return 0;
    }
    if (arg == "--manifest") {
      manifest = true;
      continue;
    }
    if (arg == "--json") {
      json = true;
      continue;
    }
    if (arg == "--no-ir") {
      checkIr = false;
      continue;
    }
    if (arg == "--policy" || arg == "-o" || arg == "--output") {
      if (i + 1 >= arguments.size()) {
        std::cerr << "oskelv: option '" << arg << "' needs an argument\n";
        return 64;
      }
      const std::string value = arguments[++i];
      if (arg == "--policy") {
        policyPath = value;
      } else {
        output = value;
      }
      continue;
    }
    if (!arg.empty() && arg[0] == '-') {
      std::cerr << "oskelv: unknown option '" << arg << "'\n" << kUsage;
      return 64;
    }
    if (!file.empty()) {
      std::cerr << "oskelv: more than one input file\n" << kUsage;
      return 64;
    }
    file = arg;
  }

  if (file.empty()) {
    std::cerr << "oskelv: no input file\n" << kUsage;
    return 64;
  }
  if (json && !manifest) {
    std::cerr << "oskelv: --json needs --manifest\n";
    return 64;
  }
  if (!output.empty() && !manifest) {
    std::cerr << "oskelv: -o needs --manifest\n";
    return 64;
  }

  oskelv::Policy policy;
  const bool hasPolicy = !policyPath.empty();
  if (hasPolicy) {
    std::string text;
    if (!readText(policyPath, text)) {
      std::cerr << "oskelv: cannot read policy '" << policyPath << "'\n";
      return 66;
    }
    const std::string error = oskelv::parsePolicy(text, policy);
    if (!error.empty()) {
      std::cerr << "oskelv: " << policyPath << ": " << error << "\n";
      return 64;
    }
  }

  std::vector<std::uint8_t> bytes;
  if (!readBytes(file, bytes)) {
    std::cerr << "oskelv: cannot read file '" << file << "'\n";
    return 66;
  }
  if (!isBytecodeImage(bytes)) {
    std::cerr << "oskelv: '" << file << "' is not a .oskc image\n";
    return 65;
  }

  oskelv::Result result;
  try {
    result = oskelv::verifyImage(bytes, hasPolicy ? &policy : nullptr, checkIr);
  } catch (const BytecodeIoError& error) {
    std::cerr << "oskelv: " << file << ": " << error.what() << "\n";
    return 65;
  }

  if (manifest) {
    const std::string text =
        json ? oskelv::manifestJson(result.manifest) : oskelv::manifestText(result.manifest);
    if (output.empty()) {
      std::cout << text;
    } else if (!writeText(output, text)) {
      std::cerr << "oskelv: cannot write '" << output << "'\n";
      return 74;
    }
  }

  printViolations(file, result.violations, "");
  if (!result.violations.empty()) return 65;
  printViolations(file, result.refusals, "refused: ");
  if (!result.refusals.empty()) return 77;
  return 0;
}
