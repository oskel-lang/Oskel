# Tutorial: your first Oskel window

This tutorial builds the smallest complete Oskel window — a heading, two lines
of text and a button that counts its own clicks — and then shows the three ways
to look at it: a real window, a native binary, and a rendered PNG with no
display at all.

The whole program is `examples/ui/hello.oskl`, 42 lines. Everything below is
that file, in the order it is written, and the reasoning behind each line.

![The hello window](../examples/ui/screenshots/hello.png)

---

## 1. What the three layers do

Oskel's UI is split so that only the last layer needs a graphics library:

| Layer | Module | What it owns |
| --- | --- | --- |
| Widgets | `std.ui` | the widget tree, layout, the display list, hit testing, theming, reactivity |
| Presentation | `std.ui.window` | an SDL3 window, the event loop, and a Skia raster surface that paints the display list |
| Internals | `std.internal.sdl`, `std.internal.skia*` | the generated `extern "C"` bindings; **not** public API |

The first layer is plain Oskel over the portable primitive surface: no
`extern "C"`, no graphics call, nothing that a freestanding image or a
WebAssembly module cannot do. That is deliberate — it is what lets the widget
tree be tested headlessly and what keeps the VM, `oskel build` and WebAssembly
agreeing on the same display list (`tests/native_build_ui.oskl`).

So the rule for application code is short: import `std.ui` for the tree and
`std.ui.window` to put it on screen. Never name SDL3 or Skia yourself.

## 2. The program

```oskel
import std.json as json;
import std.ui as ui;
import std.ui.window as ui_window;

const WIDTH = 420;
const HEIGHT = 240;

var clicks = 0;
var root = nil;

fn content(): any {
  return ui.Column(12, [
  ui.Text("Hello, Oskel!", 28),
  ui.Text("This window is a tree of widgets.", 16).withColor(0xFF6B7280),
  ui.Text(clicks == 0 ? "No clicks yet." : "Clicks: " + str(clicks), 16),
  ui.Button("Say hello", () => {
    clicks = clicks + 1;
    root.child = content();
  }),
  ]);
}

root = ui.Window("Hello, Oskel", WIDTH, HEIGHT, ui.Padding(24, content()));

let argv = args();
if (len(argv) > 0 && argv[0] == "--dump") {
  ui.layout(root, WIDTH, HEIGHT);
  print(json.stringify({
    "width": WIDTH,
    "height": HEIGHT,
    "background": root.background,
    "commands": ui.commands(root),
    "tree": ui.describe(root),
  }));
} else {
  ui_window.run("Hello, Oskel", root, WIDTH, HEIGHT, 0);
}
```

`std.json` is only there for `--dump`; the window itself does not need it.

### The tree

`ui.Window(title, width, height, child)` returns the root widget. Its child is
`ui.Padding(24, ...)`, which insets whatever it wraps by 24 pixels, and inside
that sits `ui.Column(12, [...])`: a vertical stack whose children are 12 pixels
apart.

`ui.Text(content, size)` takes a string and a **pixel size**, so
`ui.Text("Hello, Oskel!", 28)` is a heading and the 16-pixel lines below are
body text. `withColor` returns the same widget with an explicit ARGB colour
(`0xFF6B7280` is the grey the theme calls `muted`).

`ui.Button(label, onClick)` takes the caption and a closure. Nothing else is
needed: the button draws itself, hit-tests itself, and calls the closure on a
release that lands on it.

A widget is a **class instance**, not a map you can index: `type(widget)` is
the class name (`"Button"`, `"Text"`), a field is read and written with `.`
(`root.child`, `root.background`), and `widget["x"]` raises
`cannot index a class instance; use .field`. `ui.describe(root)` is the
supported way to walk a tree as data, and it is what `--dump` prints.

### The state

`clicks` is a top-level `var`, so the closure captures it. The handler
increments it and then does the one thing that makes the change visible:

```oskel
root.child = content();
```

It **rebuilds the subtree**. The widget layer has no virtual DOM and no diffing
pass to invalidate; a widget tree is ordinary data that layout reads, so
replacing `root.child` is the whole update. The window loop lays the new tree
out on its next frame and repaints the damaged rectangle.

