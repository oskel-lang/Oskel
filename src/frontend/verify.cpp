#include "frontend/verify.h"

#include <algorithm>
#include <cstddef>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "bytecode.h"
#include "bytecode_io.h"
#include "native/asm.h"
#include "native/ir.h"

namespace oskelv {
namespace {

/** The requirement bits in the order the manifest and the policy report them. */
const std::vector<std::pair<std::uint32_t, const char*>>& needsTable() {
  static const std::vector<std::pair<std::uint32_t, const char*>> table = {
      {kOskcNeedsSdl, "Sdl"},   {kOskcNeedsSkia, "Skia"},       {kOskcNeedsSockets, "Sockets"},
      {kOskcNeedsClib, "Clib"}, {kOskcNeedsProcess, "Process"}, {kOskcNeedsWindow, "Window"},
      {kOskcNeedsTls, "Tls"},   {kOskcNeedsWebview, "Webview"},
  };
  return table;
}

/** The ABI bits, in report order. */
const std::vector<std::pair<std::uint32_t, const char*>>& abiTable() {
  static const std::vector<std::pair<std::uint32_t, const char*>> table = {
      {kOskcAbiStructByValue, "structByValue"},
      {kOskcAbiMemoryStructs, "memoryStructs"},
      {kOskcAbiVariadic, "variadic"},
      {kOskcAbiCallbacks, "callbacks"},
  };
  return table;
}

void sortUnique(std::vector<std::string>& names) {
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
}

bool contains(const std::vector<std::string>& names, const std::string& name) {
  return std::find(names.begin(), names.end(), name) != names.end();
}

std::string jsonString(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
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
        if (static_cast<unsigned char>(c) < 0x20) {
          static const char* digits = "0123456789abcdef";
          out += "\\u00";
          out += digits[(static_cast<unsigned char>(c) >> 4) & 0xF];
          out += digits[static_cast<unsigned char>(c) & 0xF];
        } else {
          out += c;
        }
    }
  }
  out += '"';
  return out;
}

std::string jsonArray(const std::vector<std::string>& names) {
  std::string out = "[";
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i != 0) out += ", ";
    out += jsonString(names[i]);
  }
  out += ']';
  return out;
}

/** The proto's own declarations, and every child's, into one manifest. */
void collect(const Bytecode& proto, Manifest& manifest) {
  for (const ExternSymbol& symbol : proto.externs) manifest.externs.push_back(symbol.name);
  for (const std::string& name : proto.nativeFns) manifest.nativeFns.push_back(name);
  for (const std::string& name : proto.nativeUses) manifest.nativeUses.push_back(name);
  for (const AsmFunction& fn : proto.asmFns) manifest.asmFns.push_back(fn.name);
  for (const std::shared_ptr<Bytecode>& child : proto.children) {
    if (child) collect(*child, manifest);
  }
}

/**
 * The checks the loader does not make: every `asm fn` body is one the assembler
 * accepts, the declared parameter types match the frame, and every annotated
 * local names a cell the frame owns.
 */
void checkProtos(const Bytecode& proto, const std::string& where, std::vector<Violation>& out) {
  for (const AsmFunction& fn : proto.asmFns) {
    const std::string problem = native_asm::validateAsmBody(fn);
    if (!problem.empty()) out.push_back({where, problem});
  }
  if (!proto.paramTypes.empty() && static_cast<int>(proto.paramTypes.size()) != proto.numParams) {
    out.push_back({where, "paramTypes names " + std::to_string(proto.paramTypes.size()) +
                              " parameters but the frame declares " +
                              std::to_string(proto.numParams)});
  }
  for (const LocalTypeRange& range : proto.localTypes) {
    if (range.slot < 0 || range.slot >= proto.numLocals) {
      out.push_back({where, "a declared local type names cell " + std::to_string(range.slot) +
                                " but the frame owns " + std::to_string(proto.numLocals)});
      break;
    }
  }
  for (const std::shared_ptr<Bytecode>& child : proto.children) {
    if (!child) continue;
    checkProtos(*child, where + "/" + child->name, out);
  }
}

/**
 * The chunk lifts to the SSA form the emitter builds and that form verifies.
 *
 * `buildModule` is a second, independent walk of the instruction stream -- it
 * throws on a register outside the frame or a branch outside the code -- and
 * `verify` is the dominance and single-definition proof. Neither runs when an
 * image is merely loaded, so this is the part of the claim a `.oskc` has never
 * been held to before.
 */
