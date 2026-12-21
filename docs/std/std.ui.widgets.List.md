# std.ui.widgets.List

`std.ui.widgets.List` is a class module: one file, one public class.

## Classes

### `List`

A vertical list of strings. A click selects a row, and the arrow keys move
the selection while the list has focus; `onSelect` sees the new index.
Selected and hovered rows paint a background rectangle, and the rows are text
commands, so a list works inside a `Scroll` without a backend change.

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
- `items: array`
- `selected: int`
- `onSelect: function`
- `rowHeight: int`
- `padding: int`
- `size: int`
- `preferredWidth: int`
- `background: int`
- `hoverBackground: int`
- `selectedBackground: int`
- `color: int`
- `selectedColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `hoverIndex: int`
- `disabledItems: map`
- `rowCount: int`
- `rowBuilder: any`

**Methods**

#### `init(items: array, selected: int, onSelect: function)`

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

Places the component at `x, y` with size `w, h`.

#### `collect(out: array)`

Appends the widget's display-list commands to `out`.

#### `cursorAt(x: int, y: int): string`

Returns the pointer kind for `x, y`.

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

#### `withRowHeight(rowHeight: int)`

Returns the widget with `rowHeight`.

#### `withSize(size: int)`

Returns the widget with its padding and font size set.

#### `withStyle(background: int, hoverBackground: int, selectedBackground: int, color: int, selectedColor: int)`

Returns the widget with its colours set.

#### `withDisabledItem(index: int, disabled: bool)`

Returns the list with item `index` disabled.

#### `withDisabledItems(indexes: array)`

Returns the list with `indexes` disabled.

#### `withRowBuilder(count: int, builder: function)`

Returns the list with `count` rows built by `builder`.

#### `itemAt(index: int): string`

Returns the text of row `index`, from the array or the builder.

#### `isItemDisabled(index: int): bool`

True when item `index` is disabled.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `selectFirst(): bool`

Selects the first item; true when it changed.

#### `selectLast(): bool`

Selects the last item; true when it changed.

#### `page(delta: int): bool`

Moves the caret by `delta` pages; true when it moved.

#### `select(index: int): bool`

Selects item `index`; true when it changed.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