This is the right default because it is impossible to get subtly wrong. The
alternative — keeping a reference to one `Text` and assigning `label.content` —
also works, and is cheaper, but it is only safe for a widget whose state you
do not mind losing. Rebuilding discards the focus, the caret and the scroll
position of any `Input` inside the subtree; when the tree holds one, use
`ui.bind(signal, apply)` (see [Reactivity](ui.md#reactivity)) so the update
touches the fields in place instead of replacing the nodes.

## 3. Put it on screen

On an installed SDK, the bundle is found for you — the engine looks for SDL3
and the Skia shim under `lib/oskel/ui` beside itself:

```sh
oskel examples/ui/hello.oskl
```

`ui_window.run(title, root, width, height, maxFrames)` opens the window and runs
the event loop until the window closes or Escape is pressed, which is what
`maxFrames <= 0` means. A positive number presents that many frames and
returns — that is how a test drives a window without a human.

A native binary is just as direct. The compiler sees the `std.ui.window`
import, selects the hosted link mode and links the bundled libraries itself:

```sh
oskel build examples/ui/hello.oskl -o hello
./hello
```

From a source checkout that has not built the bundle, `tools/prepare_ui_deps.cmake`
builds SDL3 and Skia and exports `CMAKE_PREFIX_PATH`; `OSKEL_UI_LIBDIR` points
a build at an existing pair, and `--link-lib` still works for a custom one.
`oskel build --static-ui` links the optional static bundle instead, so the
image carries SDL3 and the Skia shim and needs no library beside it.
`docs/ui.md` has the details.

## 4. Render it without a window

The `--dump` branch lays the tree out at a fixed size and prints the display
list as JSON instead of opening a window. It is the same tree, the same layout
and the same `commands` the Skia backend would paint, with no display, no SDL3
and no GPU:

```sh
oskel examples/ui/hello.oskl --dump
```

`ui.layout(root, width, height)` measures and places every widget, filling in
the frame each one gets; `ui.commands(root)` then walks the placed tree and
emits the primitives a renderer draws (`rect`, `text`, `focus`, `image`,
`clip`, `clipEnd`). `ui.describe(root)` returns the tree itself as data — kind,
frame and children — which is the fastest way to see why something is not where
you expected it:

```text
Window 0,0 420x240
└─ Padding 0,0 420x240
   └─ Column 24,24 372x192
      ├─ Text   24,24  372x39
      ├─ Text   24,75  372x22
      ├─ Text   24,109 372x22
      └─ Button 24,143 372x35
```

`cmake -DTOOL_ARGS="--only hello" -P tools/capture_ui_screenshots.cmake` turns
that JSON into the PNG at the top of this page with the engine's own Skia
backend (`std.internal.skia_ui`); that is the default renderer for the
screenshots in `docs/ui.md`, and `--renderer native` captures a real window
under Xvfb instead. One caveat: the dump path still *imports*
`std.ui.window`, and importing a module resolves its `extern "C"` declarations,
so the tool compiles a stub shared library from the names in `std/` for that
run.

That is also the cheap way to review a layout change: the display list is text,
so a diff of `--dump` before and after says exactly which rectangles moved.

## 5. Make it yours

Two things to change first:

- **Theme it.** `ui.lightTheme()` and `ui.darkTheme()` return a token map
  (`background`, `surface`, `muted`, `fontHeading`, `spacingMedium`, ...).
  Set `root.background = theme.background`, pass the tokens to the widgets you
  build, and call `ui.applyTheme(root, theme)` after a rebuild so the widgets
  that carry their own defaults pick the palette up. `examples/ui/window.oskl`
  is this tutorial plus a button that switches between the two at run time.
- **Lay it out properly.** `Padding` and `Column` are the beginning;
  `Row`, `FlexLayout`, `GridLayout`, `StackLayout`, `CenterLayout`,
  `SplitLayout`, `BorderLayout` and `Scroll` cover the rest, and they are what
  keeps a window sane when the font, the window size or the text changes.
  `docs/ui.md` documents each one with a picture.

## 6. What not to do

- **Do not call SDL3 or Skia from widget code.** `std.ui` has to stay
  portable: it is the layer the AOT and WebAssembly parity fixtures build, and
  a direct `skia_*` call there would make the tree unbuildable off the desktop.
  Presentation belongs in `std.ui.window`.
- **Do not hand-place widgets.** There is no absolute-positioning escape hatch
  worth using: layout is what adapts to a real font advance (Skia measures
  text; the headless `layout` uses a fixed 0.6 advance per character) and to a
  resized window. A tree of `Padding`/`Row`/`Column` keeps working when both
  change.
- **Do not mutate the tree while it is being laid out**, and do not build the
  tree inside a handler that runs during layout. Build it before `run` or
  before `--dump`, and replace `root.child` from a handler.
- **Do not cache the display list.** `ui.commands(root)` is a snapshot of the
  frames as they were; after any change, lay out and query again.
- **Do not test a widget by indexing it.** `type(widget)` names the class,
  fields go through `.`, and `ui.describe`/`ui.commands` are the data views.

## 7. Where to go next

- [Declarative UI](ui.md) — the widget catalogue, layouts, theming, fonts and
  high-density displays, animation, accessibility and the browser host.
- `examples/ui/gallery.oskl` — a sidebar catalog of the widgets, each shown
  in its different states;
  `examples/ui/todo.oskl` — a form with a list; `examples/ui/reactive.oskl` —
  `ui.bind` and signals; `examples/ui/widgets_batch1.oskl` … `_4.oskl` — the
  widget batches, each with its screenshot.
- `examples/ui/browser/main.oskl` — the same widgets on a WebAssembly canvas,
  with `hosts/wasm` doing the drawing.
- `tests/native_build_ui.oskl` — the fixture that keeps the VM and the AOT
  backend producing the same display list, and the pattern to copy when you
  add a widget.

`oskel.check_ui_examples` compiles every program under `examples/ui/` with
`oskel -c` on every platform, so an example that stops parsing fails the suite
even on a machine with no SDL3.
