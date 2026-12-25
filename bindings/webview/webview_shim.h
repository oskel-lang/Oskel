#pragma once

// The C bridge behind `std/internal/webview.oskl`, the native page engine of
// the SDL3 window backend.
//
// `std.ui.webview.WebView` is a hole in the display list: the widget emits one
// `webview` command and `ui.webviews` answers the visible rectangle of every
// visible view, with the content box the page is laid out in. This bridge turns
// one such entry into a real page on the desktop -- one native view per entry,
// positioned from the display list, cropped by the visible rectangle and
// destroyed when the list loses it.
//
// The bridge is deliberately *header-free* on every platform: it resolves the
// toolkit at run time (`dlopen` on Linux, `LoadLibrary` on Windows, the
// Objective-C runtime on macOS), so building the engine never needs the
// toolkit's development package and a machine without it keeps the widget's
// frame and placeholder. `oskel_webview_available` answers whether a page can
// be shown at all, and `oskel_webview_reason` says why not.
//
// Coordinates are device pixels. The caller (`std/internal/webview.oskl`)
// computes absolute screen rectangles from the window origin and the display
// list, so the bridge only moves, sizes and crops. A backend whose view is a
// *child* of the window (Win32, Cocoa) subtracts the window origin that
// `oskel_webview_window` reports; one that owns a top-level window of its own
// (X11) uses the screen rectangle as it stands.
#ifdef __cplusplus
extern "C" {
#endif

/** One embedded view. An opaque handle owned by the caller. */
typedef struct OskelWebview OskelWebview;

/** `oskel_webview_open` kind: the parent is an X11 window id. */
#define OSKEL_WEBVIEW_WINDOW_X11 1
/** `oskel_webview_open` kind: the parent is a Win32 `HWND`. */
#define OSKEL_WEBVIEW_WINDOW_WIN32 2
/** `oskel_webview_open` kind: the parent is an `NSWindow*`. */
#define OSKEL_WEBVIEW_WINDOW_COCOA 3

/**
 * Whether a page can be embedded on this machine: the toolkit is installed and
 * the session can host it. Answers 0 when the caller must keep the placeholder.
 */
int oskel_webview_available(void);

/** Why `oskel_webview_available` answered 0; an empty string when it answered 1. */
const char* oskel_webview_reason(void);

/**
 * Attaches the engine to the window that owns the frame. `native_window` is the
 * handle the platform names (`kind`); every later view is positioned relative to
 * it. Answers 1 on success. Calling it twice is harmless.
 */
int oskel_webview_open(void* native_window, int kind);

/**
 * Reports where the frame's window is and how big it is. The window loop calls
 * it once per frame, before `oskel_webview_place`: `origin_x`/`origin_y` are the
 * window's position on screen (device pixels), `width`/`height` its client area
 * and `scale` its pixel ratio (device pixels per layout point, 1.0 on a
 * standard-density display).
 *
 * It is one global call rather than extra arguments on `oskel_webview_place`
 * because that function already carries the eight register-sized values the
 * Oskel FFI accepts. Each backend takes what it needs: X11 adds the origin to
 * the screen rectangle, Cocoa subtracts it and divides by `scale` (an `NSView`
 * frame is in points, with the origin at the bottom-left), Win32 subtracts it
 * and keeps pixels, and only X11 multiplies the page zoom by `scale` -- the
 * toolkits that are DPI-aware themselves would scale twice.
 */
void oskel_webview_window(int origin_x, int origin_y, int width, int height, double scale);

/** Pumps one toolkit iteration. The window loop calls it once per frame. */
void oskel_webview_pump(void);

/**
 * Creates one empty view, hidden until `oskel_webview_show`, under the page's
 * confinement policy.
 *
 * `sandbox` is part of what the view *is*, not a setting applied afterwards:
 * a backend that needs a different toolkit object to confine a page (an
 * ephemeral WebKit context, a non-persistent `WKWebsiteDataStore`) builds it
 * here, once, instead of rebuilding a live page. A policy change is therefore a
 * new view, which is what the reconciliation already does when a slot's policy
 * changes.
 *
 * The guarantee set is fixed and small. Each name below is also what
 * `oskel_webview_sandbox_gaps` reports when a backend cannot enforce it:
 *
 *   - `script`: the page runs script only when the program allowed it
 *     (`oskel_webview_load`'s `scripts`).
 *   - `ui`: no developer tools, no host objects, no default context menus.
 *   - `dialogs`: the page cannot open a script dialog.
 *   - `files`: a `file` source grants read access to its own directory only.
 *   - `storage`: nothing the page stores reaches the disk.
 *
 * `script` and `ui` are the core: every backend enforces them, so a sandboxed
 * view never runs script a program did not allow. The other three are reported
 * by name, because a toolkit that cannot express one must say so instead of
 * claiming it -- the engine warns once on stderr and a program reads the same
 * list through `std.internal.webview.sandboxGaps()`.
 */
OskelWebview* oskel_webview_create(int sandbox);

/**
 * The sandbox guarantees this backend cannot enforce, comma-separated, and an
 * empty string when it enforces all five. The answer describes the backend, not
 * a view, and is stable for the life of the process.
 *
 * A `dialogs` or `storage` entry is a gap a program can live with; a `script` or
 * `ui` entry would mean a backend that cannot sandbox at all, which is why they
 * are not in this list today.
 */
const char* oskel_webview_sandbox_gaps(void);

/**
 * Loads `source` in `view`. `mode` is the command's `size`: 0 a URL, 1 a file,
 * 2 an inline document. `scripts` allows the page to run script, `transparent`
 * makes the page background transparent and `zoom` is the page scale the
 * program asked for (1.0 is the document's own; the backend applies the
 * window's pixel ratio where its toolkit needs it). A view that is already
 * showing that source is left alone, so a program that does not navigate costs
 * no reload. Answers 1 when the page was (re)loaded.
 */
int oskel_webview_load(OskelWebview* view, const char* source, int mode, int scripts,
                       int transparent, double zoom);

/**
 * Positions the view. `x`/`y`/`w`/`h` are the visible rectangle in screen
 * pixels (a child view subtracts the window origin `oskel_webview_window`
 * reported) and `content_w`/`content_h` the widget's own box, which is what the
 * page is laid out in. A clipped view is cropped, not resized: the page keeps
 * `content_w` by `content_h` and is offset inside the visible rectangle by
 * `oskel_webview_content`. `radius` rounds the corners; 0 is a plain
 * rectangle.
 *
 * The pair of calls, rather than one ten-argument function, is what keeps every
 * bridge call inside the eight register-sized values the Oskel FFI accepts.
 */
void oskel_webview_place(OskelWebview* view, int x, int y, int w, int h, int content_w,
                         int content_h, int radius);

/**
 * Sets where the page's own box starts on screen (`content_x`/`content_y`), so
 * the crop offset is its distance from the visible rectangle's top-left. A view
 * that is not clipped passes the rectangle's own origin.
 */
void oskel_webview_content(OskelWebview* view, int content_x, int content_y);

/** Shows or hides the view without dropping the page it holds. */
void oskel_webview_show(OskelWebview* view, int shown);

/** Destroys the view and its page. The handle is invalid afterwards. */
void oskel_webview_destroy(OskelWebview* view);

/** Destroys every view and detaches the engine. */
void oskel_webview_close(void);

/** Live view count, a probe for the window test. */
int oskel_webview_views(void);

/** Number of loads the engine performed, a probe for the window test. */
int oskel_webview_loads(void);

/** Views whose page is still loading, a probe for the window test. */
int oskel_webview_loading(void);

/** The toolkit's last failure text; empty when nothing failed. */
const char* oskel_webview_last_error(void);

#ifdef __cplusplus
}
#endif
