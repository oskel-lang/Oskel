# std.ui.widgets.Sparkline

`std.ui.widgets.Sparkline` is a class module: one file, one public class.

## Classes

### `Sparkline`

A small trend chart. `values` holds one number per sample; the widget scales
them into its box and draws either a continuous line (the default) or a row
of bars. It is display-only and takes no focus. `withRange` pins the vertical
scale, `withStyle` sets the line and background colours, and `withPadding`
insets the plot.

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
- `values: array`
- `width: int`
- `height: int`
- `color: int`
- `background: int`
- `lastColor: int`
- `gap: int`
- `padding: int`
- `lineWidth: int`
- `bars: bool`
- `showLast: bool`
- `hasRange: bool`
- `minValue: double`
- `maxValue: double`

**Methods**

#### `init(values: array, width: int, height: int)`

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

#### `withSize(width: int, height: int)`

Returns the widget with its padding and font size set.

#### `withStyle(color: int, background: int)`

Returns the widget with its colours set.

#### `withRange(minValue: double, maxValue: double)`

Returns the widget with its `[min, max]` range set.

#### `withBars(enabled: bool)`

Returns the widget with scrollbars on or off.

#### `withGap(gap: int)`

Returns the widget with `gap` pixels between children.

#### `withPadding(padding: int)`

Returns the widget with `padding` pixels of inner space.

#### `withLineWidth(width: int)`

Returns the widget with `width` line width.

#### `withLastPoint(enabled: bool)`

Returns the widget with `last point` set.

