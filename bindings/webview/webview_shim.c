// The native page engine behind `std.internal.webview.oskl`: WebKitGTK 4.1 on
// Linux, and a named refusal on the platforms whose engine is not written yet.
//
// Why a C bridge and not three Oskel modules: the marshalling is Gtk C calls, an
// Objective-C message send or a COM vtable walk, none of which the Oskel FFI
// vocabulary can express. The toolkit is resolved at run time so that building
// the engine never needs its development package and a machine without it keeps
// the widget's frame and placeholder.
//
// The Linux view is an undecorated, keep-above `GtkWindow` positioned over the
// SDL3 window in screen coordinates. The visible rectangle is the window: the
// page is laid out in a `GtkScrolledWindow` whose child keeps the widget's own
// box and whose adjustments carry the crop offset, which is what makes a
// scrolled view crop instead of reflow -- the same contract the browser host
// implements with a clipping `<div>` around an `<iframe>`.
#include "webview_shim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define OSKEL_WEBVIEW_PLATFORM "win32"
#elif defined(__APPLE__)
#define OSKEL_WEBVIEW_PLATFORM "macos"
#else
#define OSKEL_WEBVIEW_PLATFORM "linux"
#endif

// The reason text a platform without an engine reports. It is part of the
// contract the window test pins, so it names the toolkit and why it is absent
// instead of saying "unsupported".
#if defined(_WIN32)
#define OSKEL_WEBVIEW_UNAVAILABLE                                                      \
  "the Windows page engine (WebView2) is not written yet (docs/BACKLOG.md section 20 " \
  "item 74); "                                                                         \
  "the widget keeps its placeholder"
#elif defined(__APPLE__)
#define OSKEL_WEBVIEW_UNAVAILABLE                                                     \
  "the macOS page engine (WKWebView) is not written yet (docs/BACKLOG.md section 20 " \
  "item 74); "                                                                        \
  "the widget keeps its placeholder"
#endif

static char g_reason[512];
static char g_error[512];
static int g_views = 0;
static int g_loads = 0;

static void set_text(char* target, size_t size, const char* text) {
  if (size == 0) return;
  snprintf(target, size, "%s", text ? text : "");
}

int oskel_webview_views(void) { return g_views; }

int oskel_webview_loads(void) { return g_loads; }

const char* oskel_webview_last_error(void) { return g_error; }

#if !defined(_WIN32) && !defined(__APPLE__)

// --------------------------------------------------------------------------- Linux
//
// GTK3 and WebKitGTK 4.1 are reached through `dlopen`, so this file compiles and
// links with no toolkit development package. The declarations below are the
// subset of the two libraries' ABI the engine uses; every type is opaque
// because the bridge only passes pointers back to the library that made them.

#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <unistd.h>

// `<limits.h>` only publishes `PATH_MAX` with the POSIX extensions, so a strict
// `-std=c11` build does not see it. The engine only needs a bound for the
// absolute path a relative `file` source turns into.
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct GtkWidget GtkWidget;
typedef struct GtkWindow GtkWindow;
typedef struct GtkScrolledWindow GtkScrolledWindow;
typedef struct GtkAdjustment GtkAdjustment;
typedef struct GdkWindow GdkWindow;
typedef struct GdkScreen GdkScreen;
typedef struct GdkVisual GdkVisual;
typedef struct WebKitWebView WebKitWebView;
typedef struct WebKitSettings WebKitSettings;
typedef struct CairoRegion CairoRegion;

/** `GdkRGBA` (GTK3): four doubles. */
typedef struct {
  double red;
  double green;
  double blue;
  double alpha;
} GdkRGBACompat;

/** `cairo_rectangle_int_t`: four 32-bit integers. */
typedef struct {
  int x;
  int y;
  int width;
  int height;
} CairoRectCompat;

