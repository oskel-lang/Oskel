# std.ui.widgets.Popover

`std.ui.widgets.Popover` is a class module: one file, one public class.

## Classes

### `Popover`

A floating surface anchored to a widget or rectangle. Place it as
`Window.withOverlay(popover, 0, 0)`; `show()` opens it, and a click outside
closes it when `dismissOnOutside` is true. The preferred placement is
`"bottom-start"`, `"bottom-end"`, `"top-start"` or `"top-end"`; the widget
flips to the other side and clamps to the viewport when the preferred side
does not fit.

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
- `content`
- `anchor`
- `open: bool`
- `placement: string`
- `gap: int`
- `offsetX: int`
- `offsetY: int`
- `padding: int`
- `dismissOnOutside: bool`
- `onClose: any`
- `background: int`
- `borderColor: int`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`
- `panelX: int`
- `panelY: int`
- `panelW: int`
- `panelH: int`
- `pressedOutside: bool`

**Methods**

#### `init(content: any, anchor: any)`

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

#### `withPlacement(placement: string)`

Returns the widget placed on `placement`.

#### `withGap(gap: int)`

Returns the widget with `gap` pixels between children.

#### `withOffset(x: int, y: int)`

Returns the widget offset by `x, y`.

#### `withPadding(padding: int)`

Returns the widget with `padding` pixels of inner space.

#### `withDismissOnOutside(dismissible: bool)`

Returns the widget dismissing on an outside click or not.

#### `withOnClose(callback: any)`

Registers the close callback.

#### `withStyle(background: int, borderColor: int, shadowColor: int)`

Returns the widget with its colours set.

#### `show()`

Shows the widget.

#### `hide()`

Hides the widget.

#### `toggle()`

Toggles item `index`; true when it changed.

#### `close(): bool`

Closes the widget.

#### `dismiss(): bool`

Dismisses the widget.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

