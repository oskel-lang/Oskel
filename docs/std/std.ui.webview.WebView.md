# std.ui.webview.WebView

`std.ui.webview.WebView` is a class module: one file, one public class.

A web view is a hole in the display list. The widget carries the source, the
box and the policy, and the host embeds the engine -- an `<iframe>` in the
browser host, a native view in a window backend. It paints its background,
its frame and its optional placeholder as ordinary commands and then emits
one `webview` command, so a host with no engine still shows a labelled box
instead of an empty area.

The widget stays on the portable primitive surface: it never opens a page,
never resolves a URL and never calls a graphics API, so the VM, a compiled
image and WebAssembly agree on it by construction.

  import std.ui.webview.WebView;

  let page = WebView("https://example.com", 800, 600).withScripts(false);

## Classes

### `WebView`

**Fields**

- `x: int`
- `y: int`
- `w: int`
- `h: int`
- `id: string`
- `hover: bool`
- `pressed: bool`
- `focus: bool`
- `disabled: bool`
- `accessibilityRole: string`
- `cursorKind: string`
- `hoverT: double`
- `rowPrev: int`
- `rowTracked: int`
- `rowT: double`
- `rowAt: double`
- `pressT: double`
- `transitionMs: int`
- `opacity: double`
- `accessibilityLabel: string`
- `flexGrow: int`
- `flexShrink: int`
- `flexBasis: int`
- `viewX: int`
- `viewY: int`
- `viewW: int`
- `viewH: int`
- `radius: int`
- `zIndex: int`
- `listeners: map`
- `visibleY: int`
- `visibleH: int`
- `source: string`
- `width: int`
- `height: int`
- `mode: string`
- `scripts: bool`
- `sandbox: bool`
- `transparent: bool`
- `zoom: double`
- `background: int`
- `border: int`
- `placeholder: string`
- `placeholderColor: int`
- `placeholderTextColor: int`
- `visible: bool`

**Methods**

#### `init(source: string, width: int, height: int)`

Creates the widget for `source` in a `width` by `height` box.

#### `withViewport(x: int, y: int, w: int, h: int)`

Returns the component with the rectangle a floating child must stay inside.

#### `withCursor(kind: string)`

Returns the component with an explicit pointer cursor kind.

#### `withAccessibility(role: string, label: string)`

Returns the component with an accessibility role and label.

#### `withDisabled(enabled: bool)`

Returns the component with its `disabled` flag set from `enabled`.

#### `withOpacity(value: double)`

Returns the widget painting its subtree at `value` opacity (0..1).

#### `withFlex(grow: int, shrink: int, basis: int)`

Returns the component with its flex grow, shrink and basis factors set.

#### `withId(id: string)`

Returns the component with `id` as its stable identifier.

#### `withRadius(radius: int)`

Returns the component with `radius` pixels of corner rounding.

#### `withZIndex(index: int)`

Returns the component with its sibling paint order set.

#### `on(kind: string, handler: function)`

Returns the component with `handler` added for `kind`.

#### `off(kind: string, handler: function)`

Returns the component with `handler` removed from `kind`.

#### `emit(event: any): bool`

Runs this component's handlers for `event`; true when one ran.

#### `withVisibleRange(y: int, h: int)`

Returns the component with the visible range of its clipping ancestor.

#### `contains(x: int, y: int): bool`

True when `x, y` lies inside the component's frame.

#### `measure(maxWidth: int, measure: function): array`

Measures the widget within `maxWidth`; its declared box is its size.

#### `place(x: int, y: int, w: int, h: int, measure: function)`

Places the widget at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`, or an empty string to inherit one.

#### `hitTest(x: int, y: int)`

Returns the widget under `x, y`, or `nil` while it is hidden.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Returns false: a web view takes no press of its own.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `withMode(mode: string)`

Returns the widget with its source mode pinned.

#### `withScripts(enabled: bool)`

Returns the widget with script permission set from `enabled`.

#### `withSandbox(enabled: bool)`

Returns the widget with the page sandbox set from `enabled`.

A confined page runs script only when `withScripts(true)` also allows it,
cannot reach the host's developer tools, cannot open a script dialog, cannot
read a local file outside the directory of a `file` source, and writes
nothing that outlives the engine. The policy belongs to the view rather than
to the live page, so changing it replaces the native view instead of
reconfiguring a running document; a backend that cannot enforce one of the
guarantees reports it through `std.internal.webview.sandboxGaps()` instead
of claiming it.

#### `withTransparent(enabled: bool)`

Returns the widget with a transparent page background from `enabled`.

#### `withZoom(value: double)`

Returns the widget with page zoom `value` (1.0 is the document's scale).

#### `withBackground(color: int)`

Returns the widget with `color` painted under the page.

#### `withBorder(color: int)`

Returns the widget with a `color` frame; zero draws none.

#### `withPlaceholder(text: string, background: int, color: int)`

Returns the widget with its placeholder text and colours.

#### `withVisible(shown: bool)`

Returns the widget shown or hidden from `shown`.

#### `navigate(source: string)`

Returns the widget pointing at `source`.

