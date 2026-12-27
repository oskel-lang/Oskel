// Behavioural tests for the interactive session shared by the terminal REPL
// and a host that renders it elsewhere (the WebAssembly page).
//
// Every case drives `ReplSession::feed` exactly like the terminal loop does --
// one physical line at a time -- and reads the session's own output, so a
// change to the parser/compiler hand-off, the `incomplete` detection or a
// command is caught here instead of only by typing at a prompt.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "runtime/repl.h"

namespace {

// Owns a session and captures the two streams it prints to. The terminal host
// only forwards lines and prints the prompt, so the captured text is the whole
// observable behaviour of an entry.
struct Harness {
  oskel::ReplSession session;
  std::ostringstream out;
  std::ostringstream err;
  std::streambuf* savedOut;
  std::streambuf* savedErr;

  Harness() : session({}, "", false), savedOut(std::cout.rdbuf()), savedErr(std::cerr.rdbuf()) {
    std::cout.rdbuf(out.rdbuf());
    std::cerr.rdbuf(err.rdbuf());
  }

  ~Harness() {
    std::cout.rdbuf(savedOut);
    std::cerr.rdbuf(savedErr);
  }

  oskel::ReplSession::Status feed(const std::string& line) { return session.feed(line); }

  std::string stdoutText() { return out.str(); }
  std::string stderrText() { return err.str(); }

  void clear() {
    out.str("");
    out.clear();
    err.str("");
    err.clear();
  }
};

void expectContains(const std::string& text, const std::string& needle) {
  EXPECT_NE(text.find(needle), std::string::npos) << "missing '" << needle << "' in:\n" << text;
}

TEST(ReplSession, ExpressionPrintsItsValue) {
  Harness h;
  EXPECT_EQ(h.feed("1 + 2"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "3\n");
  EXPECT_TRUE(h.stderrText().empty());
}

TEST(ReplSession, ValueStaysInUnderscore) {
  Harness h;
  h.feed("let x = 5;");
  EXPECT_EQ(h.stdoutText(), "") << "a declaration prints nothing";
  h.feed("x * 2");
  EXPECT_EQ(h.stdoutText(), "10\n");
  h.clear();
  h.feed("_");
  EXPECT_EQ(h.stdoutText(), "10\n");
}

TEST(ReplSession, MultilineFunctionRunsAfterItsClosingBrace) {
  Harness h;
  EXPECT_EQ(h.feed("fn add(a: int, b: int): int {"), oskel::ReplSession::Status::Incomplete);
  EXPECT_TRUE(h.session.continuation());
  EXPECT_EQ(h.feed("  return a + b;"), oskel::ReplSession::Status::Incomplete);
  EXPECT_EQ(h.feed("}"), oskel::ReplSession::Status::Ready);
  EXPECT_FALSE(h.session.continuation());
  EXPECT_EQ(h.feed("add(2, 3)"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "5\n");
}

TEST(ReplSession, UnterminatedStringAsksForTheRest) {
  Harness h;
  EXPECT_EQ(h.feed("\"abc"), oskel::ReplSession::Status::Incomplete);
  EXPECT_EQ(h.feed("def\""), oskel::ReplSession::Status::Ready);
  expectContains(h.stdoutText(), "abc\\ndef");
  EXPECT_TRUE(h.stderrText().empty());
}

TEST(ReplSession, CompileErrorClearsTheEntry) {
  Harness h;
  EXPECT_EQ(h.feed("let bad = ;"), oskel::ReplSession::Status::Ready);
  expectContains(h.stderrText(), "expected an expression");
  EXPECT_FALSE(h.session.continuation()) << "a rejected entry must not poison the next one";
  h.clear();
  EXPECT_EQ(h.feed("1 + 1"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "2\n");
}

TEST(ReplSession, RuntimeErrorKeepsTheSessionUsable) {
  Harness h;
  EXPECT_EQ(h.feed("missing"), oskel::ReplSession::Status::Ready);
  expectContains(h.stderrText(), "undefined variable 'missing'");
  h.clear();
  EXPECT_EQ(h.feed("1 + 1"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "2\n");
}

TEST(ReplSession, BlankLineAbandonsAnOpenEntry) {
  Harness h;
  EXPECT_EQ(h.feed("if (true) {"), oskel::ReplSession::Status::Incomplete);
  EXPECT_EQ(h.feed("   "), oskel::ReplSession::Status::Ready);
  EXPECT_FALSE(h.session.continuation());
  EXPECT_TRUE(h.stdoutText().empty());
}

TEST(ReplSession, ClassDeclaredAcrossEntriesKeepsItsShape) {
  Harness h;
  EXPECT_EQ(h.feed("class P {"), oskel::ReplSession::Status::Incomplete);
  h.feed("  n: int;");
  h.feed("  fn init(n: int) {");
  h.feed("    self.n = n;");
  h.feed("  }");
  h.feed("  fn twice(): int {");
  h.feed("    return self.n * 2;");
  h.feed("  }");
  EXPECT_EQ(h.feed("}"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.feed("let p = P(21);"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.feed("p.twice()"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "42\n");
  EXPECT_TRUE(h.stderrText().empty());
}

TEST(ReplSession, ImportResolvesTheStandardLibrary) {
  Harness h;
  EXPECT_EQ(h.feed("import std.math;"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.feed("floor(3.7)"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "3\n");
  EXPECT_TRUE(h.stderrText().empty());
}

TEST(ReplSession, CommandsListClearAndQuit) {
  Harness h;
  EXPECT_EQ(h.feed(":help"), oskel::ReplSession::Status::Ready);
  expectContains(h.stdoutText(), ":vars");
  h.feed("let y = 1;");
  h.clear();
  EXPECT_EQ(h.feed(":vars"), oskel::ReplSession::Status::Ready);
  expectContains(h.stdoutText(), "y: int");
  h.clear();
  EXPECT_EQ(h.feed(":clear"), oskel::ReplSession::Status::Ready);
  expectContains(h.stdoutText(), "all definitions cleared");
  h.clear();
  EXPECT_EQ(h.feed(":vars"), oskel::ReplSession::Status::Ready);
  expectContains(h.stdoutText(), "(no user definitions)");
  EXPECT_EQ(h.feed(":quit"), oskel::ReplSession::Status::Exit);
}

TEST(ReplSession, LoadRunsTheFileInTheSameSession) {
  const std::filesystem::path script =
      std::filesystem::temp_directory_path() / "oskel_repl_session_test.oskl";
  {
    std::ofstream out(script, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.good());
    out << "let loaded = 41;\n";
  }

  Harness h;
  EXPECT_EQ(h.feed(":load " + script.string()), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.feed("loaded + 1"), oskel::ReplSession::Status::Ready);
  EXPECT_EQ(h.stdoutText(), "42\n");
  EXPECT_TRUE(h.stderrText().empty());

  std::error_code ignored;
  std::filesystem::remove(script, ignored);
}

}  // namespace
