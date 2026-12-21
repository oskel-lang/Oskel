# std.ui.widgets.ToastStack

`std.ui.widgets.ToastStack` is a class module: one file, one public class.

## Classes

### `ToastStack`

A stack of notifications in one overlay layer. `push` adds a `Toast`, the
oldest visible one is hidden once `maxVisible` is reached, and expired or
closed toasts are dropped on the next tick or layout. Place it as
`Window.withOverlay(stack, 0, 0)`; the four corners and the top/bottom
centre are supported.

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
- `children: array`
- `padding: int`
- `positions: array`
- `maxVisible: int`
- `gap: int`
- `margin: int`
- `width: int`
- `placement: string`
- `pauseOnHover: bool`

**Methods**

#### `init(visible: int)`

Creates a stack that shows at most `visible` toasts.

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

#### `place(x: int, y: int, w: int, h: int, measure: function)`

Places the widget at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`, or an empty string to inherit one.

#### `hitTest(x: int, y: int)`

Returns the stack when `x, y` is inside a visible toast.

#### `setHover(x: int, y: int): bool`

Updates the hovered toast for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `withPadding(padding: int)`

Returns the widget with `padding` pixels of inner space.

#### `add(child, x: int, y: int)`

Adds `child` at `x, y`.

#### `withMaxVisible(visible: int)`

Returns the stack with at most `visible` toasts.

#### `withGap(gap: int)`

Returns the stack with `gap` pixels between toasts.

#### `withMargin(margin: int)`

Returns the stack with `margin` pixels from the viewport edges.

#### `withWidth(width: int)`

Returns the stack with a fixed toast width.

#### `withPlacement(placement: string)`

Returns the stack placed in a corner or a centre.

#### `withPauseOnHover(enabled: bool)`

Returns the stack pausing countdowns while a toast is hovered.

#### `push(message: string, kind: string, timeout: int): any`

Adds `message` and returns the new toast.

#### `clear()`

Hides and removes every toast.

#### `count(): int`

Returns how many toasts are visible.

#### `tick(): bool`

Advances every toast; true when a frame is still needed.

