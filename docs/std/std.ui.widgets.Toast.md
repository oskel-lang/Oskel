# std.ui.widgets.Toast

`std.ui.widgets.Toast` is a class module: one file, one public class.

## Classes

### `Toast`

A short-lived notification banner. It reuses the `Alert` colours and close
button, adds `visible` plus `show`/`hide`, and is meant for a
`Window.withOverlay(toast, x, y)` layer. `withTimeout(ms)` starts an
automatic hide from the last `show`; the window loop calls `tick()` through
`ui.tickAnimations(root)`. Without a timeout the owner decides when it
expires.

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
- `title: string`
- `message: string`
- `onClose`
- `kind: string`
- `size: int`
- `titleSize: int`
- `padding: int`
- `gap: int`
- `closeSize: int`
- `accentWidth: int`
- `background: int`
- `borderColor: int`
- `color: int`
- `accentColor: int`
- `closeColor: int`
- `disabledColor: int`
- `hoverColor: int`
- `pressedColor: int`
- `titleWeight: int`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`
- `lines: array`
- `lineHeight: int`
- `visible: bool`
- `timeoutMs: int`
- `shownAt: double`
- `hovered: bool`
- `paused: bool`
- `pausedAt: double`

**Methods**

#### `init(message: string, kind: string, onClose: any)`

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

#### `withTitle(title: string)`

Returns the widget with `title` set.

#### `withKind(kind: string)`

Returns the widget with `kind`.

#### `withStyle(background: int, borderColor: int, color: int, accentColor: int)`

Returns the widget with its colours set.

#### `withSize(padding: int, size: int)`

Returns the widget with its padding and font size set.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `withVisible(visible: bool)`

Returns the widget shown or hidden.

#### `withTimeout(ms: int)`

Returns the widget with `timeout` set.

#### `withPaused(paused: bool)`

Returns the widget paused or resumed, preserving the remaining time.

#### `show(message: string)`

Shows the widget.

#### `showFor(message: string, ms: int)`

Shows `message` for `ms` milliseconds.

#### `hide()`

Hides the widget.

#### `tickAt(now: double): bool`

Advances the animation to `now`; true when another frame is needed.

#### `tick(): bool`

Advances the widget's animation; true when another frame is needed.

