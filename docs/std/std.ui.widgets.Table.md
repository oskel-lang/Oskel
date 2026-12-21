# std.ui.widgets.Table

`std.ui.widgets.Table` is a class module: one file, one public class.

## Classes

### `Table`

A data table. `columns` holds the header labels and `rows` holds one array
of cell strings per row. Columns share the available width equally by
default; `withColumnWeights` sets relative widths and `withAlignments` sets
left, right or center per column. A cell is clipped to its column and is
never wrapped. `withColumnTypes` sorts a column as `"number"` instead of
text; a cell that is not a number sorts after the numeric cells in either
direction. The table is display-only until `withSelectable` installs a
callback; then a click and the keyboard select a row, and without it a click
falls through to the widget behind it. `withEditable` adds cell editing;
`withSortable` makes a header click sort the rows by that column, and the
header shows `^` or `v` for the active column. `withRowBuilder(count,
builder)` virtualizes the table: `builder(index)` returns one cell array and
only the rows inside a `Scroll` viewport are built and painted; sorting reads
each row once and keeps a source-index order, and editing reports the source
row to `onEdit` so the owner updates its backing store; the order stays until
the next sort. `withStickyHeader(true)` keeps the header at the top of that
viewport while the rows scroll under it.
Wrap it in a `Scroll` when the rows overflow.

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
- `columns: array`
- `rows: array`
- `headerHeight: int`
- `headerBackground: int`
- `headerColor: int`
- `stickyHeader: bool`
- `selectable: bool`
- `sortable: bool`
- `sortColumn: int`
- `sortAscending: bool`
- `onSort: function`
- `columnWeights: array`
- `columnWidths: array`
- `alignments: array`
- `columnTypes: array`
- `resizable: bool`
- `resizing: bool`
- `resizeColumn: int`
- `resizeStartX: int`
- `resizeStartWidth: int`
- `resizeMin: int`
- `resizeColor: int`
- `editable: bool`
- `onEdit: function`
- `selectedColumn: int`
- `editing: bool`
- `editRow: int`
- `editColumn: int`
- `editValue: string`
- `editCaret: int`
- `editBackground: int`
- `editColor: int`
- `suppressActivate: bool`

**Methods**

#### `init(columns: array, rows: array)`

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

Returns the pointer kind for `x, y`.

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

Returns the widget with `count` rows built by `builder`; resets the sort.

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

#### `withSelectable(onSelect: function)`

Registers the select callback.

#### `withSortable(onSort: function)`

Registers the sort callback.

#### `withEditable(onEdit: function)`

Registers the edit callback.

#### `beginEdit(): bool`

Starts editing the focused item; true when it started.

#### `commitEdit(): bool`

Commits the edit; true when one was active.

#### `cancelEdit(): bool`

Cancels the edit; true when one was active.

#### `insertEdit(text: string): bool`

Inserts `text` at the edit caret; true when handled.

#### `backspaceEdit(): bool`

Deletes the character before the edit caret; true when handled.

#### `deleteEdit(): bool`

Deletes the character after the edit caret; true when handled.

#### `moveEditCaret(delta: int): bool`

Moves the edit caret by `delta` characters; true when it moved.

#### `submitEdit(): bool`

Commits the edit and submits it; true when handled.

#### `withSortColumn(column: int, ascending: bool)`

Returns the table sorted by `column`.

#### `withColumnWeights(weights: array)`

Returns the table with `weights` column weights.

#### `withResizable(enabled: bool)`

Returns the widget with `resizable` set.

#### `withColumnWidths(widths: array)`

Returns the table with `widths` column widths.

#### `withAlignments(values: array)`

Returns the widget with per-child alignments.

#### `withColumnTypes(types: array)`

Returns the widget with per-column sort types; `"number"` sorts by value.

#### `withHeaderStyle(background: int, color: int, height: int)`

Returns the widget with its header colours and height set.

#### `withStickyHeader(enabled: bool)`

Returns the widget with its header pinned to the visible top.

#### `sortBy(column: int, ascending: bool): bool`

Sorts by `column` in `ascending` order; true when it changed.

#### `dragTo(x: int, y: int): bool`

Drags to `x, y`; true when the drag continued.

#### `editArea(): array`

Returns the editor's `[x, y, width, height]` text area.

