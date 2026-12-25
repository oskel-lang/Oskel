# std.internal.webview

Internal standard library: the native page engine behind
`std.ui.webview.WebView`.

The widget is a hole in the display list: it emits one `webview` command and
`ui.webviews` answers the entries a host has to embed, each with the visible
rectangle (`x`/`y`/`w`/`h`) and the widget's own box (`cx`/`cy`/`cw`/`ch`).
This module turns that answer into native views, once per frame, from the
window loop (`std.internal.skia_window`).

The reconciliation is ordinary Oskel and lives here, not in the bridge: the
bridge (`bindings/webview/webview_shim.c`) only knows how to create, load,
place, show and destroy one view, and each platform answers those calls its
own way. The policy is the same everywhere, so the browser host
(`hosts/wasm/oskel_ui.mjs`), a native window and a test sink behave alike:

  - an entry that is new to the list creates a view and loads its page;
  - a changed source, mode or policy reloads that page in the view it
    already has;
  - a changed rectangle moves the view, and a clipped one is cropped, not
    resized: the page keeps `cw` by `ch` and is offset by `cx - x`/`cy - y`
    inside the visible rectangle;
  - an entry the list no longer carries is hidden and destroyed. A view the
    clip hides entirely never reaches the list, so that is also how a host
    learns to take it down.

A view floats above the display list: a native child view is above the
canvas, exactly as the browser host's `<div>` is above the page. The escapes
stay what they are -- `withVisible(false)` drops the entry, and a view the
clip hides is taken down on the host side too.

The module is hosted-only. Using a function loads the bridge, and the
compiler records the `oskel_webview_*` externs as a host requirement: a
freestanding, bare-metal or WebAssembly destination refuses the build by
name (a page engine needs a window, a toolkit and a host). The toolkit
itself is optional at run time: without it the engine answers
`available() == false`, says why, and the widget's frame and placeholder
stay visible. There is one backend per platform, chosen by the handle the
window publishes: WebKitGTK 4.1 on Linux (a `GtkWindow` over the X11 id),
WebView2 on Windows (`ICoreWebView2Controller` on the `HWND`) and
`WKWebView` on macOS (an `NSView` container in the content view). The
reconciliation above is the same on all three, so a program does not know
which one it is running on.

  import std.internal.webview as webview;

  let engine = webview.Engine(webview.NativeSink());
  engine.attach(webview.kWindowX11, nativeWindow, 1.0);
  engine.frame(ui.webviews(commands, 800, 600), originX, originY, 800, 600, 1.0);

## Classes

### `Sink`

What a reconciliation asks of the platform: the bridge, or a recorder.

**Methods**

#### `create(): any`

Creates an empty, hidden view and answers its handle (`nil` on failure).

#### `load(handle: any, source: string, mode: int, scripts: bool, transparent: bool, zoom: double): void`

#### `place(handle: any, x: int, y: int, w: int, h: int, contentX: int, contentY: int, contentW: int, contentH: int, radius: int): void`

#### `show(handle: any, shown: bool): void`

#### `destroy(handle: any): void`

### `Slot`

What one position in the list currently holds, between two frames.

**Fields**

- `handle: any`
- `source: string`
- `mode: int`
- `scripts: bool`
- `transparent: bool`
- `zoom: double`
- `scale: double`
- `x: int`
- `y: int`
- `w: int`
- `h: int`
- `contentX: int`
- `contentY: int`
- `contentW: int`
- `contentH: int`
- `radius: int`
- `shown: bool`

### `NativeSink`

The platform sink: every call is one `oskel_webview_*` bridge call.

**Methods**

#### `create(): any`

Creates an empty, hidden view and answers its handle (`nil` on failure).

#### `load(handle: any, source: string, mode: int, scripts: bool, transparent: bool, zoom: double): void`

#### `place(handle: any, x: int, y: int, w: int, h: int, contentX: int, contentY: int, contentW: int, contentH: int, radius: int): void`

#### `show(handle: any, shown: bool): void`

#### `destroy(handle: any): void`

