// The WebAssembly entry point of the browser demo (`hosts/wasm`).
//
// The page owns the prompt and the line editor; this file only hands a line to
// the same `ReplSession` the terminal drives, so an entry compiles and runs
// exactly as it does in `oskel`. Output stays on `std::cout`/`std::cerr`: an
// Emscripten module routes both to `Module.print`/`printErr`, which the page
// renders as the terminal's stdout/stderr.
//
// The session is process-lifetime for the same reason the terminal leaks its
// own: a callback the user registered may run from an `atexit` handler, and
// the page keeps the session while it is open.

#if defined(__EMSCRIPTEN__)

#include <emscripten.h>

#include "runtime/repl.h"

namespace {

oskel::ReplSession* session = nullptr;

oskel::ReplSession& ensureSession() {
  if (session == nullptr) {
    // No JIT: it emits x86-64 machine code and has no meaning on wasm, so the
    // session runs interpreted.
    session = new oskel::ReplSession({}, "", false);
    session->greet();
  }
  return *session;
}

}  // namespace

extern "C" {

/// Starts a session (and prints its banner) if one is not running.
EMSCRIPTEN_KEEPALIVE void oskel_repl_start() { ensureSession(); }

/// Feeds one physical line and answers the `ReplSession::Status` ordinal:
/// 0 ready, 1 still open, 2 the session asked to exit.
EMSCRIPTEN_KEEPALIVE int oskel_repl_feed(const char* line) {
  return static_cast<int>(ensureSession().feed(line == nullptr ? "" : line));
}

/// Whether the next line continues the entry in progress.
EMSCRIPTEN_KEEPALIVE int oskel_repl_continuation() {
  return ensureSession().continuation() ? 1 : 0;
}

}  // extern "C"

#endif  // __EMSCRIPTEN__
