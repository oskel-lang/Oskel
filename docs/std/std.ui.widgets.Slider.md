# std.ui.widgets.Slider

`std.ui.widgets.Slider` is a class module: one file, one public class.

## Classes

### `Slider`

A horizontal integer slider. `onChange` sees the new value after a pointer
press or drag, or after an arrow key when the slider has focus. The track,
filled range and thumb are rect commands; a focused slider appends a focus
ring. The widget is display-list only, so it never calls a backend.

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
- `min: int`
- `max: int`
- `value: int`
- `onChange: function`
- `step: int`
- `preferredWidth: int`
- `preferredHeight: int`
- `trackHeight: int`
- `thumbSize: int`
- `trackColor: int`
- `fillColor: int`
- `thumbColor: int`
- `thumbHoverColor: int`
- `thumbPressedColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `dragging: bool`
- `vertical: bool`
- `tickStep: int`
- `tickColor: int`

**Methods**

#### `init(min: int, max: int, value: int, onChange: function)`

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

Places the component at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`, or an empty string to inherit one.

#### `hitTest(x: int, y: int)`

Returns the deepest interactive component at `x, y`, or `nil`.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `withStep(step: int)`

Returns the widget with its step set.

#### `withVertical(enabled: bool)`

Returns the widget vertical.

#### `withTicks(step: int)`

Returns the widget with ticks every `step`.

#### `withTickColor(color: int)`

Returns the widget with `color` tick colour.

#### `withStyle(trackColor: int, fillColor: int, thumbColor: int)`

Returns the widget with its colours set.

#### `dragTo(x: int, y: int): bool`

Drags to `x, y`; true when the drag continued.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

