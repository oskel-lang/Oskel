// Transitional spellings for builtins and bound methods.
//
// `docs/design-decisions.md` (D7, D8) fixes the naming convention: a byte offset
// is spelled `byte*` and a conversion is spelled `XtoY`. The engines implement
// the historical spellings, so the front end is where the canonical spelling is
// resolved to the one the engines know: a program may write either, and the
// deprecated spelling reports a warning naming the replacement.
//
// Resolving here rather than in each engine keeps one entry per builtin in
// `include/native/builtin_catalogue.h` and makes the VM, the AOT image,
// WebAssembly and arm64 agree by construction -- a second engine entry per alias
// would be four places to forget. When the historical spellings are removed
// (the next major, per the deprecation policy), this table is dropped and the
// engines take the canonical names.
//
// The canonical name is `to`; `from` is the deprecated spelling.
#pragma once

#include <string_view>

namespace builtin_aliases {

struct Rename {
  std::string_view from;  // deprecated spelling, warns
  std::string_view to;    // canonical spelling, resolves to the engine's name
};

// A global builtin. `byteLoad` -> the engine's `loadByte`, and so on.
//
// `byteLen` is deliberately absent: it is the *pointer* builtin (bytes a handle
// owns), while `byteLength` is a *string* property (`s.byteLength`, and
// `std.bytes.byteLength(s)`). Renaming the pointer one to `byteLength` would
// give one spelling two meanings in two namespaces, so the pair stays as it is
// and the docs name the distinction.
inline constexpr Rename kBuiltins[] = {
    {"loadByte", "byteLoad"},
    {"storeByte", "byteStore"},
    {"doubleBits", "doubleToBits"},
    {"bitsDouble", "bitsToDouble"},
    {"floatBits", "floatToBits"},
    {"bitsFloat", "bitsToFloat"},
};

// A bound method on a string. The `At` suffix means a byte offset, which is what
// the canonical name says explicitly.
inline constexpr Rename kMethods[] = {
    {"parseIntAt", "parseIntAtByte"},
    {"parseDoubleAt", "parseDoubleAtByte"},
};

// The name the engine knows for a canonical spelling, or an empty view when
// `name` is not a canonical spelling.
inline constexpr std::string_view engineBuiltin(std::string_view name) {
  for (const Rename& rename : kBuiltins) {
    if (rename.to == name) return rename.from;
  }
  return {};
}

// The canonical spelling of a deprecated builtin, or an empty view.
inline constexpr std::string_view canonicalBuiltin(std::string_view name) {
  for (const Rename& rename : kBuiltins) {
    if (rename.from == name) return rename.to;
  }
  return {};
}

inline constexpr std::string_view engineMethod(std::string_view name) {
  for (const Rename& rename : kMethods) {
    if (rename.to == name) return rename.from;
  }
  return {};
}

inline constexpr std::string_view canonicalMethod(std::string_view name) {
  for (const Rename& rename : kMethods) {
    if (rename.from == name) return rename.to;
  }
  return {};
}

// A function the async prelude declares. Both spellings are ordinary Oskel
// globals, so the deprecated one is rewritten to the canonical one and warns;
// it is not an annotation because the prelude is injected, not written by the
// user, and a `@Deprecated` there would not be registered (the prelude is
// compiled outside the module body).
inline constexpr Rename kPreludeFunctions[] = {
    {"allFutures", "joinAll"},
};

inline constexpr std::string_view preludeReplacement(std::string_view name) {
  for (const Rename& rename : kPreludeFunctions) {
    if (rename.from == name) return rename.to;
  }
  return {};
}

}  // namespace builtin_aliases