/**
 * `GdkGeometry` (GTK3, `gdk/gdkwindow.h`): eight `gint`, two `gdouble` and the
 * `GdkGravity` enum. Only `max_width`/`max_height` are used, through
 * `GDK_HINT_MAX_SIZE`; the window refuses to grow to the child's requisition
 * otherwise, which is what a view smaller than its page needs.
 */
typedef struct {
  int min_width;
  int min_height;
  int max_width;
  int max_height;
  int base_width;
  int base_height;
  int width_inc;
  int height_inc;
  double min_aspect;
  double max_aspect;
  int win_gravity;
} GdkGeometryCompat;

// The enum values the engine passes, copied from GTK3's public headers.
#define GTK_WINDOW_TOPLEVEL 0
#define GTK_POLICY_NEVER 0
#define GDK_HINT_MAX_SIZE (1 << 2)

struct Toolkit {
  void* gtk;
  void* webkit;
  void* cairo;
  int (*gtk_init_check)(int*, char***);
  int (*gtk_events_pending)(void);
  int (*gtk_main_iteration_do)(int);
  GtkWidget* (*gtk_window_new)(int);
  void (*gtk_window_set_decorated)(GtkWindow*, int);
  void (*gtk_window_set_keep_above)(GtkWindow*, int);
  void (*gtk_window_set_skip_taskbar_hint)(GtkWindow*, int);
  void (*gtk_window_set_skip_pager_hint)(GtkWindow*, int);
  void (*gtk_window_set_geometry_hints)(GtkWindow*, GtkWidget*, GdkGeometryCompat*, unsigned);
  void (*gtk_window_move)(GtkWindow*, int, int);
  void (*gtk_window_resize)(GtkWindow*, int, int);
  void (*gtk_container_add)(void*, GtkWidget*);
  GtkWidget* (*gtk_scrolled_window_new)(GtkAdjustment*, GtkAdjustment*);
  void (*gtk_scrolled_window_set_policy)(GtkScrolledWindow*, int, int);
  void (*gtk_scrolled_window_set_propagate_natural_width)(GtkScrolledWindow*, int);
  void (*gtk_scrolled_window_set_propagate_natural_height)(GtkScrolledWindow*, int);
  GtkAdjustment* (*gtk_scrolled_window_get_hadjustment)(GtkScrolledWindow*);
  GtkAdjustment* (*gtk_scrolled_window_get_vadjustment)(GtkScrolledWindow*);
  void (*gtk_adjustment_set_value)(GtkAdjustment*, double);
  void (*gtk_widget_set_size_request)(GtkWidget*, int, int);
  void (*gtk_widget_show_all)(GtkWidget*);
  void (*gtk_widget_hide)(GtkWidget*);
  void (*gtk_widget_destroy)(GtkWidget*);
  GdkWindow* (*gtk_widget_get_window)(GtkWidget*);
  void (*gtk_widget_shape_combine_region)(GtkWidget*, CairoRegion*);
  void (*gtk_widget_set_visual)(GtkWidget*, GdkVisual*);
  void (*gdk_window_resize)(GdkWindow*, int, int);
  void (*gdk_window_raise)(GdkWindow*);
  GdkScreen* (*gdk_screen_get_default)(void);
  GdkVisual* (*gdk_screen_get_rgba_visual)(GdkScreen*);
  GtkWidget* (*webkit_web_view_new)(void);
  void (*webkit_web_view_load_uri)(WebKitWebView*, const char*);
  void (*webkit_web_view_load_html)(WebKitWebView*, const char*, const char*);
  WebKitSettings* (*webkit_web_view_get_settings)(WebKitWebView*);
  void (*webkit_settings_set_enable_javascript)(WebKitSettings*, int);
  void (*webkit_web_view_set_zoom_level)(WebKitWebView*, double);
  void (*webkit_web_view_set_background_color)(WebKitWebView*, const GdkRGBACompat*);
  int (*webkit_web_view_is_loading)(WebKitWebView*);
  CairoRegion* (*cairo_region_create)(void);
  int (*cairo_region_union_rectangle)(CairoRegion*, const CairoRectCompat*);
  void (*cairo_region_destroy)(CairoRegion*);
};

