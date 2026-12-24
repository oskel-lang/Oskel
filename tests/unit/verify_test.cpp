// Tests for `oskelv`'s checks: Level 2 of the bytecode verification
// (src/frontend/verify.cpp; DEVELOPMENT.md records the two levels).
//
// The end-to-end half lives in `tests/verify_image.cmake`, which drives the real
// binary over real images. This half is the part a process boundary makes
// awkward: byte-level corruption, the policy grammar, and the one shape that
// motivated the whole tool -- an image whose `asm fn` body the assembler would
// refuse, which `oskelc -c` happily writes because compiling to bytecode never
// assembles a body.
//
// A checker that accepts everything is worse than none, so every rule has a case
// that must be rejected.

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "bytecode.h"
#include "bytecode_io.h"
#include "compiler.h"
#include "frontend/lexer.h"
#include "frontend/parser.h"
#include "frontend/verify.h"

namespace {

Bytecode compileLoose(const std::string& source) {
  Parser parser(lex(source), "verify_test.oskl");
  StmtPtr program = parser.parseProgram();
  Compiler compiler;
  compiler.setStrictTypes(false);
  return compiler.compile(program);
}

std::vector<std::uint8_t> imageOf(const std::string& source, std::uint32_t needs = 0) {
  return writeBytecodeImage(compileLoose(source), needs);
}

std::string firstViolation(const oskelv::Result& result) {
  if (!result.violations.empty()) {
    return result.violations.front().where + ": " + result.violations.front().message;
  }
  if (!result.refusals.empty()) return "refused: " + result.refusals.front().message;
  return "none";
}

void patchU32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    bytes[offset + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value >> (8 * i));
  }
}

