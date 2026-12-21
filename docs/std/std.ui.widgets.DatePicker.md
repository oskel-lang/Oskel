# std.ui.widgets.DatePicker

`std.ui.widgets.DatePicker` is a class module: one file, one public class.

## Classes

### `DatePicker`

An inline date picker: a `Calendar` whose value is a `Date`. `onChange(date)`
runs on every selection or month change; `text()` returns the ISO form and
`selectToday()` jumps to the current local day. A nil initial value means
today.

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
- `year: int`
- `month: int`
- `selected: int`
- `onChange: function`
- `cellSize: int`
- `padding: int`
- `headerHeight: int`
- `weekdayHeight: int`
- `size: int`
- `background: int`
- `borderColor: int`
- `headerColor: int`
- `color: int`
- `mutedColor: int`
- `hoverBackground: int`
- `selectedBackground: int`
- `selectedColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `cellWidth: int`
- `hoverDay: int`
- `pressedDay: int`
- `hoverNav: int`
- `pressedNav: int`
- `measureFn: any`

**Methods**

#### `init(value: any, onChange: function)`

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

#### `selectedDate(): any`

Returns the selected date, or `nil`.

#### `withSize(cellSize: int)`

Returns the widget with its padding and font size set.

#### `withStyle(background: int, borderColor: int, color: int, selectedBackground: int, selectedColor: int)`

Returns the widget with its colours set.

#### `selectDay(day: int): bool`

Selects day `day` of the month; true when it changed.

#### `select(year: int, month: int, day: int): bool`

Selects item `index`; true when it changed.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `selectFirst(): bool`

Selects the first item; true when it changed.

#### `selectLast(): bool`

Selects the last item; true when it changed.

#### `text(): string`

Returns the text.

#### `value(): any`

Returns the value.

#### `selectToday(): bool`

Selects today's date; true when it changed.

