# Declarative UI (`std/ui.oskl`)

`std/ui.oskl` is the first declarative widget layer. It builds a tree of
widgets, measures and places it, and emits a **display list** of rectangles,
text, images and clips. It does not open a window and does not call a graphics
API: SDL3 owns the window and the events, and Skia consumes the display list.

New here? Start with the [UI tutorial](tutorial-ui.md), which builds a complete
42-line window from `examples/ui/hello.oskl` and then shows the three ways to
look at it (a real window, a native binary and a rendered PNG).

The release SDK bundles both native libraries under `lib/oskel/ui`, next to the
engine. Importing `std.ui.window` is enough: the engine finds SDL3 and the Skia
shim there, with no package to install and no environment variable to set.

The widget module is plain Oskel over the portable primitive surface, so the
tree, layout, display list and hit testing behave identically on the development
VM and under `oskel build` (`tests/native_build_ui.oskl`).

The public UI examples render as:

| `examples/ui/window.oskl` | `examples/ui/todo.oskl` | `examples/ui/gallery.oskl` |
| --- | --- | --- |
| ![Oskel UI window](../examples/ui/screenshots/window.png) | ![Oskel Todo](../examples/ui/screenshots/todo.png) | ![Oskel Gallery](../examples/ui/screenshots/gallery.png) |

`examples/ui/reactive.oskl` is the reactive counter: two signals and a
computed drive the labels, which `ui.bind` updates in place while the window
loop flushes the queue and repaints.

![Oskel reactive counter](../examples/ui/screenshots/reactive.png)

`examples/ui/input_scroll.oskl` shows the same multi-line `Input` at the top
and after a wheel scroll, without moving its caret. The GIF is the useful
view: the right field moves while the left one stays at the top.

<img src="../examples/ui/screenshots/input_scroll.gif" width="520"
     alt="Oskel Input scroll">

`examples/ui/virtual_tree.oskl` scrolls a 20 000-row `TreeView`: only the rows
inside the viewport are built and painted, while selection and counting still
cover the whole dataset.

<img src="../examples/ui/screenshots/virtual_tree.gif" width="520"
     alt="Oskel virtual tree">

`examples/ui/table_sticky.oskl` scrolls a 200-row `Table` with
`withStickyHeader(true)`: the header stays at the top of the viewport while the
rows move under it, and its sort and resize controls stay reachable.

<img src="../examples/ui/screenshots/table_sticky.gif" width="520"
     alt="Oskel sticky table header">

`examples/ui/table_virtual_sort.oskl` sorts a 1000-row virtual `Table` built by
`withRowBuilder`: the builder reads a backing array, the header click changes a
source-index order without materializing the rows, and editing a cell reports
its source row so the owner updates that array.

<img src="../examples/ui/screenshots/table_virtual_sort.gif" width="520"
     alt="Oskel virtual table sorting">

`examples/ui/table_typed_sort.oskl` sorts the numeric `Score` column of a
500-row virtual `Table`: `withColumnTypes` reads `2` as a number, so it comes
before `10`, while a cell that is not a number stays after the numeric cells.

<img src="../examples/ui/screenshots/table_typed_sort.gif" width="520"
     alt="Oskel typed table sorting">

`examples/ui/widgets_batch1.oskl` shows the first widget batch on the dark
theme: a `Toolbar` with an `Icon`, an `IconButton`, a `Link`, a
`ToggleButton` and a `SegmentedControl`, then `Avatar`, `Skeleton`,
`EmptyState` and `StatusBar`.

![Oskel widget batch 1](../examples/ui/screenshots/widgets_batch1.png)

`examples/ui/widgets_batch2.oskl` shows the second batch on the same theme: a
`Calendar` and a `DatePicker`, a `ColorPicker`, a `FilePicker` with folders and
files, a line-numbered `CodeEditor` and an open `Combobox`.

![Oskel widget batch 2](../examples/ui/screenshots/widgets_batch2.png)

`examples/ui/widgets_batch3.oskl` shows the third batch: a multi-section
`Accordion`, a status `Timeline`, a right-side `Drawer` and a searchable
`CommandPalette`, each on the dark theme.

![Oskel widget batch 3](../examples/ui/screenshots/widgets_batch3.png)

`examples/ui/widgets_batch4.oskl` closes the visual coverage of the widget set:
a `MenuBar` with three menus, a `Slider` and a `DoubleSlider`, a `Rating`, a
`Tabs` strip, a success `Alert`, a `Pagination`, a `RadioGroup`, a `Stepper`,
an `Expander`, a `TreeView` and an `Image` placeholder on one dark surface.

![Oskel widget batch 4](../examples/ui/screenshots/widgets_batch4.png)

`examples/ui/layouts.oskl` puts the six core layout containers on one page:
`FlexLayout` with grow, `GridLayout` with equal columns, `StackLayout` with a
badge over a base layer, `CenterLayout` around a button, `SplitLayout` with a
divider and `Overlay` with a fixed badge, all on the dark theme. The page shell
itself is a flex column over a grid.

![Oskel layouts](../examples/ui/screenshots/layouts.png)

`examples/ui/layout_containers.oskl` adds the four composition containers:
a `BorderLayout` with north, south, west, east and center regions, a
`DockLayout` that docks top, bottom, left and right before filling the rest, a
`FlowLayout` that wraps a row of badges, and an `AspectRatioLayout` that keeps
a 16:9 panel centered.

![Oskel layout containers](../examples/ui/screenshots/layout_containers.png)

`examples/ui/sparkline.oskl` shows two trend cards and a full-width line over
the dark theme: a line sparkline for requests, a bar sparkline for errors and a
pinned range for the latency series.

![Oskel sparklines](../examples/ui/screenshots/sparkline.png)

`examples/ui/webview.oskl` embeds a page in the tree: a
`std.ui.webview.WebView` with its source, its box and its placeholder, and
buttons that navigate it to another URL or to an inline document. The SDL3
window embeds the page in a native view (`std.internal.webview`), so the page
floats above the canvas exactly where the widget asked for it; a machine with no
toolkit paints the widget's frame and label instead, which is what a host
without an engine shows. `examples/ui/browser/webview.oskl` is the same widget
under the browser host, which layers one `<iframe>` over the canvas.

`examples/ui/webview.oskl --demo --frames 400` is the run the native screenshot
comes from: the window with WebKitGTK rendering a self-contained document inside
the `WebView` box.

![Oskel web view with a real page](../examples/ui/screenshots/webview-native.png)

A click on "Inline HTML" changes the widget's source, and the engine reloads the
document in the view it already has -- one native view before and after, which is
the frame diff the loop relies on:

![Oskel web view after navigating](../examples/ui/screenshots/webview-native.gif)

Without a toolkit the same program keeps the widget's own paint, which is what
the headless capture shows:

![Oskel web view placeholder](../examples/ui/screenshots/webview.png)

The gallery is a catalog on the dark palette: a scrollable sidebar lists the
application widgets in groups, and the right pane shows the selected one in
its different states. The `Overview` page gathers `Select`, `Spinner`,
`Badge`, `TabView`, `Breadcrumb` and a resizable `Table` in a rounded panel,
with a progress bar, switch and checkbox footer, a `ToastStack` of two toasts
and a `Tooltip` overlay. Its "Open dialog" button opens a themed `Modal`,
which the screenshot leaves closed so the page stays readable.

## Screenshots

A pull request that changes what a widget draws, how it lays out, or how it
responds must include at least one screenshot of the new state in its body. An
interaction-only change needs motion: attach a short GIF, or two before/after
frames when a GIF is not practical. Generate it from a real example with
`cmake -DTOOL_ARGS="--only <name>" -P tools/capture_ui_screenshots.cmake` (add
`--gif` for the animated examples) and commit it beside the example, so the PR
shows the UI and the image stays reproducible.

`tools/capture_ui_screenshots` is an `oskelp` project; `tools/capture_ui_screenshots.cmake`
builds the vcpkg bundle once with `tools/prepare_ui_deps.cmake`, configures
`build-ui/`, builds the hosted renderer and runs the tool. The default
`display-list` renderer runs the example with `--dump`, which prints the widget
display list as JSON, and paints it with the engine's own Skia backend
(`std.internal.skia_ui`), so the screenshot and the window agree by
construction. The pixels are encoded by `std.image` (PNG and an animated GIF89a
with a per-frame median-cut palette), with no Pillow or `skia-python`
dependency.
`--gif` dumps each animated example at its recorded offsets, renders every frame
at 2x and assembles it with a 256-colour palette, so text stays sharp and the
palette does not add coloured fringes.
The `native` renderer runs the example under Xvfb and captures the actual
window with ImageMagick.

```sh
cmake -P tools/capture_ui_screenshots.cmake
cmake -DTOOL_ARGS="--only gallery" -P tools/capture_ui_screenshots.cmake
cmake -DTOOL_ARGS="--only input_scroll --gif" -P tools/capture_ui_screenshots.cmake
cmake -DTOOL_ARGS="--renderer native --only todo" -P tools/capture_ui_screenshots.cmake
```

All examples keep the headless `--dump` mode the fast renderer consumes,
so a display list can be reviewed without a graphics stack. The display-list
renderer runs on Linux and macOS; the native capture is Linux/X11 only.

## Module layout

`std/ui.oskl` is the facade: it re-exports the widget constructors and keeps
the layout, display-list, focus and pointer entry points. Each widget is its
own class module under `std/ui/widgets/`, the two contracts live in
`std/ui/widgets/contracts.oskl`, and the primitives and tree traversal they
share live in `std/ui/widgets/internal.oskl`. Layout containers live in
`std/ui/layout.oskl`; `FlexLayout`, `GridLayout`, `StackLayout`, `Overlay`,
`CenterLayout`, `SplitLayout`, `BorderLayout`, `DockLayout`, `FlowLayout` and
`AspectRatioLayout` are the current ones, over a shared `Layout`
base. The design tokens live in `std/ui/theme.oskl`, the animation primitives
in `std/ui/animation.oskl`, and the browser event bridge in
`std/ui/browser.oskl`. `import std.ui as ui;` and `import std.ui.*;` keep
working unchanged.

The base class is a class module too. Extending it needs a direct import,
because a class re-exported through the facade is a value, not a parser-visible
class:

```oskel
import std.ui.widgets.Component as Component;

class Badge extends Component {
  fn measure(maxWidth: int, measure: function): array { return [24, 24]; }
}
```

A type annotation that names a widget class follows the same rule: import the
class module (`import std.ui.widgets.Button as Button;`) and spell the type as
`Button`; `ui.Button(...)` through the facade remains a constructor value.

```oskel
import std.ui as ui;

let root = ui.Window("Demo", 320, 200,
  ui.Column(8, [
    ui.Text("Hello", 24),
    ui.Button("OK", () => print("clicked")),
    ui.Checkbox("Accept", false, (checked) => print(checked)),
  ]));

ui.layout(root, 320, 200);

for cmd in ui.commands(root) {
  // cmd.kind is "rect", "text", "focus", "line", "image", "clip" or "clipEnd";
  // every command carries a `radius` (0 for a plain rectangle) and a `style`
  // map (see below).
}

let button = ui.hitTest(root, 10, 40);
if (button != nil) {
  let onClick = button.onClick;
  onClick();
}
```

`commands` allocates a fresh list and a fresh map per command, so a caller may
hold the result for as long as it likes. A renderer that rebuilds the list every
frame calls `commandsReused` instead: it fills the buffer from two frames ago
and overwrites the commands it already holds, which halves the cost of the
build (`docs/ui-frame-cost.md` has the measurement). The list is identical to
what `commands` answers, but it is only valid until the call after the next
one, so a renderer keeps the previous list for `damage` and builds the next
frame into the other buffer.

## Display-list style

A command carries a `style` map for the fields a flat rectangle cannot express.
A command without one is the simple shape it always was, so a renderer that
ignores `style` still draws a usable frame.

| key | commands | meaning |
|-----|----------|---------|
| `corners` | `rect`, `focus`, `clip` | Bit mask of rounded corners: 1 top-left, 2 top-right, 4 bottom-right, 8 bottom-left. `15` is every corner; a clear bit squares that corner, which is how a tab, an accordion header or a drawer's inner edge gets its shape. |
| `weight` | `text` | `400` regular, `600` semibold, `700` bold. The same value is what `ui.measureText` uses, so the layout and the glyphs agree. |
| `letterSpacing` | `text` | Extra pixels between code points. |
| `align` | `text` | `0` left, `1` center, `2` right, within the command's `w`. |
| `shadowColor`, `shadowBlur`, `shadowDy` | `rect` | An elevation: a blurred copy of the rounded rectangle, `shadowDy` pixels down. `shadowBlur` is the visual radius. `ui.damage` grows a shadowing rectangle's bounds by twice `shadowBlur` plus the absolute `shadowDy`. |
| `gradientTo`, `gradientDir` | `rect` | A two-stop linear fill from the command's `color` to `gradientTo`; `gradientDir` is `0` top to bottom and `1` left to right. |

A text command's `h` is its line height, so a wrapped paragraph is one
command per line and a renderer needs no separate leading field.

`ui.damage(previous, current, width, height)` answers the smallest rectangle
that differs between two frames, clamped to the viewport and padded one pixel
for anti-aliasing. A missing previous frame is the whole viewport. A command
that appears or disappears counts by its own bounds, and a changed `clip` or
`clipEnd` counts as the union of its old and new rectangle, because the band the
old clip showed has to be erased or repainted.

## Reactivity

`std/ui/reactive.oskl` is a small signal graph over the same portable surface.
A `Signal` is mutable state, a `Computed` is a lazily memoized value derived
from signals and computeds, and an `Effect` is a side effect that re-runs when
anything it read changed. Dependency tracking is automatic: reading a signal or
a computed inside a computed or an effect subscribes the reader, so no
dependency list is written by hand.

```oskel
import std.ui as ui;

let count = ui.signal(0);
let doubled = ui.computed(() => count.get() * 2);
let label = ui.Text("0", 24);
let root = ui.Window("Demo", 320, 200, ui.Column(8, [label]));

ui.bind(doubled, (value: any) => { label.content = str(value); });
count.set(1);       // queues the effect
_ = ui.flush();     // runs it; true, a bound widget changed
ui.layout(root, 320, 200);
```

- `ui.signal(value)` returns a `Signal`: `get`, `set`, `update`, `peek`, `map`
  and `watch`.
- `ui.computed(compute)` returns a `Computed`: `get`, `peek`, `map` and
  `watch`. It recomputes only when a dependency changed since the last read,
  and a burst of writes before one `flush` recomputes it once.
- `ui.effect(fn)` returns an `Effect`: it runs once immediately, then once per
  `flush` for which something it read changed. `dispose` unsubscribes it.
- `ui.untrack(fn)` reads a signal without subscribing the current computed or
  effect; `peek` does the same for one value.
- `ui.bind(source, apply)` is the widget binding: it runs `apply` immediately
  and again whenever `source` (or anything else `apply` reads) changes, and
  marks the tree for a new layout. `ui.flush()` runs the queued effects and
  answers whether a bound widget changed. The window loop calls `flush` once
  per frame, so a `set` from a click is coalesced and repainted; a headless
  caller calls `flush` before `layout`.
- `ui.invalidate()` marks the tree dirty for a raw `effect` that mutates a
  widget directly; `bind` does it for you.

A **full rebuild** is just an effect that replaces the root's content:

```oskel
_ = ui.effect(() => {
  root.child = content();
  ui.layout(root, WIDTH, HEIGHT);
});
```

That is the shape the UI designer generates (`content()` plus a `ui.effect`
that rebuilds), and it is the right tool when the whole tree depends on the
state (a logged-in view, a theme switch). Prefer `bind` for a value that only
changes one widget: it reuses the tree, while a full rebuild allocates a new
one. The difference matters on a compiled image, whose arena is a bump
allocator; a tree per interaction grows it, an in-place binding only allocates
the new value.

The graph is plain Oskel, so the VM, the compiled image and WebAssembly agree;
`tests/native_build_ui_reactive.oskl` is the shared fixture and
`examples/ui/reactive.oskl` is the counter reference.

## Theming and rounded corners

`std/ui/theme.oskl` holds the design tokens: a palette (surfaces, ink, accent
and the semantic colours), a radius scale, a spacing scale and a type scale.
`light()` and `dark()` return a `Theme`; the facade re-exports both and the
class as `ui.lightTheme()`, `ui.darkTheme()` and `ui.Theme`.

```oskel
import std.ui as ui;

let theme = ui.darkTheme();
let root = ui.Window("Demo", 320, 200,
  ui.Column(12, [
    ui.Text("Hello", 24),
    ui.Button("OK", () => print("clicked")),
    ui.Checkbox("Accept", true, (checked) => print(checked)),
  ]));
ui.applyTheme(root, theme);
ui.layout(root, 320, 200);
```

`ui.applyTheme(root, theme)` walks the tree, including a `Window`'s menu bar and
overlay and every submenu a `Menu` owns, and replaces a field only while it
still holds the widget's built-in default. A value set with `withColor`,
`withStyle` or `withStates` therefore survives, which is how an example keeps a
custom dark header on a light theme. Call it after building the tree and before
the first `layout`.

The radii are part of the theme: `radiusSmall` for inputs and checkboxes,
`radiusMedium` for buttons and alerts, `radiusLarge` for cards, and
`radiusPill` for badges and chips (the renderer clamps it to half the shorter
side, so the shape is a capsule). The application widgets follow the same pass:
`Select`, `Modal`, `Toast`, `Tooltip`, `Spinner` and the `TabView` header and
body pick up the palette; the modal card, tooltip, spinner dots and a collapsed
select use the radius scale; and the Table/TreeView edit and drop states and
the Menu scrollbar follow the accent and muted tokens. A widget can also opt in on its own with
`withRadius(px)`; the value is in pixels and zero keeps the square rectangle.
The display list carries the radius on every command, so a renderer that does
not know the field still draws the same rectangle.

