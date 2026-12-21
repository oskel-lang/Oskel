# std.ui.widgets.Breadcrumb

`std.ui.widgets.Breadcrumb` is a class module: one file, one public class.

## Classes

### `Breadcrumb`

A horizontal trail of labels. `selected` is the active index; a click selects
the label under the pointer, Left/Right move the selection while focused and
Home/End jump to the first or last item. `onSelect(index)` runs on every
change. The labels and separators are text commands, so a trail works without
a backend change.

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
- `labels: array`
- `selected: int`
- `onSelect: function`
- `size: int`
- `paddingX: int`
- `paddingY: int`
- `gap: int`
- `separator: string`
- `background: int`
- `hoverBackground: int`
- `selectedBackground: int`
- `color: int`
- `selectedColor: int`
- `separatorColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `widths: array`
- `separatorWidth: int`
- `hoverIndex: int`
- `pressedIndex: int`
- `disabledItems: map`
- `maxItems: int`
- `overflowOpen: bool`
- `overflowMenu: any`
- `visibleLabels: array`
- `visibleIndexes: array`

**Methods**

#### `init(labels: array, selected: int, onSelect: function)`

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

#### `withSize(paddingX: int, paddingY: int, size: int)`

Returns the widget with its padding and font size set.

#### `withGap(gap: int)`

Returns the widget with `gap` pixels between children.

#### `withSeparator(separator: string)`

Returns the widget with `separator` between items.

#### `withSeparatorColor(color: int)`

Returns the widget with `color` separator colour.

#### `withOverflow(maxItems: int)`

Returns the widget collapsing items beyond `maxItems` into an overflow menu.

#### `withStyle(background: int, hoverBackground: int, selectedBackground: int, color: int, selectedColor: int)`

Returns the widget with its colours set.

#### `withDisabledItem(index: int, disabled: bool)`

Returns the list with item `index` disabled.

#### `withDisabledItems(indexes: array)`

Returns the list with `indexes` disabled.

#### `isItemDisabled(index: int): bool`

True when item `index` is disabled.

#### `closeOverflow(): bool`

Closes the overflow menu; true when one was open.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `select(index: int): bool`

Selects item `index`; true when it changed.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `selectFirst(): bool`

Selects the first item; true when it changed.

#### `selectLast(): bool`

Selects the last item; true when it changed.