void checkSsa(const Bytecode& root, std::vector<Violation>& out) {
  namespace ir = oskel::native::ir;
  try {
    ir::Module module = ir::buildModule(root);
    ir::verify(module);
    ir::promote(module);
    ir::verify(module);
  } catch (const ir::IrError& error) {
    std::string message = "the chunk does not lift to a verifiable SSA: " + error.message;
    if (!error.function.empty()) {
      message += " (in " + error.function + (error.block.empty() ? "" : " " + error.block) + ")";
    }
    out.push_back({error.function, message});
  }
}

// A rule is a name or a name ending in `*`, which matches every name with that
// prefix: permitting the page engine's seventeen C symbols in a `default deny`
// policy is one rule, not seventeen. A `*` anywhere else is refused by the
// grammar below, so a rule means one of exactly two things.
bool ruleMatches(const std::string& rule, const std::string& name) {
  if (!rule.empty() && rule.back() == '*') {
    const std::size_t prefix = rule.size() - 1;
    return name.size() >= prefix && name.compare(0, prefix, rule, 0, prefix) == 0;
  }
  return rule == name;
}

bool matchesAny(const std::vector<std::string>& rules, const std::string& name) {
  for (const std::string& rule : rules) {
    if (ruleMatches(rule, name)) return true;
  }
  return false;
}

bool nameAllowed(const std::string& name, const std::vector<std::string>& allowed,
                 const std::vector<std::string>& denied, bool defaultAllow) {
  if (matchesAny(denied, name)) return false;
  if (matchesAny(allowed, name)) return true;
  return defaultAllow;
}

void checkPolicy(const Manifest& manifest, const Policy& policy, std::vector<Violation>& out) {
  for (const auto& [bit, name] : needsTable()) {
    if ((manifest.needs & bit) == 0) continue;
    const bool allowed = (policy.deniedNeeds & bit) == 0 &&
                         ((policy.allowedNeeds & bit) != 0 || policy.defaultAllow);
    if (!allowed) {
      out.push_back({"<header>", std::string("the image needs '") + name +
                                     "', which the policy does not allow"});
    }
  }
  // An `extern "C"` declaration is a link-time dependency even when nothing
  // calls it, so every one of them is subject to the policy. A `native fn`
  // declaration alone binds nothing, which is why only the uses are checked.
  //
  // The compiler records an `extern "C"` name in both lists (it is also a host
  // binding), so a name decided by the `extern` rules is skipped below: one
  // symbol refused once, not twice under two subjects.
  for (const std::string& name : manifest.externs) {
    if (!nameAllowed(name, policy.allowedExterns, policy.deniedExterns, policy.defaultAllow)) {
      out.push_back({"<manifest>", "the image declares the C symbol '" + name +
                                       "', which the policy does not allow"});
    }
  }
  for (const std::string& name : manifest.nativeUses) {
    if (contains(manifest.externs, name)) continue;
    if (!nameAllowed(name, policy.allowedNatives, policy.deniedNatives, policy.defaultAllow)) {
      out.push_back({"<manifest>", "the image uses the host binding '" + name +
                                       "', which the policy does not allow"});
    }
  }
}

std::vector<std::string> tokens(const std::string& line) {
  std::vector<std::string> out;
  std::istringstream stream(line);
  std::string token;
  while (stream >> token) out.push_back(token);
  return out;
}

/** The bit a policy's requirement name selects, or 0 when it names none. */
std::uint32_t requirementBit(const std::string& name) {
  for (const auto& [value, spelling] : needsTable()) {
    if (name == spelling) return value;
  }
  return 0;
}

}  // namespace

