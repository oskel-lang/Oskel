# std.ui.widgets.DateRangePicker

`std.ui.widgets.DateRangePicker` is a class module: one file, one public class.

## Classes

### `DateRangePicker`

Two inline calendars for a `[start, end]` range. Choosing a start after the
end moves the end with it, and the reverse for an end before the start, so
the range is never inverted. `onRange(start, end)` runs on every change.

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
- `gap: int`
- `children: array`
- `start: any`
- `end: any`
- `startPicker: any`
- `endPicker: any`
- `onRange: function`
- `syncing: bool`

**Methods**

#### `init(start: any, end: any, onRange: function)`

Creates the widget.

#### `withViewport(x: int, y: int, w: int, h: int)`

Returns the component with the rectangle a floating child must stay inside.

#### `withAccessibility(role: string, label: string)`

Returns the component with an accessibility role and label.

#### `withDisabled(enabled: bool)`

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

#### `hitTest(x: int, y: int)`

Returns the deepest interactive widget at `x, y`, or `nil`.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `range(): array`

Returns the `[min, max]` range.

#### `days(): int`

Returns the number of days in the displayed month.

#### `text(): string`

Returns the text.

#### `selectToday(): bool`

Selects today's date; true when it changed.

