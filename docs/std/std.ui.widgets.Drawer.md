# std.ui.widgets.Drawer

`std.ui.widgets.Drawer` is a class module: one file, one public class.

## Classes

### `Drawer`

A side sheet over the viewport. Place it in `Window.withOverlay(drawer, 0,
0)`; `show()` and `hide()` drive it, and a scrim click or `dismiss()` closes
it when `dismissible` is true. The child fills the panel below the padding.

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
- `child`
- `side: string`
- `width: int`
- `open: bool`
- `onClose: any`
- `dismissible: bool`
- `padding: int`
- `scrimColor: int`
- `background: int`
- `borderColor: int`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`
- `panelX: int`
- `panelY: int`
- `panelW: int`
- `panelH: int`
- `pressedScrim: bool`

**Methods**

#### `init(child: any, side: string, width: int, onClose: any)`

Creates the widget.

#### `withViewport(x: int, y: int, w: int, h: int)`

Returns the component with the rectangle a floating child must stay inside.

#### `withCursor(kind: string)`

Returns the component with an explicit pointer cursor kind.

#### `withAccessibility(role: string, label: string)`

Returns the component with an accessibility role and label.

#### `withDisabled(enabled: bool)`

Returns the widget with its `disabled` flag set from `enabled`.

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

#### `withSide(side: string)`

Returns the widget on `side`.

#### `withWidth(width: int)`

Returns the widget with its width set.

#### `withPadding(padding: int)`

Returns the widget with `padding` pixels of inner space.

#### `withDismissible(dismissible: bool)`

Returns the widget dismissing on an outside click or not.

#### `withScrim(color: int)`

Returns the overlay with its scrim colour.

#### `withStyle(background: int, borderColor: int, shadowColor: int)`

Returns the widget with its colours set.

#### `show()`

Shows the widget.

#### `hide()`

Hides the widget.

#### `close()`

Closes the widget.

#### `dismiss(): bool`

Dismisses the widget.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