`Theme` is a plain value object, not a runtime type. Its `withAccent(color)`,
`withRadii(small, medium, large)`, `withSpacing(small, medium, large)` and
`withFonts(small, body, title, heading)` methods derive a variant, and a
program can rebuild its tree with another theme at run time. `examples/ui/window.oskl`
does exactly that: its "Dark theme" button rebuilds the content and reapplies
the tokens.

## Fonts and high-density displays

A window can select the face for every text command in its tree:

```oskel
let root = ui.Window("Demo", 480, 320, ui.Text("Hello", 24))
  .withFontFamily("Inter");
```

`examples/ui/fonts.oskl` renders the same tree with a serif face; the body
wraps with the selected metric, so the screenshot is also the layout proof.

![Oskel fonts](../examples/ui/screenshots/fonts.png)

`withFontFile("assets/Inter.ttf")` loads a specific file and wins over the
family. An empty family restores the backend default; a family the host does
not know, or an unreadable file, falls back to that default instead of failing
the frame. Both values travel in every display-list command as `family` and
`fontFile`, so a renderer never has to guess which face the layout used.

The Skia window backend passes `skia_ui.measure` to `layoutWith`; that measurer
reads the same family/file, so layout and drawing share one metric. A font
change is part of `ui.damage`, so the next frame repaints the text even when
its box did not move.

The browser host applies `family` as a CSS `font-family`. It cannot load
`fontFile` by itself; a browser program declares the face with `@font-face` and
passes the same family name, or keeps the default stack.

High-density windows are automatic on the native backend. `std.ui.window`
creates the SDL window with `SDL_WINDOW_HIGH_PIXEL_DENSITY`, lays the tree out
in logical coordinates and paints the display list at the window's pixel
ratio. `std.internal.skia_window.Target` keeps `logicalWidth`/`logicalHeight`
for layout and damage, `width`/`height` for the Skia surface, texture and pixel
buffer, and `scale` for the ratio. A resize or a DPI change recreates all three
together, and a damage rectangle is converted to physical pixels only when it
is read back and uploaded. A headless target can select the pair explicitly:

```oskel
let target = backend.Target(renderer, 160, 120);
_ = target.resizePixels(80, 60, 160, 120);
```

## Animation

`std/ui/animation.oskl` is a pure-Oskel animation layer. It never reads a
backend clock on its own: `Tween` advances from the time the caller passes to
`tickAt`, so a headless test is deterministic and the native window loop and
the browser bridge share one implementation.

```oskel
import std.ui as ui;
import std.ui.animation as animation;

let bar = ui.ProgressBar(0, 100);
let tween = animation.Tween(0.0, 100.0, 600)
  .withEasing(animation.Easing.EASE_OUT);
let animated = animation.Animated(bar, tween,
  (value: double) => { _ = bar.setValue(int(value + 0.5)); });

// A live window calls this from ui.tickAnimations(root) every frame.
animated.start();
```

| Entry | Meaning |
| --- | --- |
| `Easing` | `LINEAR`, `EASE_IN`, `EASE_OUT`, `EASE_IN_OUT`, `EASE_IN_CUBIC`, `EASE_OUT_CUBIC`, `EASE_IN_OUT_CUBIC` and `BACK_OUT` |
| `clamp01(value)` | clamp a progress to `0..1` |
| `lerp(from, to, progress)` / `lerpInt(...)` | linear interpolation in `double` or truncated `int` |
| `ease(kind, progress)` | apply one easing curve; the endpoints are exactly `0` and `1` |
| `Tween(from, to, durationMs)` | value over time; `withDuration`, `withDelay`, `withEasing`, `withLoop`, `withAlternate` configure it |
| `Tween.startAt(now)` / `start()` | start from a supplied clock or from `clock()` |
| `Tween.tickAt(now)` / `tick()` | advance and return whether the displayed value changed |
| `Tween.value()` / `progress()` / `easedProgress()` | current value, raw phase and eased phase |
| `Tween.isRunning()` / `isFinished()` | state after a start or a completed interval |
| `Animated(child, tween, onValue)` | transparent widget wrapper: forwards measure, place, paint, hit test and pointer state to `child`, and calls `onValue(tween.value())` when the tween changes |
| `Animated.startAt(now)` / `start()` / `stop()` / `reset()` | control the wrapped tween |
| `Animated.tickAt(now)` / `tick()` | advance the tween and apply the value |

`ui.tickAnimations(root)` recognises an `Animated` wrapper, advances its tween
and then ticks its child, so a `Spinner` inside a wrapper still animates. It
also advances every control's hover and press fade (below). The
facade re-exports `Tween`, `Animated`, `ease`, `lerp`, `lerpInt` and
`clamp01`; the `Easing` enum stays qualified as
`animation.Easing` because an enum is not a value. A zero-duration tween is
complete at `startAt`; a delay postpones the first movement; `withLoop(true)`
repeats and `withAlternate(true)` reverses every other loop. The module is on
the portable primitive surface, so the VM, `oskel build` and WebAssembly agree
by construction.

### Hover and press transitions

A control does not jump from its resting colour to its hover colour: the fill
fades over `Component.transitionMs` (120 ms by default), the way a web control
transitions `background` on `:hover`. `Component.hoverT` and `pressT` are the
two progresses, and `internal.stateFill` blends the three colours by them:

```oskel
// What every converted widget does, once, in collect:
let fill = internal.stateFill(self, self.background, self.hoverBackground,
  self.pressedBackground, self.disabledBackground);
```

- `ui.tickAnimations(root)` advances the fades and keeps the frame alive while
  one is in flight, so the window repaints during the fade and goes idle after
  it. `Button`, `IconButton`, `Chip`, `ToggleButton`, `Checkbox`, `Expander`,
  `Input`, `TextField`, `Slider` and the `Alert` close button use it.
- A disabled control answers its disabled colour at once: turning a control off
  is a state change, not a hover.
- `transitionMs = 0` snaps, and a tree nobody ticks (a headless test, a static
  render) snaps too, so its display list stays deterministic. That is why an
  existing fixture that moves the pointer and inspects `commands` sees the
  final colour without waiting for a frame.
- A widget that paints rows fades them too, through `internal.rowHoverAlpha`
  and `internal.fadeColor`: the row under the pointer fades in over the same
  `transitionMs` while the row it left fades out, so sweeping across a `List`,
  `Menu`, `Table`, `TreeView`, `Tabs` strip, `Select` list, `Breadcrumb`,
  `Pagination`, `Stepper`, `Accordion`, `ColorPicker`, `FilePicker` or
  `MenuBar` does not blink. The row is painted as a translucent hover rect, so
  it blends over whatever the row already has; `Rating`, whose hover covers a
  range of stars, keeps the instant highlight.

## Group opacity

`Component.withOpacity(value)` is the alpha of a whole subtree, the way CSS
`opacity` works on an element: every colour the subtree paints — fills, text,
gradients and shadows — carries the scaled alpha, a nested group multiplies,
and `value` is clamped to `0..1`.

```oskel
// Fade a dialog and its scrim together, and dim a disabled group.
let dialog = ui.Modal(title, body).withOpacity(0.5);
let panel = ui.Panel(ui.Text("Read only", 13)).withOpacity(0.6);
```

- The display list carries no layer command. `ui.commands` collects a node
  through `internal.collectLayer`, which collects the subtree and then scales
  the colours of the range it appended. `collect` is depth first, so that range
  is exactly the subtree, and a nested layer multiplies because the inner fade
  has already run. The VM, a compiled image, WebAssembly and every renderer
  therefore agree without knowing the property exists.
- `damage` sees the change as a colour change, so only the group's area is
  repainted instead of the whole frame.
- A group at `0` paints nothing but keeps its frame, so the siblings do not
  move; it is still hit-tested, exactly as CSS treats `opacity: 0`.
- One approximation: two *translucent* siblings inside one group composite
  slightly darker than a true group alpha would. An opaque child over a shadow
  or a scrim is unaffected, which is the shape a card, a dialog and a drawer
  take.

## Window and event loop

`std/ui/window.oskl` is the public presentation entry point. It imports the
internal SDL3 and Skia modules, so user code never names them:

```oskel
import std.ui as ui;
import std.ui.window as ui_window;

let root = ui.Window("Demo", 320, 200,
  ui.Column(8, [ui.Text("Hello", 24), ui.Button("OK", () => print("clicked"))]));

// maxFrames <= 0 runs until the window closes or Escape is pressed.
ui_window.run("Demo", root, 320, 200, 0);
```

`run` returns the number of frames it presented. It lays the tree out, compares
the display list with the previous frame and repaints only the damaged
rectangle into a raster Skia surface. It copies that rectangle into a tightly
packed BGRA buffer, uploads it to a streaming `SDL_Texture`, draws the texture
and presents the renderer. A frame with no damage is not presented. The cost of
that frame is dominated by rebuilding the display list and re-measuring the
tree, not by drawing: `docs/ui-frame-cost.md` has the measurements and what
they say about caching an animated subtree. Mouse
motion updates the hovered widget, a left press marks it pressed, and a release
on the same widget runs a button's
`onClick` or toggles a checkbox's `checked` and runs its `onChange`. Releasing
outside the widget cancels the click, except that a text-field drag keeps
extending the selection after the pointer leaves the field. A press on a
`TextField` places its caret. The mouse wheel scrolls the deepest overflowing
`Input` under the pointer without moving its caret; otherwise it scrolls the
deepest `Scroll` by whole `step`s. A horizontal wheel delta moves a `Scroll`
sideways when it has `withHorizontal(true)`. Tab moves focus, Left/Right
expand or collapse a focused menu's submenu, and Escape closes an open popup
before it closes the window.

A window also carries native views. A `WebView` paints its frame, its
placeholder and one `webview` command; once per frame the loop asks
`ui.webviews` for the visible rectangle of every such command and hands the
answer to the page engine, `std.internal.webview`:

```oskel
// inside std.internal.skia_window, once per iteration
if (pages.active()) {
  let origin = sdl.windowPosition(window);
  pages.frame(ui.webviews(target.lastCommands, viewWidth, viewHeight), origin[0],
  origin[1], viewWidth, viewHeight, target.scale);
}
```

The guard is what keeps a program that never embeds a page from paying for the
answer: without an engine attached, no list is built and no call is made.

The engine keeps one slot per entry, in paint order, and the frame diff *is* the
update: a new entry creates a view and loads its source (a URL, a file path or an
inline document, chosen from `size`), a changed source, script permission,
transparency or zoom reloads the page in the view it already has, a changed
sandbox policy retires the view and creates a new one (see below), a changed
rectangle moves it, and an entry the list no longer carries is hidden and
destroyed. A view the clip hides entirely never reaches the list, so that is also
how the host learns to take it down.

A page is placed from two rectangles. The visible rectangle (`x`/`y`/`w`/`h`)
positions and clips the native view, and the widget's own box (`cx`/`cy`/`cw`/`ch`)
is what the page is laid out in, so a clipped view is *cropped, not resized*: a
`Scroll` that moves a page up by 40 pixels translates it and keeps the document's
layout. The page floats above the display list, because a native child view is
above the canvas -- the same rule the browser host's `<iframe>` follows -- so an
overlay cannot cover it; `withVisible(false)` drops the entry instead. On a
high-density window every coordinate is scaled by the window's pixel ratio, and
the backend applies that ratio where its toolkit needs it (WebKitGTK, which is
not told about the display scale, multiplies the page zoom by it; WebView2 and
`WKWebView` are DPI-aware and would scale twice), so the document's layout is
unchanged.

The engine is a backend, never part of `std.ui`: `std.ui` and the widget stay
portable and headless, and the display list is the same on every host. The
toolkit is optional at build and run time -- the bundled `liboskel_webview`
resolves its toolkit through `dlopen`/`LoadLibrary`/the Objective-C runtime and,
when it is missing, answers "unavailable" with a reason and the widget's
placeholder stays visible, exactly as before. There is one backend per platform:

| Platform | Toolkit | The page is a child of the window | Cropping |
| --- | --- | --- | --- |
| Linux | WebKitGTK 4.1 (`gtk_window_set_transient_for`-less `GtkWindow` over the X11 id) | no, a top-level window positioned on screen | a `GtkScrolledWindow` adjustment moves the page |
| Windows | WebView2 (`ICoreWebView2Controller` on the `HWND`) | yes, the controller's own window | a window region over that child |
| macOS | `WKWebView` in the content view | yes, an `NSView` container | the container clips its subview |

Each backend positions the crop from the same two rectangles, so a page behaves
the same way everywhere: it is laid out in the widget's box and the visible
rectangle crops it rather than reflowing it. None of them is a dependency of the
build or of the release: the bridge opens the toolkit it finds and the widget
keeps its placeholder when it finds none.

### The page sandbox

`withSandbox(true)` is the default and it is a claim, so the guarantees it names
are fixed, small and checkable. Each name below is also what
`std.internal.webview.sandboxGaps()` reports when a backend cannot enforce it:

| Guarantee | What it means |
| --- | --- |
| `script` | the page runs script only when the program asked for it (`withScripts(true)`) |
| `ui` | no developer tools, no host objects, no default context menus |
| `dialogs` | the page cannot open a script dialog |
| `files` | a `file` source grants read access to its own directory, never the whole disk |
| `storage` | nothing the page writes (cookies, local storage, cache) reaches the disk |

`script` and `ui` are the core: every backend enforces them, so a confined page
never runs script the program did not allow and never reaches the host's
developer tools. The other three are enforced where the toolkit can express them
and reported by name where it cannot:

| Platform | Enforced | Reported as a gap |
| --- | --- | --- |
| Linux (WebKitGTK 4.1) | all five | none |
| macOS (`WKWebView`) | all five | none |
| Windows (WebView2) | `script`, `ui` | `dialogs`, `files`, `storage` |

The Windows gaps are the toolkit's, not the bridge's: the settings interface it
drives has no file-access switch, its user data folder is fixed when the process's
environment is created, and the vtable slot that turns script dialogs off is not
pinned by a header the bridge ships -- reading a slot the published `WebView2.h`
does not name there is a crash, not a compile error. A program that needs those
three on Windows needs a different engine, and it can see that before a page
loads.

The policy belongs to the *view*, not to the live page: a backend that confines a
page builds the toolkit object it needs when the view is created (WebKitGTK an
ephemeral `WebKitWebContext`, `WKWebView` a non-persistent `WKWebsiteDataStore`),
so `withSandbox` changing on an entry retires the view and creates a new one
rather than flipping a flag on a running document. That is also why the widget's
default reaches the bridge at creation: an entry that omits the field is
confined, because reading "no policy" as "no confinement" would make the looser
answer the default.

A backend with a gap says so once, on stderr
(`oskel: webview sandbox: this engine cannot enforce dialogs,files,storage`), the
first time a confined view is created. A program that would rather decide for
itself asks `std.internal.webview.sandboxGaps()` before it builds the page.

### The bridge channel

The value model crosses the bridge as bytes, not as JSON text.
`std.internal.webview_wire` is the contract, and it is ordinary portable Oskel
over `std.bytes` and `std.mem`, so the VM, a compiled image and a WebAssembly
module agree on it by construction. A message is a version byte and one value:

| Tag | Value | Payload |
| --- | --- | --- |
| `0x00` | `nil` | none |
| `0x01` / `0x02` | `false` / `true` | none |
| `0x03` | `int` a JavaScript number holds exactly | eight bytes, two's complement |
| `0x04` | `double` | an IEEE-754 binary64 |
| `0x05` | `string` | a `u32` byte length, then that many UTF-8 bytes |
| `0x06` | `array` | a `u32` count, then that many values |
| `0x07` | `map` | a `u32` count, then that many key/value pairs, each key a string value |
| `0x08` | `int` past 2^53 | eight bytes, two's complement |

Every length and count is big-endian and a map's keys are written in sorted
order, so one value has exactly one encoding: two messages are equal exactly when
the values are.

```text
1 "hi"          01 05 00000002 6869
[1, nil]        01 06 00000002 03 0000000000000001 00
{"a": true}     01 07 00000001 05 00000001 61 02
```

The message travels in a `std.mem.Buffer`, not as a runtime `Value`: `Value` is
the VM's in-process representation, it cannot cross an `extern "C"` boundary and
the three engines do not share one, so the boundary is bytes. A toolkit may still
move data between its own layers as JSON, a `GVariant` or an `NSDictionary` --
that is how WebKit and WebView2 are built -- but it is not this contract, and no
document is parsed on either side of it.

A round trip keeps `nil`, `bool`, `int`, `double`, `string`, `array` and `map`
identical, to the bit. It does not keep everything, and the module says so
instead of pretending: a `float` arrives as a `double` (the engine holds one as
a widened binary64 anyway, so the value is exact and the declared type is not), a
class instance arrives as a plain map (the class name is a header the wire does
not carry, and building an instance from a name is something the runtime cannot
do yet), a `function`, `ptr`, `cstring`, `range` or `error` is refused by name,
and an `int` past 2^53 is marked so the host hands it over as a `BigInt`
instead of rounding it.

### The two integer tags

A JavaScript number is a binary64: it represents every integer up to 2^53
exactly and no integer past it. The wire does not let the host round a value it
cannot hold, so it says which case it is carrying. An `int` whose magnitude is
at most 2^53 (`kMaxSafeInt`) travels as `0x03` and the host presents it as a
`Number`; any other `int` travels as `0x08` and the host presents it as a
`BigInt` -- or, on a host without one, as its decimal text -- never as a
`Number`. The payload is the same eight bytes either way and a reader accepts
both under either tag, so the tag is advice to the host, not a second encoding
of the value. Oskel itself has no such limit: an `int` is 64 bits in all three
engines, so a round trip inside Oskel keeps every one of them, and a program
that hands a page `9223372036854775807` gets it back unchanged.

