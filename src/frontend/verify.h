#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Verification of a `.oskc` image (Level 2, semantic), the half `oskelv` runs.
// Level 1 is the loader's structural check in `bytecode_io.cpp`; DEVELOPMENT.md
// records the two levels and why only the first runs on every load.
//
// The loader and the verifier check different things on purpose. The loader
// validates the *format* -- framing, indices, jump targets -- because it must
// never hand the VM or a backend a chunk it cannot walk. It deliberately does
// not validate *policy*: whether a body is one the compiler could have emitted,
// whether the declared types agree with the frames, whether the capabilities
// the image declares are ones a host allows. A loader that enforced policy
// would make every consumer inherit one host's rules.
//
// Nor is this a second copy of the loader. It reuses the decoder, and its value
// comes from the three checks the decoder does not make: the bodies are
// assemblable, the chunk lifts to a verifiable SSA, and the manifest satisfies a
// policy. `oskelv` is a separate program so the two can be argued about
// separately, and so a host can refuse an artifact without trusting the
// compiler that produced it.

namespace oskelv {

/** One thing wrong with the image. `where` names the proto it was found in. */
struct Violation {
  std::string where;
  std::string message;
};

/**
 * What the image declares it needs from its destination.
 *
 * Every field is read out of the artifact: the header's `version`/`abi`/`needs`
 * bitsets and the per-proto name lists. Nothing here is inferred from the
 * source, which is the point -- the manifest is the claim the image makes about
 * itself, and a policy is what a host checks it against.
 */
struct Manifest {
  std::uint32_t version = 0;
  std::uint32_t abi = 0;
  std::uint32_t needs = 0;
  std::vector<std::string> externs;
  std::vector<std::string> nativeFns;
  std::vector<std::string> nativeUses;
  std::vector<std::string> asmFns;
};

/**
 * A capability policy: what a host is willing to let an image reach.
 *
 * The policy **states its own default** (`default allow` or `default deny`) and
 * a file without one is rejected, because a security control with a hidden
 * default is one whose behaviour nobody can predict from reading it. An explicit
 * `deny` beats an `allow` for the same name, so rule order cannot widen a
 * policy by accident.
 *
 * The ABI bits are not policy: whether the destination can marshal a struct by
 * value is a compatibility question (`abiSatisfies`), not a permission one, and
 * mixing the two would let a policy "permit" something the target cannot do.
 */
struct Policy {
  bool defaultAllow = false;
  bool defaultSet = false;
  std::uint32_t allowedNeeds = 0;
  std::uint32_t deniedNeeds = 0;
  std::vector<std::string> allowedExterns;
  std::vector<std::string> deniedExterns;
  std::vector<std::string> allowedNatives;
  std::vector<std::string> deniedNatives;
};

/**
 * Parses a policy's text.
 *
 * The grammar is one rule per line: `default allow|deny`, `allow needs <name>...`,
 * `deny extern <symbol>...`, `allow native <name>...` and so on, with `#`
 * starting a comment. A name this build does not know is an error rather than a
 * silent no-op, so a typo in a security control is visible.
 *
 * @return "" on success, or a `line N: reason` message
 */
std::string parsePolicy(const std::string& text, Policy& policy);

struct Result {
  Manifest manifest;
  /** The image is defective: exit 65. */
  std::vector<Violation> violations;
  /** The image is sound but the policy forbids it: exit 77. */
  std::vector<Violation> refusals;
};

/**
 * Verifies `bytes`.
 *
 * `policy` may be null, which skips the capability check. `checkIr` lifts the
 * chunk to the SSA form and verifies that too, which is the expensive half and
 * the one that makes the claim stronger than "the bytes parse".
 *
 * @raises BytecodeIoError when the image cannot be decoded at all; a caller
 * that wants every failure as a violation catches it and records it
 */
Result verifyImage(const std::vector<std::uint8_t>& bytes, const Policy* policy, bool checkIr);

/** The manifest as the JSON object `--manifest` prints. */
std::string manifestJson(const Manifest& manifest);

/** The manifest as one sorted `key: value` line per field, for a diff. */
std::string manifestText(const Manifest& manifest);

}  // namespace oskelv