bool mentions(const std::vector<oskelv::Violation>& violations, const std::string& needle) {
  for (const oskelv::Violation& violation : violations) {
    if (violation.message.find(needle) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

// --- a sound image verifies -------------------------------------------------

TEST(VerifyTest, CleanImageVerifies) {
  const auto result = oskelv::verifyImage(imageOf("let x = 1 + 2;\nprint(x);\n"), nullptr,
                                          /*checkIr=*/true);
  EXPECT_TRUE(result.violations.empty()) << firstViolation(result);
  EXPECT_TRUE(result.refusals.empty());
  EXPECT_EQ(result.manifest.version, kOskcVersion);
  EXPECT_EQ(result.manifest.needs, 0u);
  EXPECT_EQ(result.manifest.abi, 0u);
  EXPECT_TRUE(result.manifest.externs.empty());
}

TEST(VerifyTest, EveryOpcodeTheCorpusUsesLiftsToAVerifiedSsa) {
  // The IR check is the half a loader never makes, so it gets a program with a
  // loop, a call, a collection and a class rather than a `print` only.
  const auto result = oskelv::verifyImage(imageOf("class P {\n"
                                                  "  x: int;\n"
                                                  "  fn init(x: int) { self.x = x; }\n"
                                                  "  fn get(): int { return self.x; }\n"
                                                  "}\n"
                                                  "let xs = [1, 2, 3];\n"
                                                  "var total = 0;\n"
                                                  "for v in xs { total = total + v; }\n"
                                                  "print(P(total).get());\n"),
                                          nullptr, /*checkIr=*/true);
  EXPECT_TRUE(result.violations.empty()) << firstViolation(result);
}

// --- the shape that motivated the tool --------------------------------------

TEST(VerifyTest, AsmBodyEndingInRetIsRejected) {
  const auto result = oskelv::verifyImage(
      imageOf("asm fn bad(): int64 {\n  mov rax, 1;\n  ret;\n}\nprint(1);\n"), nullptr,
      /*checkIr=*/false);
  ASSERT_FALSE(result.violations.empty());
  EXPECT_TRUE(mentions(result.violations, "epilogue")) << firstViolation(result);
}

TEST(VerifyTest, AsmBodyWritingTheFrameRegisterIsRejected) {
  const auto result = oskelv::verifyImage(
      imageOf("asm fn bad(): int64 {\n  mov rsp, rax;\n  mov rax, 1;\n}\nprint(1);\n"), nullptr,
      /*checkIr=*/false);
  ASSERT_FALSE(result.violations.empty());
  EXPECT_TRUE(mentions(result.violations, "rbp or rsp")) << firstViolation(result);
}

TEST(VerifyTest, AsmBodyTheAssemblerAcceptsVerifies) {
  const auto result =
      oskelv::verifyImage(imageOf("asm fn fine(): int64 {\n  mov rax, 7;\n}\nprint(1);\n"), nullptr,
                          /*checkIr=*/false);
  EXPECT_TRUE(result.violations.empty()) << firstViolation(result);
}

// --- byte-level corruption --------------------------------------------------

TEST(VerifyTest, TruncatedImageIsRejected) {
  const auto image = imageOf("print(1);\n");
  for (const std::size_t cut : {std::size_t{0}, std::size_t{3}, std::size_t{10}, std::size_t{19},
                                image.size() / 2, image.size() - 1}) {
    const std::vector<std::uint8_t> broken(image.begin(), image.begin() + cut);
    EXPECT_THROW(oskelv::verifyImage(broken, nullptr, false), BytecodeIoError)
        << "cut at " << cut << " of " << image.size();
  }
}

TEST(VerifyTest, BadMagicIsRejected) {
  auto image = imageOf("print(1);\n");
  image[0] = 'X';
  EXPECT_THROW(oskelv::verifyImage(image, nullptr, false), BytecodeIoError);
}

TEST(VerifyTest, UnknownVersionIsRejected) {
  auto image = imageOf("print(1);\n");
  patchU32(image, 4, kOskcVersion + 1);
  EXPECT_THROW(oskelv::verifyImage(image, nullptr, false), BytecodeIoError);
}

TEST(VerifyTest, ReservedHeaderFlagsAreRejected) {
  auto image = imageOf("print(1);\n");
  patchU32(image, 8, 1);
  EXPECT_THROW(oskelv::verifyImage(image, nullptr, false), BytecodeIoError);
}

// --- the manifest -----------------------------------------------------------

TEST(VerifyTest, ManifestReportsTheNeedsBits) {
  auto image = imageOf("print(1);\n", kOskcNeedsProcess | kOskcNeedsTls);
  const auto result = oskelv::verifyImage(image, nullptr, false);
  EXPECT_TRUE(result.violations.empty()) << firstViolation(result);
  EXPECT_EQ(result.manifest.needs, kOskcNeedsProcess | kOskcNeedsTls);
  const std::string json = oskelv::manifestJson(result.manifest);
  EXPECT_NE(json.find("\"Process\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"Tls\""), std::string::npos) << json;
  const std::string text = oskelv::manifestText(result.manifest);
  EXPECT_NE(text.find("needs: Process, Tls"), std::string::npos) << text;
}

TEST(VerifyTest, ManifestReportsAnExtern) {
  const auto result = oskelv::verifyImage(
      imageOf("extern \"C\" {\n  fn abs(x: int): int;\n}\nprint(abs(-3));\n"), nullptr, false);
  EXPECT_TRUE(result.violations.empty()) << firstViolation(result);
  ASSERT_EQ(result.manifest.externs.size(), 1u);
  EXPECT_EQ(result.manifest.externs.front(), "abs");
  EXPECT_NE(oskelv::manifestText(result.manifest).find("extern: abs"), std::string::npos);
}

// --- the policy grammar -----------------------------------------------------

TEST(VerifyTest, PolicyParsesRules) {
  oskelv::Policy policy;
  EXPECT_EQ(
      oskelv::parsePolicy("# a comment\ndefault deny\nallow needs Process Sdl\ndeny extern system\n"
                          "allow native print\n",
                          policy),
      "");
  EXPECT_TRUE(policy.defaultSet);
  EXPECT_FALSE(policy.defaultAllow);
  EXPECT_NE(policy.allowedNeeds & kOskcNeedsProcess, 0u);
  EXPECT_NE(policy.allowedNeeds & kOskcNeedsSdl, 0u);
  EXPECT_EQ(policy.deniedNeeds, 0u);
  ASSERT_EQ(policy.deniedExterns.size(), 1u);
  EXPECT_EQ(policy.deniedExterns.front(), "system");
  ASSERT_EQ(policy.allowedNatives.size(), 1u);
}

TEST(VerifyTest, PolicyRequiresADefault) {
  oskelv::Policy policy;
  const std::string error = oskelv::parsePolicy("allow needs Process\n", policy);
  EXPECT_NE(error.find("default"), std::string::npos) << error;
}

TEST(VerifyTest, PolicyRejectsAnUnknownRule) {
  oskelv::Policy policy;
  EXPECT_NE(
      oskelv::parsePolicy("default allow\npermit needs Process\n", policy).find("unknown rule"),
      std::string::npos);
}

TEST(VerifyTest, PolicyRejectsAnUnknownKind) {
  oskelv::Policy policy;
  EXPECT_NE(oskelv::parsePolicy("default allow\nallow socket Sdl\n", policy).find("unknown kind"),
            std::string::npos);
}

TEST(VerifyTest, PolicyRejectsAnUnknownRequirement) {
  oskelv::Policy policy;
  EXPECT_NE(oskelv::parsePolicy("default allow\nallow needs Network\n", policy)
                .find("unknown requirement"),
            std::string::npos);
}

// --- the policy check -------------------------------------------------------

TEST(VerifyTest, DenyAllAcceptsAnImageWithNothingToDeny) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = false;
  const auto result = oskelv::verifyImage(imageOf("print(1);\n"), &policy, false);
  EXPECT_TRUE(result.refusals.empty());
}

TEST(VerifyTest, DenyAllRejectsARequirementBit) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = false;
  const auto result =
      oskelv::verifyImage(imageOf("print(1);\n", kOskcNeedsProcess), &policy, false);
  ASSERT_EQ(result.refusals.size(), 1u);
  EXPECT_NE(result.refusals.front().message.find("Process"), std::string::npos);
  EXPECT_TRUE(result.violations.empty());
}

TEST(VerifyTest, AllowAllWithAnExplicitDenyRejectsTheBit) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = true;
  policy.deniedNeeds = kOskcNeedsSockets;
  const auto result =
      oskelv::verifyImage(imageOf("print(1);\n", kOskcNeedsSockets), &policy, false);
  ASSERT_EQ(result.refusals.size(), 1u);
  EXPECT_NE(result.refusals.front().message.find("Sockets"), std::string::npos);
}

