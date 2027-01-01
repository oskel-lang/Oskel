# std.ui.widgets.Select

`std.ui.widgets.Select` is a class module: one file, one public class.

## Classes

### `Select`

A compact selector. The header shows the selected option and a click, Space
or Return opens the option list in place; a click on an option selects it
and closes the list. Left/Right (or Up/Down) move the selection while
collapsed; while expanded they move the highlighted option.

`withMultiple` turns it into a checkbox list: a row click toggles that row
and keeps the list open, and `onSelectionChange(indexes)` receives the
selected option indexes. `withSearchable` adds a filter row to the expanded
list; `insertText`/`search` feed it from the window loop, and Return selects
the highlighted match. `withSearchMode("fuzzy")` matches the query's
characters in order instead of requiring a contiguous substring.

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
- `options: array`
- `selected: int`
- `onChange: function`
- `multiple: bool`
- `selectedItems: array`
- `onSelectionChange: function`
- `searchable: bool`
- `searchMode: string`
- `query: string`
- `filtered: array`
- `expanded: bool`
- `size: int`
- `paddingX: int`
- `paddingY: int`
- `rowHeight: int`
- `searchHeight: int`
- `gap: int`
- `background: int`
- `borderColor: int`
- `hoverBackground: int`
- `activeBackground: int`
- `color: int`
- `activeColor: int`
- `arrowColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `hoverIndex: int`
- `pressedIndex: int`
- `widths: array`

**Methods**

#### `init(options: array, selected: int, onChange: function)`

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

#### `label(): string`

Returns the label.

#### `selectedCount(): int`

Returns the number of selected items.

#### `selectedLabels(): string`

Returns the labels of the selected items.

#### `isSelected(index: int): bool`

True when item `index` is selected.

#### `withOptions(options: array)`

Returns the widget with `options`.

#### `withMultiple(onSelectionChange: function)`

Returns the widget accepting multiple selections.

#### `withSearchable(enabled: bool)`

Returns the widget with search on or off.

#### `withSearchMode(mode: string)`

Returns the widget with `mode` search; `"fuzzy"` matches the query's
characters in order, and any other value keeps the substring filter.

#### `withStyle(background: int, borderColor: int, hoverBackground: int, activeBackground: int, color: int, activeColor: int)`

Returns the widget with its colours set.

#### `withSize(paddingX: int, paddingY: int, size: int, rowHeight: int)`

Returns the widget with its padding and font size set.

#### `search(text: string): bool`

Filters the items by `text`; true when the filter changed.

#### `searchBackspace(): bool`

Removes the last search character; true when handled.

#### `clearSearch(): bool`

Clears the search text; true when it changed.

#### `collapse(): bool`

Collapses the focused node; true when it was expanded.

#### `headerHeight(): int`

Returns the header height.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `submit(): bool`

Submits the current value; true when handled.

#### `select(index: int): bool`

Selects item `index`; true when it changed.

#### `toggle(index: int): bool`

Toggles item `index`; true when it changed.

#### `setSelection(indexes: array): bool`

Selects `indexes`.

#### `clearSelection(): bool`

Clears the selection; true when it changed.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `selectFirst(): bool`

Selects the first item; true when it changed.

#### `selectLast(): bool`

Selects the last item; true when it changed.