Decoding is total. `tryDecode` answers `{ok, value, error}` and never raises, and
every length is checked against what the buffer still holds before it is used, so
a malformed message cannot make the decoder allocate more than it carries. The
errors name the byte: an empty message, a version this build does not read, an
unknown tag, a value that ends inside the buffer, a map key that is not a string,
trailing bytes, and nesting deeper than 64 levels.

The wire is the contract the host side is written against; the functions that
carry a message in and out of a page -- an `oskel.call`/`oskel.expose` pair over
the three toolkits -- are the next slice, and `docs/BACKLOG.md` §20 item 75(a)
tracks them. Until they land a program can encode and decode on its own, and the
fixture `tests/native_build_webview_wire.oskl` pins every tag byte for byte on
the VM, a native image and a WebAssembly module.

On an installed SDK the engine loads the bundled libraries itself:

```sh
oskel examples/ui/window.oskl
```

A native binary is just as direct. The compiler sees the `std.ui.window` import,
selects the hosted link mode, and adds the bundled SDL3 and Skia shim:

```sh
oskel build examples/ui/window.oskl -o ui-window
./ui-window
```

A source checkout that has not built the bundle can point at a directory with
the same files through `OSKEL_UI_LIBDIR`; `--link-lib` remains available for a
custom pair of libraries.

`oskel build --static-ui` links the optional static bundle instead, so the
executable carries SDL3 and the Skia shim and starts with no `libSDL3` or
`libskia_shim` beside it. The bundle lives under `lib/oskel/ui/static` and
`OSKEL_UI_STATIC_LIBDIR` names that `static` directory from a checkout that has
not installed it.
On Windows the default hosted link copies the two DLLs beside the image
because a PE import cannot search a directory the executable does not know;
`--static-ui` is the way to ship one file there. The static bundle is built
only when the build has a static SDL3 archive: a source build without one still
produces the shared runtime, and `--static-ui` reports that the bundle is
missing instead of emitting a half-linked image.

On Windows the image of a program that imports `std.ui.window` is a GUI binary:
the PE subsystem is `WINDOWS`, so the loader creates no console window behind
the frame. The process still inherits the standard handles of the terminal that
started it, so `print` output reaches that terminal; started from Explorer it
has no console and the output goes nowhere, as in any GUI program. A program
that does not import the module keeps the console subsystem, and `--subsystem
console` forces it back for a window program that wants a visible console:

```sh
oskel build examples/ui/window.oskl -o ui-window.exe --subsystem console
```

`--subsystem windows` is the other direction: a program that draws through a raw
`extern "C"` window API, without `std.ui.window`, gets the GUI image too. Both
values require `--mode hosted` on the Windows target, because the freestanding
image keeps its console subsystem.

| Function | Meaning |
| --- | --- |
| `run(title, root, width, height, maxFrames)` | open a window and run the event loop |
| `click(root, x, y)` | dispatch a press and release through `hitTest`; returns whether a handler ran or a checkbox changed state |

The widget layer also exposes the pointer primitives the window loop uses, so
a headless test can drive the same state:

| Function | Meaning |
| --- | --- |
| `pointerMove(root, x, y)` | mark the interactive widget under `(x, y)` hovered; returns whether the state changed |
| `pointerDrag(root, x, y)` | continue a scrollbar, slider or text-field selection drag at `(x, y)`; returns whether the value or selection changed |
| `pointerDown(root, x, y)` | mark the interactive widget under `(x, y)` pressed; returns whether the state changed |
| `pointerDownWithShift(root, x, y, shift)` | the same press, but a `shift` press on a text field keeps the anchor and moves the caret to the click; other widgets behave as `pointerDown` |
| `pointerUp(root, x, y)` | release the press; runs the handler or toggles the checkbox or switch only if the release lands on the pressed widget |
| `pointerCancel(root)` | clear hover and pressed when the pointer leaves the window or focus is lost |
| `click(root, x, y)` | a complete press and release at one point; also routes a bubbling `click` event |
| `dispatch(root, kind, x, y)` | route a named event at `(x, y)` through the tree; handlers installed with `Component.on(kind, fn)` run in capture, target and bubble order |
| `keyDown(root, key, ctrl, shift, alt)` | route a `keydown` to the focused widget (or the root when nothing is focused); a handler that calls `preventDefault()` suppresses the window's own action and makes the call return true |
| `applyTheme(root, theme)` | copy a theme's palette and radii onto the tree, skipping a field that no longer holds its built-in default; see [Theming and rounded corners](#theming-and-rounded-corners) |
| `focusNext(root)` / `focusPrevious(root)` | move focus through `Button`, `Checkbox`, `Switch`, `Radio`, `TextField`, `Slider`, `DoubleSlider`, `List`, `TreeView`, `Breadcrumb`, `Tabs`, `Expander`, `Rating`, `Chip`, `Pagination`, `Stepper`, `Select`, `Menu` and `MenuBar` in tree order |
| `clearFocus(root)` | drop focus from every interactive widget |
| `activateFocused(root)` | run the focused button or menu action, toggle the focused checkbox, switch, radio or chip, expand the focused expander, start editing the focused `Table` cell or `TreeView` label, or no-op on a text field, slider, pagination, stepper, list, breadcrumb, tabs or rating |
| `submitFocused(root)` | run a text field's `onSubmit`; an `Input` without one inserts a newline; on a searchable `Select` it selects the highlighted match; on an editing `Table` or `TreeView` it commits the draft; every other widget behaves like `activateFocused` |
| `insertText(root, text)` | insert `text` at the focused field's caret and call `onChange`; on a focused `MenuBar` it opens the matching header or searches the open menu; on an expanded searchable `Select` it appends to the filter; on an editing `Table` cell or `TreeView` label it inserts into the draft |
| `backspaceFocused(root)` / `deleteFocused(root)` | delete before or after the focused field's caret, or the focused `Table` cell or `TreeView` label draft; on a searchable `Select` backspace removes the last filter character |
| `moveCaretFocused(root, delta)` | move the focused field's, table cell's or tree label's caret by `delta` characters |
| `extendCaretFocused(root, delta)` | extend the focused field's selection by `delta` characters |
| `wordLeftFocused(root)` / `wordRightFocused(root)` | move the focused field's caret to the previous or next word boundary |
| `selectWordLeftFocused(root)` / `selectWordRightFocused(root)` | extend the focused field's selection to the previous or next word boundary |
| `deleteWordBackwardFocused(root)` / `deleteWordForwardFocused(root)` | delete the word before or after the focused field's caret, or its selection |
| `selectAllFocused(root)` | select the whole focused field |
| `selectHomeFocused(root)` / `selectEndFocused(root)` | extend the focused field's selection to the first or last character |
| `copyFocused(root)` / `cutFocused(root)` | the focused field's selected text; `cut` also deletes it |
| `pasteFocused(root, text)` | replace the focused field's selection with `text` |
| `undoFocused(root)` / `redoFocused(root)` | restore the focused field's previous or next edit, including its caret and selection; a new edit clears the redo stack |
| `composing(root)` | whether the focused field is showing an IME composition |
| `textInputArea(root)` | `[x, y, w, h, caret]` for the focused field, table cell or tree label in window coordinates, or an empty array when no field has focus; the window loop passes it to `SDL_SetTextInputArea` so the IME places its candidate window beside the caret |
| `homeFocused(root)` / `endFocused(root)` | move a focused field's caret, or a focused list/table/tree/breadcrumb/menu/tabs/segmented-control/rating/pagination/stepper/select selection, to the first or last position |
| `pageFocused(root, delta)` | move the focused list/table/tree/menu by one viewport of rows (`-1` up, `1` down), move an `Input` caret by one viewport, or page the nearest enclosing `Scroll` when the focused widget has no page action left |
| `adjustFocused(root, delta)` | move the focused slider by `delta` steps, the focused list/table/tree/breadcrumb/menu by `delta` items, the focused `MenuBar` by `delta` headers, set the focused switch off/on with a negative/positive delta, move the focused radio selection (skipping disabled items), change the active tab or segment, change the focused rating, move a `Pagination` by one page, adjust a `Stepper` by one step or change a `Select` |
| `expandFocused(root)` / `collapseFocused(root)` | open or close the focused `Expander`, open or close the selected `TreeView` branch, open or close the focused menu's submenu, or switch the focused `MenuBar`'s open menu; Left/Right call them before falling back to list adjustment |
| `dismissPopups(root)` | close every open popup submenu, every expanded `Select` and every visible dismissible `Modal` in the tree; Escape and a click outside the popup call it. A visible non-dismissible modal consumes Escape without closing |
| `tickAnimations(root)` | advance every `Spinner` and indeterminate `ProgressBar` in the tree by one frame and expire every timed `Toast`/`Tooltip`; the window loop calls it once per frame |
| `scrollAt(root, x, y)` | the deepest `Scroll` under `(x, y)`, or nil |
| `wheel(root, x, y, delta)` | scroll the overflowing `Input` under `(x, y)` without moving its caret, or the `Scroll` under it, by `delta` pixels |
| `wheelX(root, x, y, delta)` | scroll the `Scroll` under `(x, y)` horizontally by `delta` pixels |

## Browser (WebAssembly)

`std.ui` is also the UI layer for a WebAssembly build. The widget tree, layout,
display list, hit testing and event dispatch are pure Oskel, so a program that
imports `std.ui` (and `std.ui.browser`) builds with
`--target wasm32-freestanding-wasm` and needs no SDL3 or Skia. `std.ui.window`
is the native presentation layer and stays hosted-only; the browser host owns
its own canvas.

The module exports two scalar entry points, which `oskel build` emits as WASM
functions because they are `export fn` declarations:

```oskel
import std.ui as ui;
import std.ui.browser as browser;

var root = ui.Window("Demo", 640, 480,
  ui.Column(8, [ui.Text("Hello", 24),
                ui.Button("OK", () => print("clicked"))]));

export fn oskelFrame(width: int, height: int): int {
  _ = browser.frame(root, width, height);
  return 0;
}

export fn oskelEvent(kind: int, a: int, b: int, c: int): int {
  _ = browser.dispatch(root, kind, a, b, c);
  return 0;
}
```

`browser.frame` lays the tree out and prints one `@@frame <json>` line, an
`@@webviews <json>` line with the visible rectangle of every `WebView` (the
host positions one `<iframe>` per entry, because a canvas cannot paint a page),
plus an `@@ime <json>` line with the focused field's caret area when one is
focused.
`oskelEvent` receives one integer event from the host. `std.ui.browser` defines
the stable event codes
(`EVENT_POINTER_MOVE`, `EVENT_POINTER_DOWN`, `EVENT_POINTER_UP`,
`EVENT_POINTER_LEAVE`, `EVENT_WHEEL`, `EVENT_KEY_DOWN`, `EVENT_TEXT`,
`EVENT_TEXT_BEGIN`/`EVENT_TEXT_CHAR`/`EVENT_TEXT_END`, `EVENT_COMPOSE_BEGIN`/
`EVENT_COMPOSE_CHAR`/`EVENT_COMPOSE_END`, `EVENT_RESIZE`, `EVENT_CLOSE`) and
the modifier bits (`MOD_CTRL`, `MOD_SHIFT`, `MOD_ALT`, `MOD_META`), and maps
them to the same pointer, wheel, focus, text editing and keyboard calls the
native window loop makes. `EVENT_TEXT` carries one Unicode code point in `a`,
so a browser host never has to construct an Oskel string. A multi-code-point
transfer uses `EVENT_TEXT_BEGIN`, one `EVENT_TEXT_CHAR` per code point and
`EVENT_TEXT_END`; the bridge buffers the code points and calls
`ui.insertText` once, so `onChange` sees the whole string. The composition
events have the same shape but keep the text as an underlined preview until
`EVENT_COMPOSE_END`, and the host commits the final text through the text
protocol. Ctrl+C and Ctrl+X call `ui.copyFocused`/`ui.cutFocused` and print
`@@clipboard <json>` for the host; Ctrl+V is the host's job because the read is
asynchronous. Ctrl+Z calls `ui.undoFocused`; Ctrl+Shift+Z and Ctrl+Y call
`ui.redoFocused`. Ctrl+Left/Right and Ctrl+Shift+Left/Right call the word-wise
caret and selection helpers, and Ctrl+Backspace/Delete call the word-deletion
helpers.

`hosts/wasm/oskel_ui.mjs` is the Canvas 2D host: it draws `rect`, `line`,
`text`, `focus`, `clip`/`clipEnd` and `image` commands, maps pointer, wheel,
keyboard and composition events to the codes above, follows `ResizeObserver`,
and renders on demand, coalescing a burst of events into one animation frame. It
also writes Ctrl+C/Ctrl+X text to `navigator.clipboard` and sends Ctrl+V
through the text protocol. A `webview` command is the one thing it cannot draw:
the host keeps an absolutely positioned layer over the canvas, one clipping
`<div>` per entry of the `@@webviews` line with an `<iframe>` inside it, and
applies the entry's `radius` to the wrapper and its zoom and sandbox to the
page. The two rectangles in an entry are what makes a scrolled view behave: the
`<div>` sits at the visible rectangle (`x`/`y`/`w`/`h`, scaled with the canvas)
and cuts the page, which is laid out in the widget's own box
(`cx`/`cy`/`cw`/`ch`) and offset by `cx - x`/`cy - y` inside it. Sizing the
page to the visible rectangle instead would reflow the document on every scroll
step, so a partially visible view is cropped, exactly as the canvas clips every
other command. The page therefore floats above the canvas, so an overlay the
display list paints cannot cover it -- a program that must cover one hides the
widget. Pass `imeElement` with a focused
hidden input when
the page needs IME candidate windows; the host focuses it on pointer down and
listens for composition there. A frame computes the same damage rectangle as
`ui.damage` and clears/clips only that rectangle; an unchanged frame paints
nothing, and a changed clip command repaints the union of its old and new
rectangle. Pass a
positive `fps` to `startOskelUi` only when a `Spinner` or a timed `Toast` must
animate; every frame allocates in the module's bump arena, so an idle loop
would grow memory. `hosts/wasm/browser_ui.html` is a small demo page and
supplies the hidden IME input:

```sh
oskel build --target wasm32-freestanding-wasm \
  examples/ui/browser/main.oskl -o examples/ui/browser/browser.wasm
oskel build --target wasm32-freestanding-wasm \
  examples/ui/browser/gallery.oskl -o examples/ui/browser/gallery.wasm
oskel build --target wasm32-freestanding-wasm \
  examples/ui/browser/webview.oskl -o examples/ui/browser/webview.wasm
python3 -m http.server 8765
# open http://127.0.0.1:8765/hosts/wasm/browser_ui.html?module=../../examples/ui/browser/browser.wasm
# or ...?module=../../examples/ui/browser/gallery.wasm for the gallery
```

`examples/ui/browser/gallery.oskl` is the browser counterpart of
`examples/ui/gallery.oskl`: the same catalog, sidebar, pages, rounded panel,
footer and `Toast`/`Tooltip` overlays, and a themed `Modal` opened from the
button. It keeps the overlay positions in sync with the canvas size, so a
browser resize moves the toast and the tooltip with the page. Its checked-in
screenshot is `examples/ui/browser/screenshots/gallery.png`, generated by
`cmake -P tools/capture_browser_screenshot.cmake`. The default runs Chromium on
a private Xvfb display under openbox and captures the window with ImageMagick,
so the tab and address bar are visible; add `-DTOOL_ARGS=--headless` to capture
the canvas alone.
It uses `browser_ui.html?embed=1`, which hides the page header and fills the
viewport with the canvas. Add `&fps=30` to the page URL to animate the spinner;
the host is on-demand by default because each frame allocates in the module's
arena.

`examples/ui/browser/webview.oskl` is the embedded-page example: a
`WebView` with an inline document, a rounded hole and two buttons that
`navigate` between two pages, so the frame reloads in place. Its checked-in
screenshot is `examples/ui/browser/screenshots/webview.png`.

![Oskel web view in the browser](../examples/ui/browser/screenshots/webview.png)

The browser path has no SDL3 or Skia dependency and no native event loop. The
host uses the `@@ime` caret area to move the hidden input, so the IME candidate
window follows the caret; a frame without it falls back to the focus rectangle.
Clipboard access needs a secure context and the browser's permission. Image
sources are resolved by the page, so a relative path is relative to
`browser_ui.html`.

`std.internal.sdl`, `std.internal.skia`, `std.internal.skia_ui` and
`std.internal.skia_window` are implementation details. They are importable, but
they are not part of the public API and are not documented for users.

## Querying the tree

| API | Meaning |
| --- | --- |
| `Component.withId(id)` | name the widget for `findById`; the id is plain metadata and does not change layout or painting |
| `ui.findById(root, id)` | return the widget whose `withId(id)` set `id`, or `nil`; the walk covers `children`, `child`, `overlay` and `menuBar` |
| `ui.find(root, predicate)` / `ui.findAll(root, kind)` | return every widget matching a predicate or a `type()` name |
| `ui.scrollIntoView(root, target)` | move every ancestor `Scroll` so `target` is visible, inner first; true when an offset changed, so lay the tree out again |
| `ui.webviews(commands, width, height)` | the visible rectangle of every `webview` command, in paint order, with its `text` (source), `size` (mode), `radius` and `style`. Two rectangles travel per entry: `x`/`y`/`w`/`h` is the command's box intersected with the clip stack active at that point and clamped to the viewport -- where the host clips -- and `cx`/`cy`/`cw`/`ch` is the widget's own box, which is what the page is laid out in. A clipped view is cropped, not resized, so a scrolled page keeps its layout and the host translates it by `cx - x`/`cy - y`. A view the clip hid entirely is absent, which is what tells a host to remove the frame it embedded. This is the one implementation both hosts read |

## Widgets