TEST(VerifyTest, AllowAllAcceptsTheBit) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = true;
  const auto result =
      oskelv::verifyImage(imageOf("print(1);\n", kOskcNeedsSockets), &policy, false);
  EXPECT_TRUE(result.refusals.empty());
}

TEST(VerifyTest, DenyAllRejectsAnExtern) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = false;
  const auto result = oskelv::verifyImage(
      imageOf("extern \"C\" {\n  fn abs(x: int): int;\n}\nprint(abs(-3));\n"), &policy, false);
  ASSERT_EQ(result.refusals.size(), 1u);
  EXPECT_NE(result.refusals.front().message.find("'abs'"), std::string::npos);
}

TEST(VerifyTest, AnExplicitAllowBeatsTheDefault) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = false;
  policy.allowedExterns = {"abs"};
  const auto result = oskelv::verifyImage(
      imageOf("extern \"C\" {\n  fn abs(x: int): int;\n}\nprint(abs(-3));\n"), &policy, false);
  EXPECT_TRUE(result.refusals.empty());
}

TEST(VerifyTest, ADenyBeatsAnAllowOfTheSameName) {
  oskelv::Policy policy;
  policy.defaultSet = true;
  policy.defaultAllow = true;
  policy.allowedExterns = {"abs"};
  policy.deniedExterns = {"abs"};
  const auto result = oskelv::verifyImage(
      imageOf("extern \"C\" {\n  fn abs(x: int): int;\n}\nprint(abs(-3));\n"), &policy, false);
  ASSERT_EQ(result.refusals.size(), 1u);
}
