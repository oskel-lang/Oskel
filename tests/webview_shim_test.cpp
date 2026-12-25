// The page engine's bridge, exercised on its own: no window, no program. What it
// pins is the state every platform starts in -- a machine with no toolkit (or no
// display) must answer "unavailable" and say why, opening a window handle that
// is not there must be a clean refusal, and every entry point must take a null
// view without crashing -- because the window loop calls it once per frame
// whether or not a page can be embedded.
//
// The three real engines are driven by `oskel.build_hosted_webview_window`,
// which needs a window server and the toolkit; this test is the half that has to
// hold on a machine with neither, and it is what keeps a refusal a clean answer
// rather than a crash in a loop that runs sixty times a second.
#include "webview_shim.h"

#include <cstdio>
#include <cstring>

namespace {

int failures = 0;

void check(bool condition, const char* name) {
  if (!condition) {
    std::fprintf(stderr, "webview_shim_test: %s\n", name);
    ++failures;
  }
}

}  // namespace

int main() {
  const int available = oskel_webview_available();
  check(available == 0 || available == 1, "available() is a flag");
  const char* reason = oskel_webview_reason();
  check(reason != nullptr, "reason() answers a string");
  if (available == 0) {
    check(reason != nullptr && reason[0] != '\0', "an unavailable engine says why");
  }

  // The sandbox probe answers a string on every platform, and a gap it names is
  // one of the five guarantees the contract defines -- never a stray word, which
  // is what a program reads to decide whether the confinement it asked for is
  // the one it got.
  const char* gaps = oskel_webview_sandbox_gaps();
  check(gaps != nullptr, "sandboxGaps() answers a string");
  if (gaps != nullptr) {
    const char* known[] = {"script", "ui", "dialogs", "files", "storage"};
    const char* cursor = gaps;
    while (*cursor != '\0') {
      const char* comma = cursor;
      while (*comma != '\0' && *comma != ',') ++comma;
      const size_t length = static_cast<size_t>(comma - cursor);
      bool matched = false;
      for (const char* name : known) {
        if (std::strlen(name) == length && std::strncmp(name, cursor, length) == 0) matched = true;
      }
      check(matched, "every sandbox gap names a guarantee");
      cursor = *comma == ',' ? comma + 1 : comma;
    }
  }

  // The core guarantees are the two every backend must have: a gap there would
  // mean an engine that cannot confine a page at all, and the contract says that
  // is not a state a shipped backend is allowed to be in.
  check(gaps == nullptr || std::strstr(gaps, "script") == nullptr, "every backend confines script");
  check(gaps == nullptr || std::strstr(gaps, "ui") == nullptr, "every backend hides its ui");

  // The frame's window has no handle yet, so an open is refused on every
  // platform -- and reporting where the window is without one is a no-op.
  oskel_webview_window(0, 0, 320, 200, 1.0);
  check(oskel_webview_open(nullptr, OSKEL_WEBVIEW_WINDOW_X11) == 0, "open() refuses a null X11 id");
  check(oskel_webview_open(nullptr, OSKEL_WEBVIEW_WINDOW_WIN32) == 0, "open() refuses a null HWND");
  check(oskel_webview_open(nullptr, OSKEL_WEBVIEW_WINDOW_COCOA) == 0,
        "open() refuses a null NSWindow");

  // A null view is a no-op: `create` fails before the window has a page engine,
  // and the loop keeps calling the rest with what it holds. The policy argument
  // does not change that -- a confined view is no more creatable than an open one.
  check(oskel_webview_create(1) == nullptr, "create() refuses a sandboxed view without a window");
  check(oskel_webview_create(0) == nullptr, "create() refuses an open view without a window");
  check(oskel_webview_load(nullptr, "<p>x</p>", 2, 0, 0, 1.0) == 0, "load() rejects a null view");
  oskel_webview_place(nullptr, 0, 0, 10, 10, 10, 10, 0);
  oskel_webview_content(nullptr, 0, 0);
  oskel_webview_show(nullptr, 1);
  oskel_webview_destroy(nullptr);
  oskel_webview_pump();
  check(oskel_webview_views() == 0, "nothing is embedded before the window opens");
  check(oskel_webview_loading() == 0, "nothing is loading before the window opens");
  check(oskel_webview_loads() == 0, "no page was loaded before the window opens");
  check(oskel_webview_last_error() != nullptr, "lastError() answers a string");

  // Closing a bridge that never opened is harmless, which is what the window's
  // `defer` relies on.
  oskel_webview_close();
  check(oskel_webview_views() == 0, "closing an unopened bridge keeps no views");

  return failures == 0 ? 0 : 1;
}