static struct Toolkit tk;
static int g_toolkit_state = 0;  // 0 unknown, 1 ready, -1 unavailable
static unsigned long g_parent = 0;
static int g_open = 0;

struct OskelWebview {
  GtkWidget* window;
  GtkWidget* scrolled;
  GtkWidget* view;
  int source_mode;  // -1 until a page is loaded
  char* source;
  int scripts;
  int transparent;
  double zoom;
  int x, y, w, h;
  int content_x, content_y, content_w, content_h;
  int radius;
  int shown;
  struct OskelWebview* next;
};

static struct OskelWebview* g_list = NULL;

static int toolkit_init(void) {
  if (g_toolkit_state != 0) return g_toolkit_state == 1;
  g_toolkit_state = -1;
  const char* display = getenv("DISPLAY");
  if (display == NULL || display[0] == '\0') {
    set_text(g_reason, sizeof(g_reason), "the page engine needs an X11 display (DISPLAY is unset)");
    return 0;
  }
  tk.gtk = dlopen("libgtk-3.so.0", RTLD_NOW | RTLD_GLOBAL);
  if (tk.gtk == NULL) {
    set_text(g_reason, sizeof(g_reason),
             "the page engine needs GTK3 (libgtk-3.so.0 is not installed)");
    return 0;
  }
  tk.webkit = dlopen("libwebkit2gtk-4.1.so.0", RTLD_NOW | RTLD_GLOBAL);
  if (tk.webkit == NULL) {
    set_text(g_reason, sizeof(g_reason),
             "the page engine needs WebKitGTK 4.1 (libwebkit2gtk-4.1.so.0 is not installed)");
    return 0;
  }
  tk.cairo = dlopen("libcairo.so.2", RTLD_NOW | RTLD_GLOBAL);
  if (tk.cairo == NULL) {
    set_text(g_reason, sizeof(g_reason), "the page engine needs cairo (libcairo.so.2)");
    return 0;
  }
#define RESOLVE(field, handle)                                                                    \
  do {                                                                                            \
    *(void**)(&tk.field) = dlsym((handle), #field);                                               \
    if (tk.field == NULL) {                                                                       \
      snprintf(g_reason, sizeof(g_reason), "the page engine is missing the symbol '%s'", #field); \
      return 0;                                                                                   \
    }                                                                                             \
  } while (0)
  RESOLVE(gtk_init_check, tk.gtk);
  RESOLVE(gtk_events_pending, tk.gtk);
  RESOLVE(gtk_main_iteration_do, tk.gtk);
  RESOLVE(gtk_window_new, tk.gtk);
  RESOLVE(gtk_window_set_decorated, tk.gtk);
  RESOLVE(gtk_window_set_keep_above, tk.gtk);
  RESOLVE(gtk_window_set_skip_taskbar_hint, tk.gtk);
  RESOLVE(gtk_window_set_skip_pager_hint, tk.gtk);
  RESOLVE(gtk_window_set_geometry_hints, tk.gtk);
  RESOLVE(gtk_window_move, tk.gtk);
  RESOLVE(gtk_window_resize, tk.gtk);
  RESOLVE(gtk_container_add, tk.gtk);
  RESOLVE(gtk_scrolled_window_new, tk.gtk);
  RESOLVE(gtk_scrolled_window_set_policy, tk.gtk);
  RESOLVE(gtk_scrolled_window_set_propagate_natural_width, tk.gtk);
  RESOLVE(gtk_scrolled_window_set_propagate_natural_height, tk.gtk);
  RESOLVE(gtk_scrolled_window_get_hadjustment, tk.gtk);
  RESOLVE(gtk_scrolled_window_get_vadjustment, tk.gtk);
  RESOLVE(gtk_adjustment_set_value, tk.gtk);
  RESOLVE(gtk_widget_set_size_request, tk.gtk);
  RESOLVE(gtk_widget_show_all, tk.gtk);
  RESOLVE(gtk_widget_hide, tk.gtk);
  RESOLVE(gtk_widget_destroy, tk.gtk);
  RESOLVE(gtk_widget_get_window, tk.gtk);
  RESOLVE(gtk_widget_shape_combine_region, tk.gtk);
  RESOLVE(gtk_widget_set_visual, tk.gtk);
  RESOLVE(gdk_window_resize, tk.gtk);
  RESOLVE(gdk_window_raise, tk.gtk);
  RESOLVE(gdk_screen_get_default, tk.gtk);
  RESOLVE(gdk_screen_get_rgba_visual, tk.gtk);
  RESOLVE(webkit_web_view_new, tk.webkit);
  RESOLVE(webkit_web_view_load_uri, tk.webkit);
  RESOLVE(webkit_web_view_load_html, tk.webkit);
  RESOLVE(webkit_web_view_get_settings, tk.webkit);
  RESOLVE(webkit_settings_set_enable_javascript, tk.webkit);
  RESOLVE(webkit_web_view_set_zoom_level, tk.webkit);
  RESOLVE(webkit_web_view_set_background_color, tk.webkit);
  RESOLVE(webkit_web_view_is_loading, tk.webkit);
  RESOLVE(cairo_region_create, tk.cairo);
  RESOLVE(cairo_region_union_rectangle, tk.cairo);
  RESOLVE(cairo_region_destroy, tk.cairo);
#undef RESOLVE
  int argc = 0;
  char** argv = NULL;
  if (!tk.gtk_init_check(&argc, &argv)) {
    snprintf(g_reason, sizeof(g_reason), "the page engine could not start GTK3 on display '%s'",
             display);
    return 0;
  }
  g_toolkit_state = 1;
  g_reason[0] = '\0';
  return 1;
}

// A rounded rectangle as a cairo region: one full-width band in the middle and
// two rows of bands per corner. The engine has no cairo path API here because a
// window shape is a region, not a drawing.
static CairoRegion* rounded_region(int w, int h, int radius) {
  CairoRegion* region = tk.cairo_region_create();
  if (region == NULL) return NULL;
  if (radius <= 0 || radius * 2 > w || radius * 2 > h) {
    CairoRectCompat whole = {0, 0, w, h};
    tk.cairo_region_union_rectangle(region, &whole);
    return region;
  }
  CairoRectCompat middle = {0, radius, w, h - radius * 2};
  tk.cairo_region_union_rectangle(region, &middle);
  for (int row = 0; row < radius; row++) {
    double dy = (double)radius - (double)row - 0.5;
    double dx = (double)radius - sqrt((double)radius * (double)radius - dy * dy);
    int inset = (int)(dx + 0.5);
    if (inset > radius) inset = radius;
    CairoRectCompat top = {inset, row, w - inset * 2, 1};
    CairoRectCompat bottom = {inset, h - 1 - row, w - inset * 2, 1};
    tk.cairo_region_union_rectangle(region, &top);
    tk.cairo_region_union_rectangle(region, &bottom);
  }
  return region;
}

int oskel_webview_available(void) { return toolkit_init(); }

const char* oskel_webview_reason(void) {
  if (g_toolkit_state == 0) (void)toolkit_init();
  return g_reason;
}

int oskel_webview_open(void* native_window, int kind) {
  if (g_open) return 1;
  if (kind != OSKEL_WEBVIEW_WINDOW_X11) {
    set_text(g_reason, sizeof(g_reason),
             "the page engine needs an X11 window (this SDL driver does not provide one)");
    return 0;
  }
  g_parent = (unsigned long)(size_t)native_window;
  if (g_parent == 0) {
    set_text(g_reason, sizeof(g_reason), "the window has no X11 handle");
    return 0;
  }
  if (!toolkit_init()) return 0;
  g_open = 1;
  return 1;
}

OskelWebview* oskel_webview_create(void) {
  if (!g_open && !toolkit_init()) return NULL;
  struct OskelWebview* view = (struct OskelWebview*)calloc(1, sizeof(*view));
  if (view == NULL) return NULL;
  view->window = tk.gtk_window_new(GTK_WINDOW_TOPLEVEL);
  tk.gtk_window_set_decorated((GtkWindow*)view->window, 0);
  tk.gtk_window_set_keep_above((GtkWindow*)view->window, 1);
  tk.gtk_window_set_skip_taskbar_hint((GtkWindow*)view->window, 1);
  tk.gtk_window_set_skip_pager_hint((GtkWindow*)view->window, 1);
  GdkScreen* screen = tk.gdk_screen_get_default();
  if (screen != NULL) {
    GdkVisual* visual = tk.gdk_screen_get_rgba_visual(screen);
    if (visual != NULL) tk.gtk_widget_set_visual(view->window, visual);
  }
  view->scrolled = tk.gtk_scrolled_window_new(NULL, NULL);
  tk.gtk_scrolled_window_set_policy((GtkScrolledWindow*)view->scrolled, GTK_POLICY_NEVER,
                                    GTK_POLICY_NEVER);
  tk.gtk_scrolled_window_set_propagate_natural_width((GtkScrolledWindow*)view->scrolled, 0);
  tk.gtk_scrolled_window_set_propagate_natural_height((GtkScrolledWindow*)view->scrolled, 0);
  tk.gtk_container_add((void*)view->window, view->scrolled);
  view->view = tk.webkit_web_view_new();
  tk.gtk_container_add((void*)view->scrolled, view->view);
  view->source_mode = -1;
  view->zoom = 1.0;
  view->w = 1;
  view->h = 1;
  // A window without a maximum refuses to shrink below the page it holds, so
  // the visible rectangle could never crop it. `place` narrows this further.
  GdkGeometryCompat geometry;
  memset(&geometry, 0, sizeof(geometry));
  geometry.max_width = 1;
  geometry.max_height = 1;
  tk.gtk_window_set_geometry_hints((GtkWindow*)view->window, NULL, &geometry, GDK_HINT_MAX_SIZE);
  GdkWindow* gdk = tk.gtk_widget_get_window(view->window);
  if (gdk != NULL) tk.gdk_window_resize(gdk, 1, 1);
  view->next = g_list;
  g_list = view;
  g_views++;
  return view;
}

static void unlink_view(struct OskelWebview* view) {
  struct OskelWebview** cursor = &g_list;
  while (*cursor != NULL) {
    if (*cursor == view) {
      *cursor = view->next;
      return;
    }
    cursor = &(*cursor)->next;
  }
}

int oskel_webview_load(OskelWebview* view, const char* source, int mode, int scripts,
                       int transparent, double zoom) {
  if (view == NULL) return 0;
  const char* text = source != NULL ? source : "";
  int reload = view->source_mode != mode || view->source == NULL ||
               strcmp(view->source, text) != 0 || view->transparent != transparent;
  WebKitWebView* web = (WebKitWebView*)view->view;
  WebKitSettings* settings = tk.webkit_web_view_get_settings(web);
  if (settings != NULL) tk.webkit_settings_set_enable_javascript(settings, scripts ? 1 : 0);
  if (zoom > 0.0) tk.webkit_web_view_set_zoom_level(web, zoom);
  GdkRGBACompat background = {1.0, 1.0, 1.0, transparent ? 0.0 : 1.0};
  tk.webkit_web_view_set_background_color(web, &background);
  view->scripts = scripts;
  view->transparent = transparent;
  view->zoom = zoom;
  if (!reload) return 0;
  free(view->source);
  view->source = (char*)malloc(strlen(text) + 1);
  if (view->source == NULL) return 0;
  strcpy(view->source, text);
  view->source_mode = mode;
  if (mode == 2) {
    tk.webkit_web_view_load_html(web, text, NULL);
  } else if (mode == 1 && strstr(text, "://") == NULL) {
    // A plain path is what the widget's `file` mode means; WebKit wants a URI.
    char absolute[PATH_MAX * 2];
    const char* path = text;
    if (text[0] != '/') {
      char cwd[PATH_MAX];
      if (getcwd(cwd, sizeof(cwd)) != NULL) {
        size_t cwd_length = strlen(cwd);
        size_t text_length = strlen(text);
        if (cwd_length + 1 + text_length < sizeof(absolute)) {
          memcpy(absolute, cwd, cwd_length);
          absolute[cwd_length] = '/';
          memcpy(absolute + cwd_length + 1, text, text_length + 1);
          path = absolute;
        }
      }
    }
    static const char kFileScheme[] = "file://";
    char uri[PATH_MAX * 2 + sizeof(kFileScheme)];
    size_t path_length = strlen(path);
    if (path_length + sizeof(kFileScheme) <= sizeof(uri)) {
      memcpy(uri, kFileScheme, sizeof(kFileScheme) - 1);
      memcpy(uri + sizeof(kFileScheme) - 1, path, path_length + 1);
      tk.webkit_web_view_load_uri(web, uri);
    } else {
      tk.webkit_web_view_load_uri(web, text);
    }
  } else {
    tk.webkit_web_view_load_uri(web, text);
  }
  g_loads++;
  return 1;
}

// Applies the crop: the page keeps its own box and the visible rectangle cuts
// it, so a scroll step never reflows the document.
static void apply_crop(struct OskelWebview* view) {
  GtkAdjustment* horizontal =
      tk.gtk_scrolled_window_get_hadjustment((GtkScrolledWindow*)view->scrolled);
  GtkAdjustment* vertical =
      tk.gtk_scrolled_window_get_vadjustment((GtkScrolledWindow*)view->scrolled);
  if (horizontal != NULL) {
    tk.gtk_adjustment_set_value(horizontal, (double)(view->content_x - view->x));
  }
  if (vertical != NULL) {
    tk.gtk_adjustment_set_value(vertical, (double)(view->content_y - view->y));
  }
}

void oskel_webview_place(OskelWebview* view, int x, int y, int w, int h, int content_w,
                         int content_h, int radius) {
  if (view == NULL) return;
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  if (content_w < 1) content_w = 1;
  if (content_h < 1) content_h = 1;
  int moved = view->x != x || view->y != y;
  int resized = view->w != w || view->h != h;
  int content = view->content_w != content_w || view->content_h != content_h;
  view->x = x;
  view->y = y;
  view->w = w;
  view->h = h;
  view->content_w = content_w;
  view->content_h = content_h;
  GtkWindow* window = (GtkWindow*)view->window;
  if (resized) {
    GdkGeometryCompat geometry;
    memset(&geometry, 0, sizeof(geometry));
    geometry.max_width = w;
    geometry.max_height = h;
    tk.gtk_window_set_geometry_hints(window, NULL, &geometry, GDK_HINT_MAX_SIZE);
    tk.gtk_widget_set_size_request(view->scrolled, w, h);
    tk.gtk_window_resize(window, w, h);
    GdkWindow* gdk = tk.gtk_widget_get_window(view->window);
    if (gdk != NULL) tk.gdk_window_resize(gdk, w, h);
  }
  if (moved) tk.gtk_window_move(window, x, y);
  if (content) tk.gtk_widget_set_size_request(view->view, content_w, content_h);
  apply_crop(view);
  if (view->radius != radius || resized) {
    view->radius = radius;
    CairoRegion* region = rounded_region(w, h, radius);
    if (region != NULL) {
      tk.gtk_widget_shape_combine_region(view->window, region);
      tk.cairo_region_destroy(region);
    }
  }
  if (resized || moved) {
    GdkWindow* gdk = tk.gtk_widget_get_window(view->window);
    if (gdk != NULL) tk.gdk_window_raise(gdk);
  }
}

void oskel_webview_content(OskelWebview* view, int content_x, int content_y) {
  if (view == NULL) return;
  if (view->content_x == content_x && view->content_y == content_y) return;
  view->content_x = content_x;
  view->content_y = content_y;
  apply_crop(view);
}

void oskel_webview_show(OskelWebview* view, int shown) {
  if (view == NULL) return;
  if (view->shown == shown) return;
  view->shown = shown;
  if (shown) {
    tk.gtk_widget_show_all(view->window);
    GdkWindow* gdk = tk.gtk_widget_get_window(view->window);
    if (gdk != NULL) tk.gdk_window_raise(gdk);
  } else {
    tk.gtk_widget_hide(view->window);
  }
}

void oskel_webview_destroy(OskelWebview* view) {
  if (view == NULL) return;
  tk.gtk_widget_destroy(view->window);
  unlink_view(view);
  free(view->source);
  free(view);
  if (g_views > 0) g_views--;
}

void oskel_webview_pump(void) {
  if (!g_open) return;
  int guard = 0;
  while (tk.gtk_events_pending() && guard < 256) {
    tk.gtk_main_iteration_do(0);
    guard++;
  }
}

void oskel_webview_close(void) {
  while (g_list != NULL) oskel_webview_destroy(g_list);
  g_open = 0;
  g_parent = 0;
}

int oskel_webview_loading(void) {
  int loading = 0;
  for (struct OskelWebview* view = g_list; view != NULL; view = view->next) {
    if (tk.webkit_web_view_is_loading((WebKitWebView*)view->view)) loading++;
  }
  return loading;
}

#else

// --------------------------------------------------------------------------- Windows / macOS
//
// The engine is not written yet on these platforms. They answer "unavailable"
// with their own message, which is what keeps the widget's frame and
// placeholder visible instead of failing the program. `docs/BACKLOG.md` §20
// item 74 records what unblocks each one.

int oskel_webview_available(void) {
  set_text(g_reason, sizeof(g_reason), OSKEL_WEBVIEW_UNAVAILABLE);
  return 0;
}

const char* oskel_webview_reason(void) {
  set_text(g_reason, sizeof(g_reason), OSKEL_WEBVIEW_UNAVAILABLE);
  return g_reason;
}

int oskel_webview_open(void* native_window, int kind) {
  (void)native_window;
  (void)kind;
  set_text(g_reason, sizeof(g_reason), OSKEL_WEBVIEW_UNAVAILABLE);
  return 0;
}

OskelWebview* oskel_webview_create(void) { return NULL; }

int oskel_webview_load(OskelWebview* view, const char* source, int mode, int scripts,
                       int transparent, double zoom) {
  (void)view;
  (void)source;
  (void)mode;
  (void)scripts;
  (void)transparent;
  (void)zoom;
  return 0;
}

void oskel_webview_place(OskelWebview* view, int x, int y, int w, int h, int content_w,
                         int content_h, int radius) {
  (void)view;
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  (void)content_w;
  (void)content_h;
  (void)radius;
}

void oskel_webview_content(OskelWebview* view, int content_x, int content_y) {
  (void)view;
  (void)content_x;
  (void)content_y;
}

void oskel_webview_show(OskelWebview* view, int shown) {
  (void)view;
  (void)shown;
}

void oskel_webview_destroy(OskelWebview* view) { (void)view; }

void oskel_webview_pump(void) {}

void oskel_webview_close(void) {}

int oskel_webview_loading(void) { return 0; }

#endif
