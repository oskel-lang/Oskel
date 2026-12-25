# std.internal.webview_engine

Internal standard library: the reconciliation behind `std.ui.webview.WebView`,
with no bridge in it.

The widget is a hole in the display list: it emits one `webview` command and
`ui.webviews` answers the entries a host has to embed, each with the visible
rectangle (`x`/`y`/`w`/`h`) and the widget's own box (`cx`/`cy`/`cw`/`ch`).
This module turns that answer into the calls a *sink* makes, once per frame:

  - an entry that is new to the list creates a view and loads its page;
  - a changed source, mode, script permission, transparency or zoom reloads
    that page in the view it already has;
  - a changed sandbox policy retires the view and creates a new one, because
    confinement is what the backend's toolkit object is built for (an
    ephemeral WebKit context, a non-persistent `WKWebsiteDataStore`), and the
    page is loaded again into the fresh view;
  - a changed rectangle moves the view, and a clipped one is cropped, not
    resized: the page keeps `cw` by `ch` and is offset by `cx - x`/`cy - y`
    inside the visible rectangle;
  - an entry the list no longer carries is hidden and destroyed. A view the
    clip hides entirely never reaches the list, so that is also how a host
    learns to take it down.

The policy lives here, in Oskel, because it is the same everywhere: the
browser host (`hosts/wasm/oskel_ui.mjs`), a native window and a test sink
behave alike. A *sink* is the only platform-specific half, and it is a class
the caller supplies.

## Why this is not in `std.internal.webview`

That module declares the `oskel_webview_*` bridge with `extern "C"`, and a
declaration is bound when the module is imported: on a host whose bundle the
engine cannot load, importing it fails with "symbol '...' was not found in
the host" before a line of it runs. The reconciliation needs no bridge at
all, so it lives where a program (and a test) can use it without one; the
bridge module imports this one and re-exports it, so `std.internal.webview`
keeps the whole surface it always had. It is also what keeps the patch of a
sink exercisable on a machine with no window server, which is what the
parity fixture needs.

A view floats above the display list: a native child view is above the
canvas, exactly as the browser host's `<div>` is above the page. The escapes
stay what they are -- `withVisible(false)` drops the entry, and a view the
clip hides is taken down on the host side too.

## Classes

### `Sink`

What a reconciliation asks of the platform: the bridge, or a recorder.

**Methods**

#### `create(sandbox: bool): any`

Creates an empty, hidden view and answers its handle (`nil` on failure).
`sandbox` is the page's confinement policy and is an argument here rather
than a later call because a backend that confines a page builds a different
toolkit object for it (an ephemeral WebKit context, a non-persistent
`WKWebsiteDataStore`), so the policy is part of what the view is.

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
- `sandbox: int`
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

## Functions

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

### `kModeUrl`

const

### `kModeFile`

const

### `kModeHtml`

const