| Class | Meaning |
| --- | --- |
| `Component()` | base for every widget: frame, `hover`/`pressed`/`focus`/`disabled` state, flex item properties (`withFlex(grow, shrink, basis)`), a corner radius (`withRadius(px)`, 0 by default), sibling paint order (`withZIndex(n)`, 0 by default) and no-op defaults; not drawn on its own |
| `Component(...).withDisabled(true)` | disables an interactive widget: it is not hit, takes no focus and paints muted colours; `withDisabled(false)` restores it |
| `Component.on(kind, fn)` / `off(kind, fn)` | install or remove an event handler. `pointerdown`, `pointerup`, `pointermove`, `click` and `wheel` are routed automatically; a handler on an ancestor observes its children's events. `emit(event)` runs the handlers directly |
| `Event(kind, x, y, bubbles)` | routed event: `target` is the hit widget, `currentTarget` the handler's widget, `phase` is `capture`, `target` or `bubble`; `stopPropagation()` ends the walk, `preventDefault()` marks it handled, `wheel` carries `delta`, and `keydown` carries `key`/`ctrl`/`shift`/`alt` |
| `Window(title, width, height, child)` | top-level frame and background; `withResponsive()` makes it follow the viewport passed to `layout`/`layoutWith` instead of its constructor size, so a resizable host window reflows; `withOverlay(child, x, y)` adds a layer drawn above `child`, hit-tested first and clipped to the window, for popups and menus that must escape the content tree. Pass an array (or use `withOverlays(children, x, y)`) to compose the widgets into one `Overlay`, so a modal, a toast and a tooltip share the slot |
| `Column(gap, children)` | vertical stack |
| `Row(gap, children)` | horizontal stack |
| `FlexLayout(direction, children)` | flex container; `direction` is `layout.Direction.ROW` or `layout.Direction.COLUMN`. `withGap(px)`, `withJustify(justify)`, `withAlign(align)`, `withWrap(bool)`, `withAlignContent(alignContent)` and `withPadding(px)` configure it. Children opt into growing, shrinking and a fixed basis with `withFlex(grow, shrink, basis)`; a negative basis keeps the measured main size. See [FlexLayout](#flexlayout) |
| `GridLayout(columns, children)` | fixed-column grid; cells share the inner width, each row takes its tallest child, and children wrap left to right and top to bottom. `withColumns(count)`, `withGap(px)` and `withPadding(px)` configure it. See [GridLayout](#gridlayout) |
| `StackLayout(children)` | overlay container; every child occupies the same box, later children paint on top, and hit testing walks in reverse paint order. A child's `withZIndex(n)` raises it above its siblings (equal values keep insertion order). `withAlign(align)` chooses `START`, `CENTER`, `END` or `STRETCH` (the default), and `withPadding(px)` insets the box. It shrink-wraps its children. See [StackLayout](#stacklayout) |
| `Overlay(children)` | viewport-filling layer container; every child gets the whole inner box, later children paint on top and hit testing walks in reverse paint order. A child's `withZIndex(n)` raises it above its siblings (equal values keep insertion order), so a modal can sit above a toast regardless of insertion order. Use it as the one `Window` overlay when a modal, a toast and a tooltip must share a frame; `add(child, x, y)` places a later child at a fixed offset instead of filling the box, and `withPadding(px)` insets it. Unlike `StackLayout` it fills the viewport |
| `CenterLayout(child)` | one child centered in the box; `withAlignment(horizontal, vertical)` chooses `START`, `CENTER`, `END` or `STRETCH` per axis, and `withPadding(px)` insets the box. See [CenterLayout](#centerlayout) |
| `SplitLayout(direction, first, second)` | two panes split by `ratio` percent along `direction` (`ROW` or `COLUMN`); `withRatio(percent)`, `withGap(px)`, `withDivider(bool)`, `withDividerColor(color)` and `withPadding(px)` configure it. See [SplitLayout](#splitlayout) |
| `BorderLayout(center)` | five named regions: `withNorth(child)`, `withSouth(child)`, `withWest(child)`, `withEast(child)` and `withCenter(child)`. North and south span the width, west and east take the middle band, and the center fills the rest; a missing region collapses. `withGap(px)` separates regions. See [BorderLayout](#borderlayout) |
| `DockLayout()` | ordered edge container; `add(child, layout.Edge.TOP/BOTTOM/LEFT/RIGHT/FILL)` docks each child to the current rectangle in insertion order, and `withGap(px)` separates regions. Add the `FILL` child last. See [DockLayout](#docklayout) |
| `FlowLayout(children)` | left-to-right flow that wraps at the available width; `withGap(px)` separates items, `withLineGap(px)` separates lines, and `withJustify`/`withAlign` position each line. See [FlowLayout](#flowlayout) |
| `AspectRatioLayout(ratio, child)` | one child constrained to `width / height = ratio`; `withRatio(ratio)` and `withAlignment(horizontal, vertical)` configure it. See [AspectRatioLayout](#aspectratiolayout) |
| `Padding(all, child)` | inset one child |
| `Panel(background, padding, child)` | filled surface around one child; `Panel(...).withSize(width, height)` pins either dimension (0 leaves it measured), so a row of cards can share one width |
| `Card(title, child)` | bordered surface with a title strip above one child; `withPadding(px)`, `withSize(width, height)` and `withStyle(background, borderColor, titleColor, titleBackground)` adjust it. The title strip is 28 px, the heading is inset by `titleInset` (12 px) and the child fills the rest below it, so `withPadding(0)` keeps the heading off the border |
| `Spacer(height)` | empty vertical space |
| `Divider()` | one-pixel rule; `withVertical(true)`, `withThickness(px)` and `withColor(color)` adjust it. Display-only, never hit |
| `Icon(glyph)` | one glyph or vector icon; a name such as `check`, `chevron-right`, `plus` or `x` draws as stroked lines, and any other text uses the text primitive. `withSize(px)` and `withColor(color)` adjust it. Display-only |
| `IconButton(glyph, onClick)` | square glyph or vector-icon button with the `Button` colours, disabled state and focus ring; a click, Space or Return runs `onClick`. `withSize(px)` sets the glyph size and `withPadding(px)` the square inset |
| `Link(label, onClick)` | focusable text link with an underline; a click, Space or Return runs `onClick`. `withStyle(color, hoverColor)`, `withSize(px)` and `withUnderline(bool)` adjust it |
| `Avatar(label)` | circular identity chip with a short label such as initials; `withSource(path)` draws a bitmap instead. `withSize(px)` and `withStyle(background, color)` adjust it. Display-only |
| `Skeleton(width, height)` | loading placeholder block; a zero width fills the parent's width. `withSize(width, height)`, `withColor(color)` and `withRadius(px)` adjust it. Display-only |
| `EmptyState(title, message, action)` | titled empty-state block with a heading, a muted explanation and an optional action widget (`nil` for none); `withGap(px)`, `withTitleColor(color)` and `withMessageColor(color)` adjust it. It lays out and focus-walks like a column |
| `Toolbar(children)` | horizontal control strip with padding, a background and a bottom rule; `withPadding(px)`, `withHeight(px)`, `withGap(px)` and `withStyle(background, borderColor)` adjust it. It lays out and focus-walks like a row |
| `StatusBar(children)` | compact horizontal status strip with padding, a background and a top rule; `withPadding(px)`, `withHeight(px)`, `withGap(px)` and `withStyle(background, borderColor)` adjust it. It lays out and focus-walks like a row |
| `SegmentedControl(labels, selected, onChange)` | compact rounded selector; a click, Left/Right while focused or `select(index)` changes the active segment and calls `onChange(index)`. It inherits the `Tabs` style, disabled-item and Home/End methods, without the underline |
| `ToggleButton(label, checked, onChange)` | `Button` that keeps a checked state; a click, Space or Return flips it and calls `onChange(checked)`. `withCheckedStyle(background, hoverBackground, pressedBackground, color)` sets the selected colours; the unchecked ones come from `Button` |
| `Combobox(value, options, placeholder, onChange)` | editable text field with a filtered suggestion list; typing filters the options, a row click or Return commits it and calls `onChange(value)`, and a header click opens or closes the list. `withOptions`, `withRows` and `withListStyle` adjust it |
| `Calendar(year, month, selected, onChange)` | month grid; a day click selects it, the header arrows change the month, the arrow keys move the selection and Home/End jump to the first or last day; `onChange(date)` receives the new `Date`. `withSize` and `withStyle` adjust it |
| `DatePicker(value, onChange)` | inline date picker: a `Calendar` with an ISO caption, a nil value meaning today, and `text()`, `value()` and `selectToday()` helpers |
| `DateRangePicker(start, end, onRange)` | two inline `DatePicker`s labelled Start and End. Choosing a start after the end moves the end with it (and the reverse), so `range()` is never inverted; `text()`, `days()` and `selectToday()` summarise it |
| `TimePicker(value, onChange)` | a `TextField` for `HH:MM`. `text()`, `hour`, `minute` and `setTime(h, m)` expose the value; `withStep(minutes)` and Up/Down step by that many minutes and wrap at midnight. Typing is free-form: `onChange(value)` runs only when the text is a valid time, and `submit()` restores the last valid value when it is not |
| `ColorPicker(selected, onChange)` | grid of colour swatches; a click, the arrow keys, Home/End or `select(index)` changes the selection and calls `onChange(color)`. `withPalette`, `withColumns`, `withSize` and `withStyle` adjust it |
| `FilePicker(entries, selected, onSelect, onOpen)` | file/folder browser over a caller-supplied array of `{name, dir, size?}` maps; a click selects and opens a row, the arrow keys move the selection and Home/End jump to the ends. `withPath`, `withRowHeight`, `withSize` and `withStyle` adjust it; it never touches the file system |
| `CodeEditor(value, placeholder, onChange)` | `Input` with a line-number gutter; it keeps every multi-line editing path and adds `insertTab()`, `lineCount()`, `withGutter`, `withTabSize` and `withLanguage`. Syntax highlighting is left to the renderer |
| `Text(content, size)` | black text; `withColor(color)` sets an ARGB colour, `withWeight(400..700)` sets the glyph weight, `withAlign(0|1|2)` sets the horizontal alignment (left, center, right), `withLetterSpacing(px)` sets the tracking, `withLineHeight(px)` sets the baseline distance and `withWrap()` breaks long lines at the available width |
| `Badge(label)` | small coloured label; `withStyle(background, color)`, `withSize(px)` and `withPadding(x, y)` adjust it. Display-only |
| `Chip(label, selected, onChange)` | compact toggle label for filters and tags; a click or Space flips `selected` and calls `onChange(selected)`. `withStyle(background, selectedBackground, hoverBackground, color, selectedColor)` and `withSize(paddingX, paddingY, size)` adjust it. Focusable and disabled-aware |
| `Alert(message, onClose)` | coloured message banner; `withTitle(text)`, `withKind("info"/"success"/"warning"/"error")`, `withStyle(background, borderColor, color, accentColor)` and `withSize(padding, size)` adjust it. When `onClose` is not nil it paints a close button and a click on it runs the callback; otherwise it is display-only |
| `Select(options, selected, onChange)` | selector; the header opens an in-place option list on a click, Space or Return. A click on an option selects it, closes the list and runs `onChange(index)`; Left/Right (or Up/Down) change the selection while collapsed and the highlight while expanded. `withMultiple(onSelectionChange)` makes it a checkbox list: a row click toggles it and keeps the list open, `selectedItems`/`selectedCount()`/`selectedLabels()`/`isSelected(index)` expose the selection, and `onSelectionChange(indexes)` receives the selected indexes. `withSearchable(true)` adds a filter row; `ui.insertText`/`ui.backspaceFocused` drive it, `search`/`searchBackspace`/`clearSearch` call it directly, and Return selects the highlighted match. `withSearchMode("fuzzy")` matches the query's characters in order (so `ape` matches `Apple`), while any other value keeps the case-insensitive substring filter. `withOptions`, `withStyle`, `withSize` and `withDisabled` adjust it |
| `TransferList(items, onChange)` | two `List`s with move buttons between them; the left column holds the pickable items and the right the picked ones. `items()` reads the picked column, `moveRight`/`moveLeft` move the highlighted row, `moveAllRight`/`moveAllLeft` move every row, and `onChange` runs after each move. `withTitles(left, right)` and `withListWidth(px)` adjust it |
| `TabView(labels, contents, selected, onChange)` | `Tabs` header plus the body of the selected tab; `contents` holds one widget per label, and changing the tab swaps the body and runs `onChange(index)`. `withGap` and `withStyle` adjust it |
| `Spinner()` | three-dot indeterminate loading indicator; `withSize`, `withGap`, `withStyle`, `withFrame` and `tick()` adjust it. Display-only; `ui.tickAnimations(root)` advances it from the window loop |
| `Modal(title, child, width, height, onClose)` | full-viewport scrim with a centered card; place it as `Window.withOverlay(modal, 0, 0)`. `withSize`, `withPadding`, `withDismissible`, `withStyle`, `withScrim`, `show`, `hide` and `close` adjust it. While visible, focus traversal is trapped in the modal; the close button, a scrim click when dismissible, and Escape run `onClose` |
| `Dialog(title, message, width, height, onClose)` | `Modal` with a wrapped message body and a caller-supplied button row anchored at the bottom-right corner. Build the buttons after the dialog exists so a handler can close it: `dialog.withButtons([ui.Button("Cancel", () => dialog.close()), ...])`. `withMessageStyle(color, size)` adjusts the message; the inherited `Modal` methods and the close button still apply |
| `ConfirmDialog(title, message, confirmLabel, onConfirm, onClose)` | facade helper that builds a `Dialog` with Cancel and a labelled confirm button; `onConfirm` runs before the dialog closes |
| `Popover(content, anchor)` | floating surface anchored to a widget or `[x, y, w, h]` rectangle. Place it as `Window.withOverlay(popover, 0, 0)`; `show`, `hide` and `toggle` control it. `withPlacement("bottom-start")` (also `bottom-end`, `top-start`, `top-end`) flips to the other side and clamps to the viewport when needed; `withGap(px)`, `withOffset(x, y)`, `withPadding(px)`, `withStyle(background, borderColor, shadowColor)` and `withDismissOnOutside(bool)` adjust it. A click outside closes it and runs `onClose` when `withOnClose` installed one |
| `Toast(message, kind, onClose)` | notification banner with `Alert` colours and an optional close button; `show(message)`, `showFor(message, ms)`, `hide`, `withVisible`, `withTimeout(ms)`, `withKind` and the `Alert` styling methods adjust it. Place it with `Window.withOverlay(toast, x, y)`; `withTimeout` expires it through `ui.tickAnimations(root)` and runs `onClose`, while a zero timeout leaves expiry to the owner |
| `ToastStack(maxVisible)` | overlay layer that stacks `Toast` notifications; `push(message, kind, timeout)` adds one and returns it, `clear()` removes them all and `count()` reports the visible ones. `withPlacement("top-right")` (the default), `top-left`, `top-center`, `bottom-right`, `bottom-left` or `bottom-center` chooses the corner, and `withGap`, `withMargin` and `withWidth` tune the spacing. When the stack exceeds `maxVisible` it hides the oldest; expired or closed toasts are dropped on the next tick or layout. A hovered toast pauses its countdown and resumes with the remaining time; `withPauseOnHover(false)` turns that off. Place it with `Window.withOverlay(stack, 0, 0)` |
| `Tooltip(message)` | floating label primitive; `show`, `showFor(ms)`, `hide`, `withVisible`, `withTimeout(ms)`, `withStyle` and `withSize` adjust it. It never takes focus or pointer events. Place it with `Window.withOverlay(tooltip, x, y)` and toggle it from the owner's hover state; a timeout hides it through `ui.tickAnimations(root)`. `withAnchor(widgetOrRect, gap)` centers it above that anchor, flips it below when the top overflows and clamps it to the viewport; `withPlacement("bottom")` starts below |
| `Button(label, onClick)` | blue button with white text, distinct hover/pressed shades and a focus ring. `withIcon(name)` draws a vector icon instead of the label, so `Button("", onClick).withIcon("x")` is an icon button. `withGradient(to)` fills the face with a two-stop gradient; `withShadow(color, blur, dy)` lifts it off the surface |
| `Carousel(slides, onChange)` | one slide at a time with vector chevron controls and an `n / total` label. `next()`, `previous()` and `goTo(i)` wrap in both directions, an empty list shows `No slides`, and `current()`, `count()` and `index` read it |
| `OtpInput(digits, onChange)` | a fixed-length numeric code drawn as one box per digit. `insert` drops non-digits and stops at `digits`, `withComplete(onComplete)` runs once the last box fills, and `code()`, `setCode()` and `clear()` read or replace it |
| `SearchField(value, placeholder, onChange)` | a `TextField` with a vector cross clear control when non-empty and `withSearch(onSearch)`. Return and the clear control call `onSearch(value)`, so a caller can reset results without watching every keystroke |
| `PasswordField(value, placeholder, onChange)` | a `TextField` that renders one `mask` per character. `reveal` (or `withReveal(true)`) shows the value, and the right-edge `show`/`hide` control toggles it; `text()` always returns the real value |
| `NumberField(value, min, max, step, onChange)` | an integer `TextField` with minus/plus steppers. Typing stays free-form and commits only a whole number; `number()`, `setNumber(n)`, `adjust(delta)` and `withStepper(background, color)` complete it |
| `TagInput(tags, placeholder, onTags)` | a row of removable `Chip`s over a `TextField`. A comma or Return commits the current word, a chip click removes it, duplicates and blanks are ignored; `addTag`, `removeTag`, `setTags`, `values()` and `text()` edit or read the list |
| `Button(...).withStyle(background, color)` | explicit colours; hover and pressed reuse the background |
| `Button(...).withStates(background, hoverBackground, pressedBackground, color)` | explicit colours for each pointer state |
| `SplitButton(label, onClick, items, onSelect)` | a primary `Button` plus a chevron that opens a `Menu` of related actions. The left side runs `onClick`; the right side toggles the menu, and selecting a row closes it. `withMenuWidth(px)` and `withArrowStyle(background, hoverBackground)` adjust it; the inherited `Menu` styling methods apply to `menu` |
| `Checkbox(label, checked, onChange)` | 16 px box plus label; a click or Space toggles `checked` and calls `onChange(checked)`. A checked box paints a vector check; `withMark(glyph, size, color)` replaces it with another vector icon name or a text glyph (an empty glyph keeps only the filled square) |
| `Switch(label, checked, onChange)` | track and thumb plus a label; a click or Space toggles `checked` and calls `onChange(checked)`, and Left/Right while focused set it off/on. `withStyle(trackColor, onColor, thumbColor)` and `withDisabled(true)` adjust it |
| `Radio(label, checked, onChange)` | round selector; a click selects it and calls `onChange(true)`. A click on an already-selected radio is inert, so a `RadioGroup` owns the mutual exclusion. `withStyle(background, borderColor, selectedColor, color)` and `withDisabled(true)` adjust it |
| `RadioGroup(labels, selected, onChange)` | vertical group of `Radio`s with exactly one selected; clicking a radio, Left/Right/Up/Down while focused or `select(index)` changes the selection and calls `onChange(index)`. Arrow movement skips disabled items. `withGap(px)`, `withStyle(background, borderColor, selectedColor, color)`, `withDisabledItem(index, disabled)`, `isItemDisabled(index)` and `withDisabled(true)` adjust it. `radios` exposes the child widgets and `selected` the index |
| `Slider(min, max, value, onChange)` | integer slider, horizontal by default; a click or drag sets `value`, the arrow keys adjust it while focused, and every change calls `onChange(value)`. `withVertical(true)` makes it vertical, fills upward from the bottom and swaps its preferred dimensions (24 × 160 by default); Up increases and Down decreases. `withStep(step)` snaps to a grid, `withTicks(step)` draws a mark every `step` values (`withTicks(0)` hides them), `withTickColor(color)` sets the tick colour, and `withStyle(trackColor, fillColor, thumbColor)` sets the track, fill and thumb colours |
| `DoubleSlider(min, max, value, onChange)` | floating-point slider, horizontal by default; it maps a fixed internal grid to `[min, max]`, so the drawing, pointer hit testing and focus ring are the same path as `Slider`. A click or drag sets `value`, the arrow keys adjust it while focused, and every change calls `onChange(value)`. `withStep(step)` snaps to a decimal grid, `withVertical(true)` swaps the axes, `withTicks(step)` draws marks (`withTicks(0)` hides them), `withTickColor(color)` sets the tick colour, and `withStyle(trackColor, fillColor, thumbColor)` sets the track, fill and thumb colours |
| `ProgressBar(value, max)` | horizontal track with a fill; `setValue(value)` clamps to `0..max` and `percent()` reports the rounded percentage. `withStyle(trackColor, fillColor, color)`, `withLabel(true)` and `withHeight(px)` adjust it. `withIndeterminate(true)` turns it into an animated loading bar: `tick()` advances a moving segment and `ui.tickAnimations(root)` does it from the window loop; the label is hidden, `isIndeterminate()` reports the mode and `withIndeterminate(false)` restores the determinate fill. Display-only |
| `Sparkline(values, width, height)` | small trend chart: scales `values` into the box and draws a continuous line, or a row of bars with `withBars(true)`. `withRange(min, max)` pins the vertical scale, `withStyle(color, background)` sets the line and background, and `withGap(px)`, `withPadding(px)`, `withLineWidth(px)` and `withLastPoint(bool)` adjust the plot. Display-only |
| `Pagination(page, pageCount, onChange)` | previous, one button per page and next; a click selects the page under the pointer, Left/Right (or Up/Down) move one page while focused and Home/End jump to the ends. `select(page)`, `selectFirst()` and `selectLast()` are programmatic; `withStyle(background, activeBackground, hoverBackground, color, activeColor)`, `withSize(paddingX, paddingY, size)` and `withGap(px)` adjust it |
| `Stepper(value, min, max, step, onChange)` | numeric value between minus and plus buttons; a click, Left/Right or Up/Down adjusts it while focused and `onChange(value)` runs on every change. `withRange(min, max)`, `withStep(step)`, `withSize(buttonWidth, size)` and `withStyle(background, buttonBackground, hoverBackground, color)` adjust it; `selectFirst()` and `selectLast()` jump to the bounds |
| `Rating(value, max, onChange)` | row of stars; a click sets the value, clicking the same star clears it to zero, and Left/Right while focused adjust it, Home/End jump to the ends. `withGlyphs(filled, empty)`, `withSize(px)`, `withGap(px)`, `withStyle(color, emptyColor, hoverColor)` and `withDisabled(true)` adjust it. Hovering previews the value without changing it |
| `List(items, selected, onSelect)` | vertical string list; a click selects a row, the arrow keys move the selection, and Home/End/PageUp/PageDown jump to the ends or page by one viewport while focused. `selected` is an index or `-1`, and every change calls `onSelect(index)`. `withRowHeight(px)`, `withSize(px)` and `withStyle(background, hoverBackground, selectedBackground, color, selectedColor)` adjust it; `withDisabledItem(index, disabled)` and `withDisabledItems(indexes)` disable individual rows; `withRowBuilder(count, builder)` builds rows on demand and virtualizes the list inside a `Scroll`, and `itemAt(index)` reads any row; put it inside a `Scroll` when the rows overflow |
| `Table(columns, rows)` | grid: a header row plus one string cell per column. Columns share the available width equally by default; `withColumnWeights(weights)` sets relative widths and `withAlignments(values)` sets `left`, `right` or `center` per column. `withColumnTypes(types)` marks a column `"number"` so it sorts by value (`2` before `10`); any other entry, or a column past the end of the list, keeps the text comparison, and a cell that is not a number sorts after the numbers in either direction. `withHeaderStyle(background, color, height)` sets the header row, and each cell is clipped to its column. It is display-only until `withSelectable(onSelect)` makes a click or the arrow keys select a row; Home/End/PageUp/PageDown move the selection and `select(index)` sets it directly. `withEditable(onEdit)` enables cell editing: Return or a click on the selected cell starts an editor, text input and Backspace/Delete edit it, and Return commits and reports `onEdit(row, column, value)`. `selectedColumn`, `beginEdit()`, `commitEdit()`, `cancelEdit()`, `insertEdit(text)` and `editArea()` are the programmatic surface. `withSortable(onSort)` sorts on a header click, flips the direction on a second click and shows a vector chevron on the active column; `withSortColumn(column, ascending)` and `sortBy(column, ascending)` sort directly and report `onSort(column, ascending)`. Sorting resets the selection. `withStickyHeader(true)` pins the header to the top of the enclosing `Scroll` viewport while the rows move under it, and keeps sorting and resizing reachable there. `withRowBuilder(count, builder)` virtualizes the rows: `builder(index)` returns one cell array and only the rows inside a `Scroll` viewport are built and painted; sorting reads each row once and keeps a source-index order, and editing reports the source row index to `onEdit` so the owner updates its backing store (the order stays until the next sort). Put it inside a `Scroll` when the rows overflow |
| `TreeView(nodes, onSelect)` | hierarchical list. Each node is a map with a `label` string, an optional `children` array and an optional `expanded` flag; a branch shows a vector plus/minus arrow, a label click selects the row and calls `onSelect(node)`, and the arrow keys move the selection while focused. Toggling a branch clears the selection. Right expands the selected branch and Left collapses it; Home/End/PageUp/PageDown jump or page the selection. `select(index)`, `expand()`, `collapse()`, `selectFirst()`, `selectLast()`, `visibleCount()` and `selectedNode()` are the programmatic surface. `withRowHeight(px)`, `withIndent(px)`, `withSize(px)`, `withPreferredWidth(px)`, `withStyle(background, hoverBackground, selectedBackground, color, selectedColor)` and `withDisabled(true)` adjust it; `withDraggable(onMove)` moves a row onto a branch or after a leaf and reports `onMove(node, parent, index)`, and `withRenamable(onRename)` starts an inline editor on Return and reports `onRename(node, label)`; `beginRename()`, `commitRename()`, `cancelRename()` and `editArea()` are the programmatic surface. Put it inside a `Scroll` when the rows overflow: only the rows in the visible range are built and painted, so both the display list and the row allocations stay bounded by the viewport. |
| `Breadcrumb(labels, selected, onSelect)` | horizontal navigation trail. A label click selects it and calls `onSelect(index)`, Left/Right move the selection while focused, Home/End jump to the first or last item, and disabled items are skipped. `withSize(paddingX, paddingY, size)`, `withGap(px)`, `withSeparator(text)`, `withSeparatorColor(color)`, `withStyle(background, hoverBackground, selectedBackground, color, selectedColor)`, `withOverflow(maxItems)`, `withDisabledItem(index, disabled)`, `withDisabledItems(indexes)` and `withDisabled(true)` adjust it; `select(index)`, `selectFirst()`, `selectLast()`, `isItemDisabled(index)` and `closeOverflow()` are the programmatic surface |
| `Menu(items, onSelect)` | vertical action menu; hovering or moving with the arrow keys highlights a row, Home/End/PageUp/PageDown jump or page the highlight, and a click, Return or Space runs `onSelect(index)`. Unlike `List`, the highlight is not a persistent selection. `withRowHeight(px)`, `withSize(px)` and `withMenuStyle(background, activeBackground, color, activeColor)` adjust it; `withDisabledItem(index, disabled)` and `withDisabledItems(indexes)` disable individual rows; `withSeparator(index, true)` and `withSeparators(indexes)` draw dividers; `withCheckedItem(index, checked)` and `withCheckedItems(indexes)` make rows checkable; `withSubmenu(index, child)` attaches a child menu, `withSubmenuExpanded(index, expanded)`/`withSubmenuCollapsed(index)` set its inline state, `isSubmenuExpanded(index)` reports it and `toggleSubmenu(index)` flips it; `withPopup(true)` switches submenus to floating panels opened by `openSubmenu(index)` and closed by `closePopup()`; typing a prefix jumps to the next visible row that starts with it (case-insensitive, 800 ms buffer, repeated keys cycle) and an open popup forwards the prefix to its submenu; put it inside a `Scroll` when the rows overflow |
| `MenuItem(label)` | row descriptor for `Menu`; `withShortcut(text)` draws a right-aligned shortcut, `withIcon(name)` puts a vector icon or text glyph before the label, `withDisabled(true)` disables the row, and `withCheckable(true)`/`withChecked(true)` add a check box. Strings and `MenuItem` values can be mixed in one menu |
| `ContextMenu(items, onSelect)` | a `Menu` opened at a pointer position. Place it as `Window.withOverlay(menu, 0, 0)` and call `openAt(x, y)`; the panel flips and clamps to the viewport. Selecting a row runs `onSelect(index)` and closes it; a click outside closes it when `dismissible` is true. `withWidth(px)`, `withDismissible(bool)`, `withOnClose(fn)`, `withPanelStyle(background, borderColor, shadowColor)` and the inherited `Menu` methods adjust it |
| `TextField(value, placeholder, onChange)` | single-line input; a click places the caret and a drag selects, Shift+click extends from the previous caret to the click and a drag after it keeps that anchor, a double click selects the word under the pointer and a triple click selects the line (dragging after either stays word- or line-granular), `selectWordAt(index)`/`selectLineAt(index)` are the programmatic forms, Home/End move the caret to either end, Ctrl+Home/End reach the document ends, Shift+arrows/Home/End select, Ctrl+Shift+Home/End select to the document ends, Ctrl+Left/Right move by word and Ctrl+Shift+Left/Right extend by word, Ctrl+Backspace/Delete remove a word, Ctrl+A/C/X/V select all and copy/cut/paste, Ctrl+Z undoes and Ctrl+Shift+Z/Ctrl+Y redoes an edit (restoring the caret and selection), IME composition is shown inline and committed by text input, `withSubmit(callback)` runs on Return and `withStyle(background, focusBackground, color, placeholderColor)` sets its colours |
| `Input(value, placeholder, onChange)` | multi-line input; explicit newlines start rows and a long row soft-wraps at its last space or, for one long word, at a character boundary. `withRows(n)` sets the visible height and the field scrolls vertically to keep the caret visible. A click places the caret, a drag selects across rows, Shift+click extends across rows from the previous caret, a double click selects a word and a triple click selects the logical line even when it wraps, Home/End move to the visual row's ends, Up/Down move by visual row, PageUp/PageDown move by one viewport, Shift+Up/Down and Shift+PageUp/PageDown extend the selection by a row or a page, and the editing, clipboard and IME surface is the same as `TextField`. The wheel scrolls an overflowing field without moving the caret; `scrollBy(delta)` is the programmatic form, and the next edit or caret move brings the caret back into view. Return inserts a newline unless `withSubmit(callback)` installed `onSubmit`. `withPreferredWidth(px)` sets the width used when the parent leaves it unbounded |
| `Tabs(labels, selected, onChange)` | horizontal tab strip; a click, Left/Right while focused or `select(index)` changes the active tab and calls `onChange(index)`, and Home/End jump to the ends. `withStyle(background, activeBackground, hoverBackground, color, activeColor)`, `withUnderline(color, height)`, `withSize(paddingX, paddingY, size)`, `withPadding(x)`, `withGap(px)`, `withDisabledItem(index, disabled)`, `withDisabledItems(indexes)` and `withDisabled(true)` adjust it |
| `FormField(label, child)` | vertical label above one child, the usual wrapper for an `Input` or `TextField`; `withGap(px)`, `withLabelSize(px)` and `withLabelColor(color)` adjust it. `withRequired(true)` appends `*` to the label, `withHelp(text)` adds a hint below the child and `withError(text)` replaces that hint with a validation message (`clearError()` removes it, `hasError()` reports it). `withValidator(check)` installs a validator that receives the child and returns `""` when it passes or the message to show; `validate()` runs it. It lays out and focus-walks like a column |
| `Scroll(viewport, child)` | fixed-height viewport over one child; `offset` and `scrollBy(delta)` move the content vertically, `page(delta)` moves it by one viewport, and drawing is clipped to the viewport. `withStep(step)` sets the wheel step (40 px by default). `withAutoViewport()` takes the height the parent assigns instead of `viewport`, which lets a `FlexLayout` column resize the visible area; give it `withFlex(1, 1, 0)`. When the content overflows, a scrollbar is drawn at the right edge; its thumb can be dragged, and a track click pages towards the pointer. `withScrollbar(false)` hides both bars. `withHorizontal(true)` keeps the child's measured width and adds `offsetX`, `scrollByX(delta)`, `scrollToX(value)`, `maxOffsetX()` and a bottom scrollbar, so a row can be wider than its viewport; give it a fixed width (a `Window`, or a `Panel.withSize`) so the overflow is real. Both axes can overflow at once. A `Scroll` nested inside another clips its child's visible range to the intersection, so a virtualized `List` inside both builds only the rows visible in both. |
| `Expander(title, expanded, child)` | collapsible section: a header toggles `expanded` on a click or Space and the child is laid out only while expanded. `withHeaderHeight(px)`, `withPadding(px)`, `withStyle(background, hoverBackground, pressedBackground, color)` and `withDisabled(true)` adjust it; disabling it also disables its child |
| `Image(source, width, height)` | bitmap loaded from `source` and drawn into a `width` by `height` box; the renderer resolves the path. `withFit("contain")` preserves the source ratio and centers the image, `withFit("cover")` fills the box and clips the overflow, and `withFit("fill")` (the default) stretches it. `withPlaceholder(text, background, color)` paints a background and label before the image, so a source that fails to decode still shows a box; `withRadius(px)` clips the image to rounded corners |
| `imageRect(x, y, w, h, naturalWidth, naturalHeight, fit)` | destination rectangle for one of those fit modes; backends use it after decoding the source |
| `std.ui.webview.WebView(source, width, height)` | a page embedded in the tree: the widget carries the source, the box and the policy, and the display list names the hole the host fills. It lives in its own module, outside `std.ui` and `std.ui.widgets` (`import std.ui.webview.WebView;`, or `import std.ui.webview as webview;` and `webview.WebView(...)`), because it is not a control the tree activates. The mode follows the source -- a scheme is a URL, `file:` or a plain path a file, a source starting with `<` an inline document -- and `withMode("url" \| "file" \| "html")` pins it. `withScripts(false)` (the default), `withSandbox(true)` (the default), `withTransparent(true)`, `withZoom(1.5)`, `withBackground(color)`, `withBorder(color)` (the one-pixel frame the widget paints under the page, so a host with no engine still shows an edge) and `withPlaceholder(text, background, color)` configure it; `navigate(source)` moves the page without moving the widget, and `withVisible(false)` drops it from the list (which is how a program uncovers an overlay the host would leave under the page). `ui.webviews` answers the visible rectangle of each one |

A widget is a class extending `Component`, which implements the `Widget`
contract. The base lives in `std/ui/widgets/Component.oskl`; import it
directly to extend it (`import std.ui.widgets.Component as Component;`), while
`ui.Component()` through the facade still constructs one. `Component` owns the
frame (`x`, `y`, `w`, `h`), the pointer/focus
state (`hover`, `pressed`, `focus`, `disabled`), the flex item properties
(`flexGrow`, `flexShrink`, `flexBasis`) and the no-op defaults for
`measure`, `place`, `collect`, `hitTest`, `setHover`, `setPressed` and
`clearPressed`; a subclass overrides only what it needs. It never paints,
listens for events or knows a backend: the display list and the window loop stay
outside the base. `type(node)` reports the concrete class name, so a `Checkbox`
is a `Checkbox`, not a map with a `kind`. Oskel erases classes to maps with a
method table, so the VM and `oskel build` run the same code.

`withDisabled(true)` is meaningful on the interactive widgets (`Button`,
`Checkbox`, `Switch`, `Radio`, `RadioGroup`, `TextField`, `Input`, `Slider`,
`DoubleSlider`, `List`, `Table`, `TreeView`, `Breadcrumb`, `Menu`, `MenuBar`,
`Tabs`, `SegmentedControl`, `Expander`, `Rating`, `Chip`, `Pagination`,
`Stepper`, `Select`, `IconButton`, `ToggleButton` and `Link`). It clears
hover, pressed and focus, makes `hitTest` return `nil`, removes the widget from
focus traversal, and turns every pointer, keyboard, drag and IME handler into a
no-op. Disabling an `Expander` disables its child too, so the whole section is
inert. The display list still contains the widget, but it paints
`disabledBackground` and `disabledColor` and never appends a `focus` command.
`withDisabled(false)` restores the normal behaviour without moving the widget in
the layout. `Alert` is display-only unless it has an `onClose`; disabling it
also disables that close button.

`List`, `Table`, `TreeView`, `Breadcrumb`, `Menu`, `RadioGroup` and `Tabs` can
also disable individual items. `withDisabledItem(index, disabled)` toggles one
item, `withDisabledItems(indexes)` disables a set on `List`, `Table`,
`TreeView`, `Breadcrumb`, `Menu` and `Tabs`, and `isItemDisabled(index)` reports
the state. A disabled item paints
`disabledColor`, receives no hover or selected background, and is skipped by
pointer selection, the arrow keys, Home/End/PageUp/PageDown and
`selectFirst`/`selectLast`. A disabled `Menu` item cannot be highlighted and
`activate` ignores it; disabling the active item clears the highlight. A whole
widget disabled with `withDisabled(true)` still makes every item inert.

`Table` stays display-only until `withSelectable(onSelect)` installs a callback;
a selectable table then shares the `List` selection and keyboard behaviour, and
`withSelectable(nil)` returns it to display-only mode.

`Menu` also supports separators, checked items and submenus. A row may be a
plain string or a `MenuItem`: `withShortcut("Ctrl+S")` paints the shortcut at
the right edge, `withIcon("plus")` puts a vector icon before the label (any
name `internal.icon` knows, or text), `withDisabled(true)` disables the row,
and `withCheckable(true)`/`withChecked(true)` add the check box.
`isItemDisabled`, `isItemCheckable` and `isItemChecked` read the item's own state, so a `MenuItem` needs no parallel
`withDisabledItem`/`withCheckedItem` call; the two forms can be mixed.
`withSeparator(index, true)` (or `withSeparators([...])`) turns a row into a
non-selectable divider. `withCheckedItem(index, checked)` makes a row checkable
and paints a vector check box; activating it toggles the state and then calls
`onSelect(index)`, while `withCheckedItems([...])` marks several checked.
`withSubmenu(index, child)` attaches a child `Menu`; the parent row is a
non-selectable header drawn with a down chevron when expanded or a right
chevron when collapsed, and the child rows are indented and selectable. A
child row calls the child menu's `onSelect`, not the parent's. Clicking a
header toggles its submenu;
`withSubmenuExpanded(index, expanded)` and `withSubmenuCollapsed(index)` set the
state directly, `isSubmenuExpanded(index)` reports it and `toggleSubmenu(index)`
flips it. A collapsed submenu's rows leave the layout and the display list, so
the menu's measured height shrinks. A disabled parent hides its child rows, and
keyboard and pointer navigation skip separators and headers.

Right/Left also expand and collapse the header that owns the active row through
`expandFocused`/`collapseFocused`; when the active row is a plain item, Right
opens the first header and Left falls back to moving the selection.

`withPopup(true)` turns submenus into floating panels. The menu then keeps only
its top-level rows; `openSubmenu(index)` opens the child beside the header,
`closePopup()` closes it, and `dismissPopups()` closes it and every nested
popup. A popup menu should be attached with `Window.withOverlay(menu, x, y)`:
the overlay is painted after the content, hit-tested first, clipped to the
window and included in focus traversal. Right/Left open, enter and close the
popup; Up/Down move inside it; a click outside it, or Escape, closes it. A child
menu may itself be a popup, so nested popups work. Moving the pointer across
the top-level headers of an open popup switches the open submenu, and the
previous child's nested popups close.

Typing a prefix while the menu is focused jumps to the next visible item that
starts with it, case-insensitively, skipping separators, headers and disabled
rows. The buffer resets after 800 ms of inactivity, a repeated prefix cycles to
the next match, and a prefix that matches nothing retries with its last
character, so holding one key walks the items that share it. In popup mode the
prefix is forwarded to the open submenu when the popup holds the focus, so
typing inside a floating child searches the child's rows.

`MenuBar(labels, menus)` puts top-level menus in a horizontal bar. Attach it
with `Window.withMenuBar(bar)`: the bar takes its `height` from the top of the
window, the content is placed below it, and the open popup is painted after
both the content and the overlay. A click opens or toggles a header, hovering
another header switches the open menu, Left/Right switch menus from the
keyboard, Up/Down move inside the open menu, Enter activates the active row and
selecting any item closes the bar. Typing a prefix while the bar is focused
opens the first header that starts with it; once a menu is open the prefix
searches that menu's rows, with an 800 ms buffer and a last-character fallback
so one key cycles through matches.

The `with...` row builders (`withDisabledItem`, `withSeparator`,
`withCheckedItem`, `withSubmenu` and `withSubmenuExpanded`) address the
top-level `items` array. The interactive state (`selected`, `hoverIndex`,
`select` and `adjust`) addresses the flattened visible rows, so an expanded
inline submenu shifts the indexes of the rows after it. In popup mode the
flattened rows are the top-level rows because the child rows live in the popup.

`layout` mutates the tree and attaches the frame (`x`, `y`, `w`, `h`);
`commands` reads the frames and returns new maps, so drawing never mutates the
tree. Every `Component` carries `hover`, `pressed`, `focus` and `disabled`, which
the pointer and keyboard primitives mutate; `Button`, `Checkbox`, `Switch`,
`Radio`, `TextField`, `Input`, `Slider`, `List`, `TreeView`, `Table`, `Menu`,
`MenuBar`, `Tabs`, `Expander` and `Rating` use them for colour and focus. A
leaf widget that is not interactive overrides `hitTest` to return `nil`, which
also keeps the inherited pointer helpers inert. A button or checkbox
fill comes from `background`, `hoverBackground` or `pressedBackground` in that
precedence, and a focused widget emits a `focus` command. A disabled widget uses
`disabledBackground`/`disabledColor` instead and emits no `focus` command. A
checked checkbox paints a filled square inside the box. A wrapped `Text` caches
the lines its last measure or place produced and emits one `text` command per
line.

`focusNext(root)` and `focusPrevious(root)` cycle through the interactive
widgets in tree order; `activateFocused(root)` runs a button or menu action,
toggles a checkbox or starts a `Table`/`TreeView` editor, `submitFocused(root)`
submits a text field (or inserts a newline in an `Input` without `onSubmit`) or
commits a table/tree draft, and `insertText`, `backspaceFocused`,
`deleteFocused`, `moveCaretFocused` and `extendCaretFocused` edit the focused
field or table/tree draft. A pointer press focuses the widget under the cursor and
clears focus when it lands on a non-interactive widget; on a `TextField` or
`Input` the press places the caret, and dragging extends the selection from
that anchor.
The window loop maps
Tab (Shift+Tab goes backwards), Return, Space, Backspace, Delete and the arrow
keys to these helpers; left and right move a text field's caret or adjust a
focused slider, while up and down move a focused list's, tree's or table's
selection, a menu's highlight or an `Input` caret by one row. PageUp/PageDown
page a focused list/tree/table/menu, move an `Input` caret by one viewport, or
page the nearest enclosing
`Scroll` when the focused widget has no page action left. Home/End move a
focused `Input` caret to the current row's ends. Shift+Left/Right and
Shift+Home/End extend a field selection; Ctrl+A selects all and
Ctrl+C/Ctrl+X/Ctrl+V copy, cut and paste through the SDL clipboard.
Ctrl+Left/Right move by word and Ctrl+Shift+Left/Right extend the selection by
word; Ctrl+Backspace/Delete remove the word before or after the caret.
Ctrl+Z undoes the last text edit, while Ctrl+Shift+Z or Ctrl+Y redoes it; the
history is per field and a new edit clears the redo stack.

## Form validation

`FormField.validate()` runs the field's validator and shows or clears its error. `ui.validate(root)` walks every `FormField` in the tree, runs each validator, focuses the first field that fails and returns whether the whole form passed. A field with no validator passes unless it already shows an error, so a message the program set itself is not cleared by accident.

```oskel
let email = ui.TextField("", "Email", (value: string) => nil);
let field = ui.FormField("Email", email)
  .withRequired(true)
  .withValidator((child: any) => child.value == "" ? "Email is required." : "");
let root = ui.Window("Sign in", 360, 220, ui.Column(16, [field]));
ui.layout(root, 360, 220);
if (!ui.validate(root)) {
  print("fix the form");
}
```

## Accessibility

| API | Meaning |
| --- | --- |
| `ui.accessibility(root)` | return the semantic tree in paint order: one entry per meaningful widget with `role`, `label`, `value`, `disabled`, `focused` and window-relative bounds |
| `Component.withAccessibility(role, label)` | override the role and label the tree reports; standard widgets already get their role (`Button` a `button`, `TextField` a `textbox`, `Slider` a `slider`, `Table` a `table`, ...), and a widget with no role is decorative and stays out |

### Pointer feedback

The pointer tells the user what the thing under it does, the way `cursor` does
on the web. `ui.cursorAt(root, x, y)` answers the kind for a point, and the
native window applies it on every mouse move:

| Kind | Where |
| --- | --- |
| `pointer` | a control that can be activated: `Button`, `Link`, `Checkbox`, `Switch`, `Radio`, `Chip`, `ToggleButton`, a `Combobox`, a `Slider`, a `List` row, a `Tabs` tab |
| `text` | a text entry: `TextField`, `Input`, `SearchField`, `PasswordField`, `NumberField`, `OtpInput`, `CodeEditor`, `TagInput` |
| `not-allowed` | a disabled control, found even though a disabled widget is not hit-testable |
| `default` | everything else |

The kind comes from the widget's accessibility role, so overriding
`withAccessibility` keeps the pointer consistent; `Component.withCursor(kind)`
sets it explicitly (`move`, `grab`, `resize`...) and wins over the role. A
program that owns its event loop reads `ui.cursorAt` and maps the kind to its
own cursor.

A widget that draws rows answers for the row under the point, through
`Component.cursorAt(x, y)`, because a row is a target of its own: a `List`,
`Menu`, `Table` or `TreeView` shows the hand over a row it can activate and the
arrow over its padding and the empty space below the last row. A `List` with no
`onSelect`, a `Table` nobody made selectable and a `Menu` separator keep the
arrow, so the pointer never promises an action the widget cannot perform.

## Layout

- A column gives each child the full width and stacks it by its measured height.
- A row gives each child its measured width and the full height.
- Padding insets its child by `all` on every side.
- A `Panel` fills its frame, insets its child by `padding` and, when `width` or `height` is non-zero, reports that fixed dimension instead of the measured one.
- A `Scroll` gives its child the full width and the child's measured height,
  places it at `y - offset`, and reports its `viewport` as its own height.
  `scrollBy` clamps `offset` to `[0, contentHeight - viewport]`. The scrollbar
  overlays the right edge and does not reduce the child's width; its track is
  inset by `barMargin`, its thumb is at least `minThumbHeight` pixels tall and
  proportional to the visible fraction, and it is only drawn when the content
  overflows. `barWidth`, `barMargin`, `minThumbHeight`, `barColor`,
  `thumbColor`, `thumbHoverColor` and `thumbPressedColor` are public fields.
- `layout` measures text as `0.6 * size` per character and `1.4 * size` per
  line, so a headless layout stays deterministic. Wrapped text breaks at word
  boundaries, keeps explicit `\n` as a hard break and splits a word wider than
  the line between characters.
- `layoutWith(root, width, height, measure)` takes a renderer-supplied
  `measure(text, size)` that returns the advance width in pixels. The Skia
  window backend passes `skia_ui.measure`, which asks the same family or file
  it draws with, so layout and drawing share one metric.
- A window uses its own `width`/`height`; a window built with
  `withResponsive()` follows the viewport instead, which is how a resizable
  host window reflows. Any other root uses the viewport passed to
  `layout`/`layoutWith`.

### FlexLayout

`std.ui.layout.FlexLayout` is the general-purpose container; `Column` and `Row`
remain the short forms. Its configuration is typed by four enums declared in
the same module:

```oskel
import std.ui as ui;
import std.ui.layout as layout;

let row = layout.FlexLayout(layout.Direction.ROW, [
  ui.Text("A", 14).withFlex(1, 1, -1),
  ui.Text("B", 14).withFlex(2, 1, -1),
])
  .withGap(8)
  .withJustify(layout.Justify.SPACE_BETWEEN)
  .withAlign(layout.Align.CENTER)
  .withPadding(12);
```

- `Direction`: `ROW` or `COLUMN`.
- `Justify`: `START`, `CENTER`, `END`, `SPACE_BETWEEN`, `SPACE_AROUND` or
  `SPACE_EVENLY`; it distributes the free main-axis space.
- `Align`: `START`, `CENTER`, `END` or `STRETCH`; it places each item on the
  cross axis. `STRETCH` is the default and fills the line.
- `AlignContent`: `START`, `CENTER`, `END`, `STRETCH`, `SPACE_BETWEEN`,
  `SPACE_AROUND` or `SPACE_EVENLY`; it distributes wrapped lines on the cross
  axis.

A child's `withFlex(grow, shrink, basis)` sets its flex item properties.
`grow` shares leftover main-axis space, `shrink` removes overflow in
proportion to `shrink * basis`, and a non-negative `basis` replaces the
measured main size. `basis = -1` means automatic. When no child grows, the
leftover space goes to `justify`; when no child shrinks, the items overflow
and the container does not clip them.

`withWrap(true)` packs children into lines by their base sizes; a child larger
than the line gets its own line and is shrunk there. A row wraps against its
available width, while a column wraps against its placed height, so give a
wrapping column a fixed height. `withAlignContent`
distributes those lines, and `withPadding` insets the content on every side.
`measure` reports the intrinsic content size (for a wrapping row, the widest
line by the stacked line heights); `place` resolves the actual frame. A
`FlexLayout` paints nothing, and disabling it disables its children. It walks
like a `Column` for focus, hit testing, pointer state and scrolling.

A responsive page combines these pieces: build the root with
`Window.withResponsive()`, let the shell row give the sidebar a basis and the
content `withFlex(1, 1, -1)`, wrap card rows with `withWrap(true)`, and put the
page body in a `Scroll` built with `withAutoViewport()` and
`withFlex(1, 1, 0)`. A resize then reflows the cards and changes the visible
page height without rebuilding the tree. `examples/ledger/src/ledger/ui.oskl`
is the reference.

### GridLayout

`std.ui.layout.GridLayout` is the fixed-column grid. The column count is the
only structural parameter; children fill the columns left to right and wrap to
the next row. Cells share the inner width equally and each row is as tall as
its tallest measured child.

```oskel
let grid = layout.GridLayout(3, [
  ui.Text("A", 14),
  ui.Text("B", 14),
  ui.Text("C", 14),
  ui.Text("D", 14),
]).withGap(8).withPadding(12);
```

`withColumns(count)` changes the column count without rebuilding the tree,
`withGap(px)` sets both the column and row gap, and `withPadding(px)` insets the
grid. `measure` reports the intrinsic content size; `place` resolves the actual
cells in the frame the parent gives it. A grid paints nothing and walks like a
`Column` for focus, hit testing, pointer state and scrolling.

### StackLayout

`std.ui.layout.StackLayout` puts every child in the same box, so later children
paint over earlier ones. It is the overlay and badge container.

```oskel
let stack = layout.StackLayout([
  ui.Image("cover.png", 320, 180),
  ui.Badge("New"),
]).withAlign(layout.Align.CENTER).withPadding(8);
```

`withAlign(align)` applies to both axes: `STRETCH` (the default) fills the
inner box, while `START`, `CENTER` and `END` use the child's measured size and
position it inside the box. `withPadding(px)` insets the box. `measure` reports
the intrinsic content size; `place` fills the frame the parent gives it. Hit
testing walks the children in reverse paint order, so the topmost widget wins;
`setHover` and `setPressed` follow the same rule, and a lower child is cleared
when the pointer is over a higher one. A stack paints nothing and walks like a
`Column` for focus, pointer state and scrolling.

### CenterLayout

`std.ui.layout.CenterLayout` is the single-child centering container.

```oskel
let centered = layout.CenterLayout(ui.Button("Continue", save))
  .withAlignment(layout.Align.CENTER, layout.Align.CENTER)
  .withPadding(16);
```

`withAlignment(horizontal, vertical)` chooses `START`, `CENTER`, `END` or
`STRETCH` per axis. `STRETCH` fills that axis, while the other modes use the
child's measured size. `measure` reports the child plus the padding; `place`
uses the frame the parent gives it. A center paints nothing and walks like a
`Padding` for focus, hit testing, pointer state and scrolling.

### SplitLayout

`std.ui.layout.SplitLayout` divides a box into two panes.

```oskel
let split = layout.SplitLayout(layout.Direction.ROW, sidebar, content)
  .withRatio(28)
  .withGap(12)
  .withDivider(true)
  .withDividerColor(0xFFE5E7EB);
```

The first pane receives `ratio` percent of the space left after `gap`, and the
second pane receives the rest. `withRatio(percent)` clamps to `1..99`,
`withDirection(direction)` switches between `ROW` and `COLUMN`, `withGap(px)`
sets the separation and `withPadding(px)` insets the whole box.
`withDivider(true)` paints a one-pixel rule inside the gap and
`withDividerColor(color)` sets its colour. `measure` reports the sum of the
children on the main axis and the larger child on the cross axis; `place`
resolves the actual panes. A split paints nothing except the optional divider
and walks like a `Column` for focus, hit testing, pointer state and scrolling.

### BorderLayout

`std.ui.layout.BorderLayout` names five regions instead of relying on child
order. North and south span the full inner width, west and east take the middle
band, and the center fills what is left.

```oskel
let page = layout.BorderLayout(content)
  .withNorth(toolbar)
  .withSouth(status)
  .withWest(sidebar)
  .withEast(inspector)
  .withGap(8)
  .withPadding(12);
```

`withNorth`, `withSouth`, `withWest`, `withEast` and `withCenter` replace one
region at a time; passing `nil` removes it, and a missing region collapses so
the others take its space. Every region stretches across the other axis.
`withGap(px)` separates adjacent regions and `withPadding(px)` insets the whole
box. `measure` reports the natural size from the widest horizontal band and the
tallest vertical stack; `place` resolves the actual rectangles. It paints
nothing and walks like a `Column` for focus, hit testing, pointer state and
scrolling.

### DockLayout

`std.ui.layout.DockLayout` docks each child to an edge of the rectangle left by
the previous children. It is the ordered version of `BorderLayout`, useful for
application shells.

```oskel
let shell = layout.DockLayout()
  .add(menuBar, layout.Edge.TOP)
  .add(statusBar, layout.Edge.BOTTOM)
  .add(sidebar, layout.Edge.LEFT)
  .add(inspector, layout.Edge.RIGHT)
  .add(content, layout.Edge.FILL)
  .withGap(8);
```

`add(child, edge)` takes `layout.Edge.TOP`, `BOTTOM`, `LEFT`, `RIGHT` or
`FILL`. Insertion order is layout order: a top child consumes height across the
current width, a left child consumes width across the current height, and a
`FILL` child receives the rectangle left after the edges already added. Add the
fill child last, and add top/bottom before left/right when the side rails must
stop above the footer. `withGap(px)` separates every region and
`withPadding(px)` insets the box. It paints nothing and walks like a `Column`
for focus, hit testing, pointer state and scrolling.

### FlowLayout

`std.ui.layout.FlowLayout` places children left to right and wraps at the
available width. It has no grow or shrink: every child keeps its measured
width, which makes it the right container for chips, tags and toolbar groups.

```oskel
let tags = layout.FlowLayout([
  ui.Badge("UI"),
  ui.Badge("Compiler"),
  ui.Badge("Runtime"),
]).withGap(8).withLineGap(6)
  .withJustify(layout.Justify.START)
  .withAlign(layout.Align.CENTER);
```

`withGap(px)` separates items on a line and `withLineGap(px)` separates the
lines. `withJustify(justify)` uses the same `Justify` enum as `FlexLayout` to
distribute each line's free space, and `withAlign(align)` uses the `Align` enum
to position each item inside its line (`STRETCH` fills the line height).
`measure` reports the widest line and the stacked line heights; `place`
resolves the actual lines. It paints nothing and walks like a `Column` for
focus, hit testing, pointer state and scrolling.

### AspectRatioLayout

`std.ui.layout.AspectRatioLayout` constrains one child to a width-to-height
ratio.

```oskel
let cover = layout.AspectRatioLayout(16.0 / 9.0, image)
  .withAlignment(layout.Align.CENTER, layout.Align.CENTER)
  .withPadding(8);
```

`ratio` is `width / height`, so `2.0` is twice as wide as it is tall.
`withRatio(ratio)` replaces it and a non-positive value falls back to `1.0`.
`measure` starts from the child's measured width and derives the height;
`place` fits the ratio inside the frame the parent gives it, then
`withAlignment(horizontal, vertical)` positions the result with the same
`Align` enum as `CenterLayout`. It paints nothing and walks like a `Padding`
for focus, hit testing, pointer state and scrolling.

### Application widgets

The application layer adds a selector, a tab body, a loading indicator and the
three overlay primitives:

```oskel
let select = ui.Select(["Draft", "Published"], 0, (index) => print(index))
  .withSearchable(true);
let tags = ui.Select(["UI", "Compiler", "Runtime"], 0, nil)
  .withMultiple((indexes) => print(indexes));
let tabs = ui.TabView(["Overview", "History"],
  [ui.Text("Overview body", 14), ui.Text("History body", 14)], 0, (index) => {});
let loading = ui.Spinner();

let modal = ui.Modal("Delete item?",
  ui.Row(8, [ui.Button("Cancel", close), ui.Button("Delete", remove)]),
  320, 180, close);
let root = ui.Window("Demo", 640, 480, ui.Column(12, [select, tabs, loading]));
root.withOverlay([modal], 0, 0);
```

`Modal` fills the overlay viewport and centers its card. While it is visible,
focus traversal stays inside the modal; a scrim click closes it only when
`withDismissible(true)` and an `onClose` callback exist, and Escape calls
`dismissPopups`, which closes it through the same callback. `close()` hides it
and runs the callback, so a callback may remove the overlay or leave it in place.

`Toast` and `Tooltip` are overlay primitives. Their `show`/`hide` are driven
by the owner, and `withTimeout(ms)`/`showFor(...)` add an automatic expiry
measured from the last `show`; `ui.tickAnimations(root)` expires them, and a
timed `Toast` runs its `onClose`. `ToastStack` owns several toasts in one layer:
`push` adds one, the oldest visible is hidden once `maxVisible` is reached, and
`tickAnimations` also drops the expired ones before the next layout. Hovering a
toast pauses its countdown and leaving resumes it with the time that remained;
`withPauseOnHover(false)` keeps the countdown running. A `Tooltip` with `withAnchor(anchor, gap)`
positions itself from the anchor's current bounds on every layout, so a resize
or a scroll keeps it attached; it prefers the top side, flips below when the
top overflows and clamps to the viewport horizontally. `Window` has one overlay
slot: pass an array to `withOverlay`, use `withOverlays`, or compose the layers
in `ui.Overlay([...])` when a modal, a toast and a tooltip must share a frame;
`Overlay.add(child, x, y)` positions a layer that should not fill the box.
`Spinner` is advanced by the same `ui.tickAnimations(root)`, which the window
loop calls every frame; a headless test calls `tick()` or `tickAnimations()`
directly.

`Select` expands its option list in place, so it changes the measured height of
its parent instead of opening a floating panel. `withSearchable(true)` adds a
filter row: the window loop sends text input and Backspace to the focused
`Select`, and Return selects the highlighted match. `withSearchMode("fuzzy")`
switches the filter to ordered-character matching, so the query characters may
be separated; the default stays a case-insensitive substring. `withMultiple`
turns the list into checkboxes; row clicks toggle without closing it, and
`onSelectionChange(indexes)` receives the selected indexes.

`Combobox` is the editable form of that idea: the header is a real `TextField`,
so every text, selection, clipboard and IME path works, and the filtered list
grows below it in place. `Calendar` and `DatePicker` use `std.datetime` for the
Gregorian arithmetic and report a `Date` map; `DatePicker` is the inline
calendar form with the ISO value in a caption. `ColorPicker` and `FilePicker`
are grids over caller data, so they stay portable: a file listing comes from
`std.fs.dir` only when the application chooses to read one. `CodeEditor` adds a
line-number gutter to `Input`; it deliberately does not parse a language.

`Accordion` takes `{title, child, disabled?}` sections and reports the open
indexes through `onChange`; `withMultiple(true)` keeps several sections open,
while the arrow keys move the active header and Return/Space toggles it.
`Timeline` is display-only and takes `{title, description?, time?, status?}`
events; `status` is `done`, `active`, `error` or `pending`. `Drawer` is a side
sheet for `Window.withOverlay`: `show`/`hide` drive it, the scrim closes it when
`dismissible`, and its child receives the panel's inner box. `CommandPalette`
is a searchable overlay over `{label, hint?, disabled?}` commands: text input
filters it, the arrow keys move the highlight, Return or a row click runs
`onRun(command)`, and `withOnClose` observes Escape, a scrim click and
`close()`. All four stay on the portable surface, so the VM, AOT and WebAssembly
share the same layout and interaction.

## Display list

`commands(root)` returns an array in paint order:

| `kind` | Fields |
| --- | --- |
| `rect` | `x`, `y`, `w`, `h`, `color` |
| `line` | `x`, `y` to `w`, `h`; `color`, `size` (stroke width) |
| `text` | `text`, `x`, `y`, `size`, `color` |
| `focus` | `x`, `y`, `w`, `h`, `color`, `size` (border thickness) |
| `image` | `x`, `y`, `w`, `h`, `text` (source path) |
| `webview` | `x`, `y`, `w`, `h`, `text` (source), `size` (mode: `0` URL, `1` file, `2` inline document), `radius`; `style.scripts`, `style.sandbox`, `style.transparent`, `style.zoom`; a hole the host fills, so a renderer paints nothing over it -- the background, the frame and the placeholder are ordinary `rect`/`text` commands before it |
| `clip` | `x`, `y`, `w`, `h`; opens a rectangular clip |
| `clipEnd` | no fields; restores the previous clip |

`y` is the text baseline. The window emits its background rectangle, a button
emits its background rectangle followed by its label, a checkbox emits its box
(and a vector check when checked) followed by its label, a slider emits its
track, filled range and thumb, a list emits its background, the selected or
hovered row background and one text command per row, a text field emits its
background, text or placeholder, caret and focus ring (an `Input` emits one
text command per row), and containers emit their children. A focused button,
checkbox, slider, list, text field or input appends one
`focus` command, which the Skia backend draws as four border rectangles. A
`Scroll` wraps its child in one `clip`/`clipEnd` pair. When an axis
overflows it also emits that axis's scrollbar track and thumb as two `rect`
commands inside that pair, after the child so the bars paint on top; the
vertical bar comes before the horizontal one. A renderer must
save the clip state at `clip` and restore it at `clipEnd`; commands between
them, including nested clips, stay inside the rectangle.

`damage(previous, current, width, height)` compares two display lists and
returns the smallest `[x, y, w, h]` rectangle that changed, padded by one pixel
and clamped to the viewport. It returns `[]` when the lists paint the same
pixels. A `nil` previous list means a full frame, and a changed `clip` or
`clipEnd` also forces a full frame, because the commands after it can move or
disappear without their own bounds changing.

## Skia backend

`std/internal/skia_ui.oskl` consumes the display list, and `std.ui.window`
drives the surface, the SDL3 texture and the event loop. Public code only names
the widgets and the window entry point:

```oskel
import std.ui as ui;
import std.ui.window as ui_window;

let root = ui.Window("Demo", 320, 200,
  ui.Column(8, [ui.Text("Hello", 24)]));
ui_window.run("Demo", root, 320, 200, 0);
```

The release SDK ships the bridge. A source build produces the same file with
`cmake -P tools/prepare_ui_deps.cmake` and a normal CMake build; `bindings/skia/README.md`
describes the manual Skia-root path. The internal backend creates and closes the
`Paint`/`Font` objects it needs; the `Canvas` remains borrowed from the
`Surface`. The bridge module is checked in at `std/internal/skia.oskl`, so
`std.ui.window` type-checks in a clean checkout; only the C++ shim needs a Skia
build.

## Limits

- A `WebView` is a hole, not a painting: the display list names its box and the
  host fills it. The browser host layers one clipped `<iframe>` over the canvas,
  so the page floats above everything the display list paints -- an overlay
  cannot cover it, and a program that must cover one calls `withVisible(false)`,
  which removes the entry from `ui.webviews`. A view a `Scroll` cuts is cropped
  and not resized: the page is laid out in the widget's box, so scrolling does
  not reflow the document. The SDL3 window embeds a native view per visible
  `webview` command on every platform it ships for: WebKitGTK 4.1 on Linux,
  WebView2 on Windows and `WKWebView` on macOS. Without the toolkit -- a machine
  with no WebKitGTK, no WebView2 runtime or a macOS older than `WKWebView`, or a
  process with no window server -- the window keeps the placeholder too, and
  `std.internal.webview.available()` says why. Two things are platform specific
  and do not translate: a page with `withTransparent(true)` is transparent on
  Linux and macOS but opaque on Windows, because making a WebView2 page
  transparent needs a newer controller interface the engine does not bind; and a
  WebView2 page's storage is not confined, because that engine's user data folder
  is fixed when the process's environment is created (the sandbox table above
  names it as a gap). The widget never opens a
  page, resolves a URL or runs script itself: the host decides, which is why
  `withScripts(false)` and `withSandbox(true)` are the defaults -- a page the
  program did not write is untrusted input.
- The page and the program cannot talk to each other yet, and that is the third
  of the three things this bridge is for. The widget carries a source and a
  policy and nothing else: there is no channel, so a program cannot read a value
  out of the page or hand one in. Three pieces are missing together, and
  `docs/BACKLOG.md` §20 item 75 holds them: an API marshalled as the **value
  model** rather than as JSON text, so a page value arrives as a `map` or an
  array the program already knows how to use; a capability policy a checker can
  read, because `withScripts`/`withSandbox` are runtime fields of a command map
  today -- `oskelv --policy` can refuse an image that *reaches* the engine (its
  `needs` subject names `Webview`) but cannot say what a page may touch, so a
  host that wants that guarantee gets it from the module gate, not from the
  page's own policy; and the page's code written in Oskel, which the WASM
  backend can already emit.
- A `TextField` is single-line. When the text is wider than the field it
  scrolls horizontally so the caret stays visible, the text, selection,
  composition underline and caret are clipped to the padding box, and a click
  maps to the nearest visible character. A click places the caret and a drag
  selects; the keyboard also selects with Shift+arrows, Shift+Home/End and
  Ctrl+A. Text input arrives through SDL3's
  `SDL_EVENT_TEXT_INPUT`, so a real window accepts UTF-8. IME composition
  arrives through `SDL_EVENT_TEXT_EDITING`, is rendered inline with an
  underline and its selected range, and is committed by the final text-input
  event; the candidate window is owned by SDL and the platform IME.
- An `Input` is multi-line and soft-wraps: an explicit newline starts a row,
  and a row wider than the field wraps at its last space, or at a character
  boundary when one word is wider than the field. It scrolls vertically to
  keep the caret visible; `withRows(n)` sets the visible height and
  `withPreferredWidth(px)` its intrinsic width when a `Row` measures it.
  Up/Down preserve the caret's horizontal offset as closely as the target row
  allows, Home/End stay on the caret's visual row, and PageUp/PageDown move by
  one viewport. Return inserts a newline unless `withSubmit` installed
  `onSubmit`. Undo keeps the last 100 edits; each keystroke is one entry, so
  one Ctrl+Z removes one character, and `TextField` shares the same history.
- There is no automatic transition on every widget; `Spinner` is the
  built-in animated widget, `Toast`/`Tooltip` have expiration timers, and
  `std.ui.animation` supplies `Tween`/`Animated` for a value the owner applies
  (a progress, a slider, an overlay offset or any other field). Alignment is
  available through `CenterLayout`, `StackLayout` and `FlexLayout`'s
  cross-axis `Align`.
- `Select` starts single-choice and expands in place. `withMultiple` turns it
  into a checkbox list, and `withSearchable` adds a case-insensitive substring
  filter driven by `ui.insertText`/`ui.backspaceFocused`;
  `withSearchMode("fuzzy")` makes the query characters match in order, and
  there is no regular-expression search. `Modal`, `Toast` and `Tooltip` share
  the one `Window` overlay slot: pass an array to `withOverlay`, use
  `withOverlays`, or compose them in `Overlay`. A `Toast`/`Tooltip` timeout is
  measured with `clock()` from the last `show`; without a timeout the owner
  still calls `show` and `hide`.
- `Image` loads from a file path and scales into its box; `withPlaceholder(text,
  background, color)` paints a box and label under the bitmap so a file the
  renderer cannot decode leaves a visible placeholder; `withFit("contain")` and
  `withFit("cover")` preserve the source ratio once the renderer knows the
  decoded dimensions. `Scroll` scrolls vertically by default and horizontally
  only with `withHorizontal(true)`; both axes can overflow at once, and
  `withScrollbar(false)` hides both bars. PageUp/PageDown page the enclosing
  `Scroll` vertically when a descendant has focus, while a focused `List`,
  `TreeView`, `Table`, `Menu` or `Input` pages its own selection first.
  `Slider` is integer-only; `withVertical(true)` makes it vertical and
  `withTicks(step)` draws marks on the track. `DoubleSlider` is the
  floating-point form: it maps a fixed internal grid to `[min, max]`, snaps to
  `withStep`, and keeps the same drawing and interaction surface.
  `List` holds strings, selects one row at a time and does not scroll by itself;
  wrap it in a `Scroll`, and use a custom widget for rows with more than text.
  A row can be disabled with `withDisabledItem(index, true)` or a set with
  `withDisabledItems(indexes)`; a disabled row is skipped by clicks and
  keyboard navigation. `withRowBuilder(count, builder)` turns the list into a
  virtualized one: `count` is the number of rows and `builder(index)` returns
  one row's text, so the array is never materialized. A list inside a `Scroll`
  (directly or through a plain container such as `Column`, `Row`, `Padding`,
  `Panel`, `Card` or a layout) paints only the rows inside the scroll viewport;
  a 100 000-row list therefore costs the viewport, not the data. A `Scroll`
  nested inside another intersects the two viewports, so a list below the
  outer fold builds nothing until the outer scroll reaches it.
  `itemAt(index)` reads any row. A standalone list has no viewport information
  and keeps painting every row. `TreeView` walks its nodes to reach the visible
  range instead of building a flattened row list, so its display list and row
  allocations stay bounded by the viewport; reaching a deep row is linear in
  the rows above it, but it allocates only that row. A `Table`'s sorting and
  editing use the same source-index order for the array and virtualized forms.
  `Table` is display-only by default: `columns` are header strings, `rows` are
  arrays of strings, columns share the available width equally, and each cell
  is clipped to its column. `withColumnWeights` sets relative widths,
  `withResizable(true)` drags header dividers, `withColumnWidths` sets fixed
  widths, `withAlignments` sets `left`, `right` or `center` per column,
  `withColumnTypes` marks a column `"number"` so it sorts by value, and
  `withHeaderStyle` sets the header background, text colour and height.
  `withStickyHeader(true)` pins the header to the top of the enclosing
  `Scroll` viewport while the rows move under it, so a sort or resize control
  stays reachable after scrolling; without it the header scrolls away with the
  rows. It takes no focus until `withSelectable(onSelect)` installs a callback,
  which enables row selection. `withSortable(onSort)` makes a header click sort
  by that column, toggles the direction on a second click, and shows a vector
  chevron on the active header; `withSortColumn` and `sortBy` sort directly.
  Sorting resets the selection. `withResizable(true)` enables dragging a header
  divider, `withColumnWidths(widths)` sets explicit widths, and the last
  column absorbs the remaining space. `withEditable(onEdit)` turns the selected
  cell into a text editor; Return commits and calls `onEdit(row, column,
  value)`, and `cancelEdit()` discards the draft. Wrap it in a `Scroll` when
  the rows overflow.
  `TreeView` holds nested maps with a `label`, optional `children` and
  optional `expanded`; a branch arrow toggles expansion and clears the
  selection, a label click selects the row, and the tree pages its own selection
  before an enclosing `Scroll`.
  `withLazy(onLoad)` loads a branch on first expansion: the callback receives
  the node, mutates its `children`, and runs once per node. `withDraggable`
  moves a row onto a branch or after a leaf and reports the new parent and
  index; `withRenamable` edits the selected label in place. Wrap it in a
  `Scroll` when the rows overflow.
  `Breadcrumb` holds one string per trail item, draws a separator between them
  and selects on a click or with Left/Right/Home/End. `withOverflow(maxItems)`
  collapses a long trail to the root, an ellipsis and the last labels; the
  ellipsis opens a menu with the hidden entries. The menu flips above the trail
  when it would leave the viewport, and `closeOverflow()` closes it. It has no
  lazy trail: keep the labels short, or put it in a horizontally scrolling
  `Scroll` when the trail is wider than its container.
  `Menu` supports inline submenus, separators and checked items; a submenu can
  be expanded or collapsed in place, and a header click toggles it. Right/Left
  expand and collapse the header that owns the active row. Popup submenus use
  `withPopup(true)` plus `Window.withOverlay`; a popup opens to the right of its
  header, flips to the left when the right edge would overflow and the left
  side fits, and shifts up when the bottom edge would overflow. A popup wider
  or taller than the window is capped to the window; a capped popup scrolls its
  rows to keep the highlight visible and paints a thin scrollbar. Rows can be disabled
  individually with `withDisabledItem`/`withDisabledItems`, and a whole `Menu`
  with `withDisabled(true)`.
  `std.ui.window` uses Skia's real advance width through `layoutWith`; headless
  `layout` keeps the deterministic fixed advance.
- `std.ui` itself has no event loop; `std.ui.window` owns it. A `Button` stores
  `onClick`, `hover`, `pressed`, `focus` and `disabled`; a `Checkbox` stores
  `checked`, `onChange`, `hover`, `pressed`, `focus` and `disabled`; a `Slider`
  stores `min`, `max`, `value`, `step`, `vertical`, `tickStep`, `tickColor`,
  `onChange`, `dragging`, `hover`, `pressed`, `focus` and `disabled`; a
  `DoubleSlider` stores the same fields plus the `double` `min`/`max`/`value`/
  `step` and its inner `Slider`; a `List`
  stores `items`, `selected`,
  `onSelect`, `rowHeight`, `padding`, `hoverIndex`, `disabledItems`, `hover`,
  `pressed`, `focus` and `disabled`; `Menu` reuses those fields and treats
  `selected` as the active row, but only `activate` calls `onSelect`; it also
  stores `submenus`, `separators`, `checkedItems`, `expanded`, `popup`,
  `openIndex`, `popupFocus`, `separatorColor`, `indentWidth`, `checkWidth`,
  `arrowWidth`, `scrollOffset`, `scrollbarWidth` and `scrollbarColor`. A
  `TextField` stores `value`,
  `caret`, `anchor`, `onChange`, `onSubmit`, `hover`, `pressed`, `dragging`,
  `focus` and `disabled`; `anchor` is the fixed end of a selection, so
  `selectionStart`/`selectionEnd` are the ordered pair and the selection is
  empty when it equals `caret`. `selectionX`, `selectionW` and `selectionColor`
  are the painted range and its colour; `scrollX` is the horizontal offset that
  keeps the caret visible, and `charX` caches the measured x of every character
  boundary (before scrolling) for pointer hit testing. `composition`,
  `compositionStart`/`compositionLength` hold the IME string and the range the
  IME will replace; `compositionX`/`compositionW` are its painted position and
  width. The composition is drawn after the value prefix with an underline and
  is not committed until the final text input. An `Input` adds `rows`,
  `lineHeight`, `scrollY`, `caretY`, `lineTexts` (one entry per visual row) and
  `selectionRects` (one painted range per selected row). The window loop
  updates the state from mouse and keyboard events, runs the button handler, toggles the
  checkbox on release or Space, changes the slider on press, drag or arrow key,
  selects a list row on click, arrow or page key, highlights a menu row on
  hover, arrow or page key, runs a menu action on release or Space, and edits
  the focused field (Home/End move its caret, Shift extends, Ctrl+A/C/X/V
  select and clipboard); on an `Input`, Up/Down move by row and PageUp/PageDown
  by one viewport.
- The window loop computes one damage rectangle between frames and repaints
  only that region; a frame with no damage is not presented. An iteration with
  no queued work skips the display list entirely, and each iteration sleeps
  only the remainder of a 16 ms slot instead of a fixed delay after the work.
  A `SDL_EVENT_WINDOW_RESIZED` recreates the raster surface, texture and pixel
  buffer together and re-runs layout, so a frame never mixes sizes; a resize or
  an `SDL_EVENT_WINDOW_EXPOSED` forces the next frame to be a full repaint.
- The native backend emits x86-64, so `std.ui.window` builds and runs with the
  hosted linker on Linux, Windows and Intel macOS. The macOS arm64 runner runs
  the VM half of `cxxbind.skia`; its AOT half is skipped because Rosetta is not
  a test dependency. The VM path works wherever the installed SDK ships the
  bundled SDL3 and Skia shim.

## Tests

| CTest name | What it proves |
| --- | --- |
| `oskel.native_build_ui` | The shared `Component` base, widget tree, wrapping, focus traversal, disabled widgets, text editing, horizontal text-field scrolling, keyboard/mouse selection and IME composition, slider dragging, list selection, table layout, cell clipping and row selection, menu highlighting and activation, a capped popup that scrolls to its highlighted row, vertical and horizontal Scroll offsets, auto-viewport scrolling, scrollbar dragging and paging, wheel and keyboard scrolling, responsive windows, image commands and the decode-failure placeholder, layout, display list, hit test and checkbox toggle run on the VM and under `oskel build`. |
| `sdl.bindings` / `oskel.build_hosted_sdl` | The SDL3 bindings, including the clipboard round-trip, run headless in the VM and in the hosted AOT image. |
| `oskel.build_binary_ui` | The same fixture builds with `oskel build` and prints exactly the VM's output. |
| `native_build_ui_webview` / `oskel.build_binary_ui_webview` / `oskel.build_wasm_ui_webview` | The `WebView` widget: the `webview` command it emits (box, source, mode, `radius`, policy), the visible and content rectangles `ui.webviews` answers for it, the crop a `Scroll` produces, `withVisible(false)`, and the frame and placeholder it paints underneath. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `oskel.build_hosted_webview_window` | The page engine's toolkit half, on a real window: it opens one, anchors the engine to the native handle behind it, embeds an inline document, pumps frames, flips the sandbox policy (which must recreate the view) and takes the view down, so a wrong WebView2 vtable slot or a wrong `objc_msgSend` signature is a crash here and not in a user's program. The VM and the hosted image print the same facts, and it prints the sandbox guarantees the backend cannot enforce. A machine with no display or no toolkit prints the same "engine 0"/"video 0" the VM does -- unless `OSKEL_REQUIRE_WEBVIEW_ENGINE` is set, which is what the job that installs the toolkit sets: with it, "this machine cannot embed" is a failure instead of a skip, and the test finally proves an embedding happened. |
| `native_build_webview` / `oskel.build_binary_webview` / `oskel.build_webview_*_error` / `oskelc.oskc_webview_requirement` | The page engine's reconciliation, through a recording sink: a view appears (create, load, place, show), a frame that changes nothing costs no call, a moved window moves it, a clip crops it without resizing the page, a changed source reloads in the view it already has, a second view keeps its own handle in paint order, a view the list drops is hidden and destroyed, and a pixel ratio scales the geometry and the zoom together. The VM and the hosted image must print the same operations, and the freestanding, WebAssembly and own-linker destinations refuse the module by name with exit 65 -- from the source and from a `.oskc`. |
| `webview_shim_test` | The bridge on its own, where no toolkit exists: `available()` answers the flag, an unavailable engine says why, and every entry point takes a null view, because the loop calls it once per frame whether or not a page can be embedded. It is also the macOS and Windows evidence for their half of the feature. |
| `native_build_ui_input_wrap` / `oskel.build_binary_ui_input_wrap` / `oskel.build_wasm_ui_input_wrap` | `Input` soft-wraps a long row at its last space or at a character boundary for one long word; `lineTexts` keeps every source index, Home/End and Up/Down follow the visual rows, and a selection crossing a wrap boundary paints one rectangle per row. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_input_wheel` / `oskel.build_binary_ui_input_wheel` / `oskel.build_wasm_ui_input_wheel` | A wheel over an overflowing `Input` moves its viewport without moving the caret, clamps at both ends, survives a relayout, and lets the next edit bring the caret back; a field with no overflow passes the wheel to its enclosing `Scroll`. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_layout` / `oskel.build_binary_ui_layout` / `oskel.build_wasm_ui_layout` | `FlexLayout`, `GridLayout` and `StackLayout` measure and place rows, columns, grids, overlays, grow, shrink, basis, every `justify`, `align` and `alignContent` mode, wrapping, padding, disabled propagation, focus, hit testing, stack hit order and scrolling on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_layout_gallery` / `oskel.build_binary_ui_layout_gallery` / `oskel.build_wasm_ui_layout_gallery` | The six layout containers composed on one page: flex growth in a 1:2 ratio, grid cells sharing the inner width, `StackLayout` `END` alignment, `CenterLayout` centering, `SplitLayout` ratio and divider, `Overlay` filling its frame and placing an `add` child at a fixed offset, plus hit testing and the click path through the nested tree. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_layout_containers` / `oskel.build_binary_ui_layout_containers` / `oskel.build_wasm_ui_layout_containers` | `BorderLayout` places its five named regions and collapses a missing one, `DockLayout` consumes top, bottom, left and right before filling the rest, `FlowLayout` wraps a third 80 px item to a second line with its own line gap, and `AspectRatioLayout` fits a 2:1 child inside a 300x200 frame and centers it. The fixture also checks the click path through the border center. It runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_controls` / `oskel.build_binary_ui_controls` / `oskel.build_wasm_ui_controls` | `DoubleSlider` maps the pointer, drag and arrow keys to a snapped `double`, including vertical mode, ticks, styling and disabled state; a `Table` sorts on a header click, flips direction, reports `onSort`, resets selection, handles short rows, weighted columns, right/center alignment, a custom header style, a blank right-aligned cell, drags a header divider to resize a column and keeps the width across a relayout, edits a selected cell from the keyboard and the pointer, commits through `onEdit`, cancels a draft, and stays inert when disabled. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_tree` / `oskel.build_binary_ui_tree` / `oskel.build_wasm_ui_tree` | `TreeView` flattens nested nodes, expands and collapses branches from the arrow and the keyboard, selects labels and reports `onSelect`, resets the selection on a toggle, pages the visible rows, starts from an `expanded` node, stays inert when disabled, and paints hover, selected and disabled colours, loads a lazy branch once on expansion, drags a node after a leaf and onto a branch, and renames a label through the inline editor. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_breadcrumb` / `oskel.build_binary_ui_breadcrumb` / `oskel.build_wasm_ui_breadcrumb` | `Breadcrumb` measures the trail and its separators, selects labels from the pointer and the keyboard, skips disabled items, reports `onSelect`, clamps an out-of-range initial selection, handles an empty trail, collapses a long trail behind an ellipsis, opens and picks from its overflow menu, and stays inert when disabled. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_application` / `oskel.build_binary_ui_application` / `oskel.build_wasm_ui_application` | `Select` opens, highlights, selects and disables; its search row filters, fuzzy mode matches ordered characters and falls back to substring on an unknown mode, backspace restores and Return selects the match; its multi-select toggles rows, reports `onSelectionChange`, sets and clears the selection; `TabView` swaps its body from pointer and keyboard; `Spinner` advances through `tickAnimations`; `Modal` covers the viewport, centers its card, traps focus, closes from the button, scrim and Escape, and stays inert without a callback; an `Overlay`-composed modal still fills the viewport and traps focus; `Toast`/`Tooltip` expire through `tickAnimations` and an array overlay composes layers; `Toast` shows, closes and hides; `ToastStack` caps its visible toasts, stacks them at the chosen corner, hides the oldest, drops an expired toast and clears; `Menu` typeahead jumps by prefix, skips disabled rows, falls back to the last character and forwards to an open popup submenu; `Tooltip` shows, hides, never takes pointer events, centers above an anchor, flips below at the top edge, clamps at the right edge and starts below on request. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_animation` / `oskel.build_binary_ui_animation` / `oskel.build_wasm_ui_animation` | Easing endpoints and curves, clamped interpolation, a delayed tween, loop/alternate cycles, a zero-duration tween, the `Animated` wrapper applying a value to a `ProgressBar`, layout and pointer forwarding, disabled propagation, a `Spinner` ticking inside an idle wrapper, and an indeterminate `ProgressBar` advancing through `ui.tickAnimations`. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_browser` / `oskel.build_binary_ui_browser` / `oskel.build_wasm_ui_browser` | The browser bridge maps pointer, wheel, focus, text, buffered text, IME composition, Backspace, Tab, resize and close codes to the same widget calls on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_clipboard` / `oskel.build_binary_ui_clipboard` / `oskel.build_wasm_ui_clipboard` | Ctrl+A selects, Ctrl+C and Ctrl+X print `@@clipboard <json>` for the host, Ctrl+X clears the field and reports `onChange`, and Ctrl+V is left to the host. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_undo` / `oskel.build_binary_ui_undo` / `oskel.build_wasm_ui_undo` | Ctrl+Z undoes and Ctrl+Shift+Z/Ctrl+Y redoes through the browser bridge; `ui.undoFocused`/`ui.redoFocused` restore the value, caret and selection, a new edit clears the redo stack, the history limit drops its oldest entry, and an `Input` inherits the same history. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_word` / `oskel.build_binary_ui_word` / `oskel.build_wasm_ui_word` | Ctrl+Left/Right move by word, Ctrl+Shift+Left/Right extend the selection, and Ctrl+Backspace/Delete remove a word; double click selects a word, triple click selects the line (the logical line for a wrapped `Input`), and a fourth click starts a new single click. Underscore joins a word, punctuation is skipped, and an `Input` crosses newlines. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_navigation` / `oskel.build_binary_ui_navigation` / `oskel.build_wasm_ui_navigation` | Ctrl+Home/End reach the document ends and Ctrl+Shift+Home/End select to them; in an `Input`, Shift+Up/Down and Shift+PageUp/PageDown extend by a row or a page, and a page that cannot move returns false. Shift+click extends from the previous caret and a drag after it keeps the anchor, in both a `TextField` and an `Input`. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `oskel.build_wasm_ui_host` | The JavaScript Canvas host draws the display list, computes and clips a damage rectangle, runs the pointer path, copies and pastes through a fake clipboard, previews and commits IME text, and leaves an unchanged frame unpainted. |
| `oskel.build_wasm_ui_gallery_host` | The browser gallery's display list reaches the fake Canvas 2D host, and clicking `Open dialog` opens the themed `Modal` through `oskelEvent`. |
| `native_build_ui_extra` / `oskel.build_binary_ui_extra` / `oskel.build_wasm_ui_extra` | `CenterLayout` centers and aligns one child; `SplitLayout` divides a row or column by ratio, gap and divider; `Chip` toggles from the pointer and keyboard; `Pagination` selects, pages and clamps; `Stepper` adjusts, clamps and reports; `Alert` paints its title, message and close box and stays inert without a callback or when disabled. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `native_build_ui_batch2` / `oskel.build_binary_ui_batch2` / `oskel.build_wasm_ui_batch2` | `Calendar` selects days, pages months and reports `Date` values from the pointer, the arrows and Home/End; `DatePicker` renders its ISO caption and value; `ColorPicker` selects and adjusts swatches; `FilePicker` selects and opens entries and renders folders; `CodeEditor` keeps its gutter and inserts a tab; `Combobox` filters, highlights and commits an option. The fixture runs on the VM, under `oskel build` and on the WebAssembly module. |
| `install_stdlib` | The installed tree contains `lib/oskel/ui`, and the installed engine runs `skia_ui_test.oskl` with no `OSKEL_UI_LIBDIR`. |
| `cxxbind.skia` | Real-Skia test: the bundled bridge renders the display list to a raster surface, checks button, checkbox, slider, list, table and table-selection pixels in the VM and the hosted AOT binary, runs `skia_ui_test.oskl`, and drives `skia_window_test.oskl` through the SDL dummy driver. Registered when CMake finds Skia (the bundled target or `OSKEL_SKIA_DIR`) on Linux, Windows and macOS; the AOT half runs on x86-64 hosts, while macOS arm64 runs the VM half only. The window half also needs SDL3. |
