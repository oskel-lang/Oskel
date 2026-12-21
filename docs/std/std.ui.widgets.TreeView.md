# std.ui.widgets.TreeView

`std.ui.widgets.TreeView` is a class module: one file, one public class.

## Classes

### `TreeView`

A hierarchical list. Each node is a map with a `label` string, an optional
`children` array and an optional `expanded` flag; a node with children shows
a `+`/`-` arrow that toggles its branch. A click selects a row and the arrow
keys move the selection while the tree has focus; Right expands the selected
branch and Left collapses it. `onSelect` receives the selected node map.
Selected and hovered rows paint a background rectangle, and the rows are text
commands, so a tree works inside a `Scroll` without a backend change. Inside
a `Scroll` only the rows in the visible range are built and painted, so a
large tree keeps both its display list and its row allocations bounded by
the viewport. `withDraggable` moves a node onto a branch or after a leaf;
`withRenamable` edits the selected label in place.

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
- `nodes: array`
- `selected: int`
- `onSelect: function`
- `rowHeight: int`
- `padding: int`
- `indent: int`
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
- `onLoad: function`
- `draggable: bool`
- `dragging: bool`
- `dragNode: any`
- `dragTarget: int`
- `onMove: function`
- `renamable: bool`
- `onRename: function`
- `editing: bool`
- `editNode: any`
- `editValue: string`
- `editCaret: int`
- `editBackground: int`
- `editColor: int`
- `dropBackground: int`
- `suppressActivate: bool`

**Methods**

#### `init(nodes: array, onSelect: function)`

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

#### `withIndent(indent: int)`

Returns the widget with `indent` indentation.

#### `withSize(size: int)`

Returns the widget with its padding and font size set.

#### `withPreferredWidth(width: int)`

Returns the widget with its preferred width.

#### `withLazy(onLoad: function)`

Registers the load-more callback.

#### `withDraggable(onMove: function)`

Registers the drag callback.

#### `withRenamable(onRename: function)`

Registers the rename callback.

#### `withStyle(background: int, hoverBackground: int, selectedBackground: int, color: int, selectedColor: int)`

Returns the widget with its colours set.

#### `visibleCount(): int`

Returns the number of visible items.

#### `selectedNode(): any`

Returns the selected node, or `nil`.

#### `dragTo(x: int, y: int): bool`

Drags to `x, y`; true when the drag continued.

#### `dropDrag(): bool`

Ends the drag; true when one was active.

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

#### `expand(): bool`

Expands the focused node; true when it was collapsed.

#### `collapse(): bool`

Collapses the focused node; true when it was expanded.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `beginRename(): bool`

Starts renaming the focused item; true when it started.

#### `commitRename(): bool`

Commits the rename; true when one was active.

#### `cancelRename(): bool`

Cancels the rename; true when one was active.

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

#### `editArea(): array`

Returns the editor's `[x, y, width, height]` text area.