### `Engine`

The page engine of one window: the slot list the reconciliation keeps and the
sink it drives. `attach` binds it to the window the frame is drawn into;
`frame` applies one `ui.webviews` answer; `close` takes every page down.

**Fields**

- `sink: any`
- `slots: array`
- `opened: bool`
- `scale: double`

**Methods**

#### `init(sink: any)`

#### `ready(): bool`

Whether this machine can embed a page at all.

#### `active(): bool`

Whether the engine is attached to a window and therefore has pages to keep
in step. The window loop asks this before it builds the per-frame answer,
so a program with no display pays nothing per frame.

#### `why(): string`

Why `ready()` answered `false`; empty when a page can embed.

#### `attach(kind: int, nativeWindow: ptr, scale: double): bool`

Anchors the engine to the window behind the frame: `kind` says which handle
`nativeWindow` is (`kWindowX11`, `kWindowWin32`, `kWindowCocoa`) and
`scale` the window's pixel ratio. Answers `false` when this machine has no
engine, which is what keeps the widget's placeholder visible.

#### `frame(entries: array, originX: int, originY: int, width: int, height: int, scale: double): void`

Applies one frame: tells the backend where the window is, positions, loads
and retires the views the list names, then pumps the toolkit once.
`originX`/`originY` are the window's position on screen, so a moved window
moves its pages with it, and `width`/`height` its client area in pixels,
which is the frame a child view is placed inside.

#### `close(): void`

Takes every page down and detaches the engine. The bridge's close destroys
the views it holds, so the slots are dropped without a second `destroy`
for each: a sink that ended a view twice would free a widget the toolkit
already finalized.

## Functions

### `available(): bool`

Whether this machine can embed a page; `false` keeps the placeholder.

### `reason(): string`

Why `available()` answered `false`; an empty string when a page can embed.

### `lastError(): string`

The bridge's last failure text; empty when nothing failed.

### `views(): int`

Live native views, a probe for the window test.

### `loads(): int`

How many page loads the engine performed, a probe for the window test.

### `loading(): int`

How many views are still loading, a probe for the window test.

### `sync(sink: Sink, slots: array, entries: array, originX: int, originY: int, scale: double): array`

Applies one frame of `ui.webviews` to `slots` through `sink` and answers the
slots the next frame starts from. `originX`/`originY` are the window's
position on screen and `scale` its pixel ratio, which is what turns the
display list's window coordinates into the screen coordinates a native view
is positioned in.

The zoom handed to the sink is the one the program asked for: how much a
layout pixel is worth on this display is the backend's business (X11 draws
the page in the window's own pixels, Cocoa in points, Win32 in pixels the
toolkit scales itself), so a pixel-ratio change is a `scale` the backend is
told about, not a zoom the engine multiplies in.

## Constants and variables

### `kWindowX11`

const

### `kWindowWin32`

const

### `kWindowCocoa`

const

### `kModeUrl`

const

### `kModeFile`

const

### `kModeHtml`

const

## C bindings

### `oskel_webview_available(): int32`

### `oskel_webview_reason(): cstring`

### `oskel_webview_open(nativeWindow: ptr, kind: int32): int32`

### `oskel_webview_window(originX: int32, originY: int32, width: int32, height: int32, scale: double): void`

### `oskel_webview_pump(): void`

### `oskel_webview_create(): ptr`

### `oskel_webview_load(view: ptr, source: cstring, mode: int32, scripts: int32, transparent: int32, zoom: double): int32`

### `oskel_webview_place(view: ptr, x: int32, y: int32, w: int32, h: int32, contentW: int32, contentH: int32, radius: int32): void`

### `oskel_webview_content(view: ptr, contentX: int32, contentY: int32): void`

### `oskel_webview_show(view: ptr, shown: int32): void`

### `oskel_webview_destroy(view: ptr): void`

### `oskel_webview_close(): void`

### `oskel_webview_views(): int32`

### `oskel_webview_loads(): int32`

### `oskel_webview_loading(): int32`

### `oskel_webview_last_error(): cstring`

