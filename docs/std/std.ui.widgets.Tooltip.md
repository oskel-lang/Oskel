# std.ui.widgets.Tooltip

`std.ui.widgets.Tooltip` is a class module: one file, one public class.

## Classes

### `Tooltip`

A small floating label. Build it, place it through
`Window.withOverlay(tooltip, x, y)` and toggle `show()`/`hide()` from the
owner's hover state. `withAnchor(widgetOrRect, gap)` places it above that
anchor and flips it below or clamps it to the viewport when the preferred
side does not fit; `withPlacement("bottom")` starts below instead.
`withTimeout(ms)` makes `show()` expire automatically through
`ui.tickAnimations(root)`. It never takes focus or pointer events.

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
- `message: string`
- `visible: bool`
- `timeoutMs: int`
- `shownAt: double`
- `size: int`
- `paddingX: int`
- `paddingY: int`
- `background: int`
- `color: int`
- `borderColor: int`
- `anchor: any`
- `gap: int`
- `placement: string`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`

**Methods**

#### `init(message: string)`

Creates the widget.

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

Measures the widget within `maxWidth` using `measure` for text.

#### `place(x: int, y: int, w: int, h: int, measure: function)`

Places the widget at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`, or an empty string to inherit one.

#### `hitTest(x: int, y: int)`

Returns the deepest interactive widget at `x, y`, or `nil`.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `withStyle(background: int, color: int, borderColor: int)`

Returns the widget with its colours set.

#### `withSize(size: int, paddingX: int, paddingY: int)`

Returns the widget with its padding and font size set.

#### `withVisible(visible: bool)`

Returns the widget shown or hidden.

#### `withAnchor(anchor: any, gap: int)`

Returns the widget anchored to `anchor` (a widget or `[x, y, w, h]`).

#### `withPlacement(placement: string)`

Returns the widget preferring `top` or `bottom` around its anchor.

#### `withTimeout(ms: int)`

Returns the widget with `timeout` set.

#### `show()`

Shows the widget.

#### `showFor(ms: int)`

Shows `message` for `ms` milliseconds.

#### `hide()`

Hides the widget.

#### `tickAt(now: double): bool`

Advances the animation to `now`; true when another frame is needed.

#### `tick(): bool`

Advances the widget's animation; true when another frame is needed.