std::string parsePolicy(const std::string& text, Policy& policy) {
  std::istringstream stream(text);
  std::string line;
  int number = 0;
  while (std::getline(stream, line)) {
    ++number;
    const std::string where = "line " + std::to_string(number) + ": ";
    const std::size_t comment = line.find('#');
    if (comment != std::string::npos) line.erase(comment);
    const std::vector<std::string> words = tokens(line);
    if (words.empty()) continue;
    const std::string& rule = words[0];
    if (rule == "default") {
      if (words.size() != 2) return where + "'default' takes exactly one of 'allow' or 'deny'";
      if (words[1] != "allow" && words[1] != "deny") {
        return where + "unknown default '" + words[1] + "' (expected 'allow' or 'deny')";
      }
      policy.defaultAllow = words[1] == "allow";
      policy.defaultSet = true;
      continue;
    }
    if (rule != "allow" && rule != "deny") {
      return where + "unknown rule '" + rule + "' (expected 'default', 'allow' or 'deny')";
    }
    if (words.size() < 2) return where + "'" + rule + "' needs a kind";
    const std::string& kind = words[1];
    if (kind != "needs" && kind != "extern" && kind != "native") {
      return where + "unknown kind '" + kind + "' (expected 'needs', 'extern' or 'native')";
    }
    if (words.size() < 3) return where + "'" + rule + " " + kind + "' needs a name";
    const bool allow = rule == "allow";
    for (std::size_t i = 2; i < words.size(); ++i) {
      const std::string& name = words[i];
      if (kind == "needs") {
        const std::uint32_t bit = requirementBit(name);
        if (bit == 0) {
          // The list comes from the table the manifest and the check read, so a
          // requirement added there cannot leave a stale sentence behind: this
          // message named seven bits while the table had eight.
          std::string expected;
          for (const auto& entry : needsTable()) {
            if (!expected.empty()) expected += ", ";
            expected += entry.second;
          }
          return where + "unknown requirement '" + name + "' (expected " + expected + ")";
        }
        if (allow) {
          policy.allowedNeeds |= bit;
        } else {
          policy.deniedNeeds |= bit;
        }
        continue;
      }
      const std::size_t star = name.find('*');
      if (star != std::string::npos && star + 1 != name.size()) {
        return where + "'" + name + "' has a '*' in the middle (only a trailing '*' matches)";
      }
      std::vector<std::string>& target =
          kind == "extern" ? (allow ? policy.allowedExterns : policy.deniedExterns)
                           : (allow ? policy.allowedNatives : policy.deniedNatives);
      target.push_back(name);
    }
  }
  sortUnique(policy.allowedExterns);
  sortUnique(policy.deniedExterns);
  sortUnique(policy.allowedNatives);
  sortUnique(policy.deniedNatives);
  if (!policy.defaultSet) {
    return "the policy does not say what it defaults to; add 'default allow' or 'default deny'";
  }
  return {};
}

Result verifyImage(const std::vector<std::uint8_t>& bytes, const Policy* policy, bool checkIr) {
  Result result;
  result.manifest.version = readBytecodeImageVersion(bytes);
  result.manifest.abi = readBytecodeImageAbi(bytes);
  result.manifest.needs = readBytecodeImageNeeds(bytes);

  const Bytecode root = readBytecodeImage(bytes);
  collect(root, result.manifest);
  sortUnique(result.manifest.externs);
  sortUnique(result.manifest.nativeFns);
  sortUnique(result.manifest.nativeUses);
  sortUnique(result.manifest.asmFns);

  checkProtos(root, root.name, result.violations);
  if (checkIr) checkSsa(root, result.violations);
  if (policy != nullptr) checkPolicy(result.manifest, *policy, result.refusals);
  return result;
}

std::string manifestJson(const Manifest& manifest) {
  std::vector<std::string> abi;
  for (const auto& [bit, name] : abiTable()) {
    if ((manifest.abi & bit) != 0) abi.push_back(name);
  }
  std::vector<std::string> needs;
  for (const auto& [bit, name] : needsTable()) {
    if ((manifest.needs & bit) != 0) needs.push_back(name);
  }
  std::string out = "{";
  out += "\"formatVersion\": " + std::to_string(manifest.version);
  out += ", \"abi\": " + jsonArray(abi);
  out += ", \"needs\": " + jsonArray(needs);
  out += ", \"externs\": " + jsonArray(manifest.externs);
  out += ", \"nativeFns\": " + jsonArray(manifest.nativeFns);
  out += ", \"nativeUses\": " + jsonArray(manifest.nativeUses);
  out += ", \"asmFns\": " + jsonArray(manifest.asmFns);
  out += "}\n";
  return out;
}

std::string manifestText(const Manifest& manifest) {
  std::string out;
  out += "version: " + std::to_string(manifest.version) + "\n";
  std::string abi;
  for (const auto& [bit, name] : abiTable()) {
    if ((manifest.abi & bit) == 0) continue;
    if (!abi.empty()) abi += ", ";
    abi += name;
  }
  out += "abi: " + (abi.empty() ? std::string("none") : abi) + "\n";
  std::string needs;
  for (const auto& [bit, name] : needsTable()) {
    if ((manifest.needs & bit) == 0) continue;
    if (!needs.empty()) needs += ", ";
    needs += name;
  }
  out += "needs: " + (needs.empty() ? std::string("none") : needs) + "\n";
  for (const std::string& name : manifest.externs) out += "extern: " + name + "\n";
  for (const std::string& name : manifest.nativeFns) out += "nativeFn: " + name + "\n";
  for (const std::string& name : manifest.nativeUses) out += "nativeUse: " + name + "\n";
  for (const std::string& name : manifest.asmFns) out += "asmFn: " + name + "\n";
  return out;
}

}  // namespace oskelv
