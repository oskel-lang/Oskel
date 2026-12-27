#pragma once

#include <memory>
#include <string>
#include <vector>

class VM;

namespace oskel {

/**
 * One interactive session: the compiler state, the VM and the buffer an entry
 * accumulates while it is still open.
 *
 * The terminal loop in `main.cpp` and the WebAssembly host drive the same
 * object, so their parsing, command handling and diagnostics cannot drift.
 * Every message goes to `std::cout`/`std::cerr`; a host that wants to render
 * the session in a page captures both streams instead of formatting the text
 * a second time.
 */
class ReplSession {
 public:
  enum class Status {
    /// The entry ran (or was rejected) and the next line starts a new one.
    Ready,
    /// The line left an unterminated string, block or declaration open: feed
    /// another one.
    Incomplete,
    /// `:quit` (or one of its aliases) asked for the session to end.
    Exit,
  };

  ReplSession(std::vector<std::string> scriptArgs, std::string argv0, bool useJit);
  ~ReplSession();

  ReplSession(const ReplSession&) = delete;
  ReplSession& operator=(const ReplSession&) = delete;

  /// Prints the banner and the `:help` hint, exactly once per session.
  void greet() const;

  /// Feeds one physical line (no trailing newline) and runs the entry it
  /// completes. Diagnostics are printed here, so the caller only renders the
  /// prompt and forwards input.
  Status feed(const std::string& line);

  /// Whether the next line continues the entry in progress (`...>` prompt).
  bool continuation() const;

  /// The VM the session runs on; the caller must not destroy it.
  VM& vm();

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace oskel
