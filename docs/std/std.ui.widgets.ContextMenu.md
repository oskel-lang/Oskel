# std.ui.widgets.ContextMenu

`std.ui.widgets.ContextMenu` is a class module: one file, one public class.

## Classes

### `ContextMenu`

A menu opened at a pointer position. Place it as
`Window.withOverlay(contextMenu, 0, 0)`, call `openAt(x, y)` and the panel
clamps itself to the viewport. Selecting a row closes it; a click outside
also closes it when `dismissible` is true.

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
- `submenus: map`
- `expanded: map`
- `separators: map`
- `checkedItems: map`
- `popup: bool`
- `openIndex: int`
- `popupFocus: bool`
- `separatorColor: int`
- `indentWidth: int`
- `checkWidth: int`
- `iconWidth: int`
- `arrowWidth: int`
- `shortcutWidth: int`
- `shortcutGap: int`
- `shortcutSize: int`
- `shortcutColor: int`
- `pendingMenu: any`
- `pendingIndex: int`
- `pendingRow: int`
- `scrollOffset: int`
- `scrollbarWidth: int`
- `scrollbarColor: int`
- `typeBuffer: string`
- `typeAt: double`
- `typeaheadResetMs: int`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`
- `open: bool`
- `anchorX: int`
- `anchorY: int`
- `panelX: int`
- `panelY: int`
- `panelW: int`
- `panelH: int`
- `dismissible: bool`
- `onClose: any`
- `borderColor: int`
- `pressedOutside: bool`

**Methods**

#### `init(items: array, onSelect: function)`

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

Returns the list with `count` rows built by `builder`.

#### `itemAt(index: int): string`

Returns the text of row `index`, from the array or the builder.

#### `isItemDisabled(index: int): bool`

True when item `index` is disabled, including a `MenuItem`'s own flag.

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

#### `withMenuStyle(background: int, activeBackground: int, color: int, activeColor: int)`

Returns the menu with its colours set.

#### `withPopup(enabled: bool)`

Returns the widget with `popup` set.

#### `isPopup(): bool`

True when the widget is shown as a popup.

#### `withSubmenu(index: int, menu: Menu)`

Returns the menu with `menu` as the submenu of item `index`.

#### `hasSubmenu(index: int): bool`

True when item `index` has a submenu.

#### `submenuAt(index: int): any`

Returns the submenu of item `index`, or `nil`.

#### `popupChild(): any`

Returns the popup's child, or `nil`.

#### `withSubmenuExpanded(index: int, expanded: bool)`

Returns the menu with the submenu of item `index` expanded or collapsed.

#### `withSubmenuCollapsed(index: int)`

Returns the menu with the submenu of item `index` collapsed.

#### `isSubmenuExpanded(index: int): bool`

True when the submenu of item `index` is expanded.

#### `toggleSubmenu(index: int): bool`

Toggles the submenu of item `index`; true when it changed.

#### `openSubmenu(index: int): bool`

Expands the submenu of item `index`; true when it opened.

#### `closePopup(): bool`

Closes the popup; true when one was open.

#### `dismissPopups(): bool`

Closes any open popup; true when one was open.

#### `withSeparator(index: int, separator: bool)`

Returns the widget with `separator` between items.

#### `withSeparators(indexes: array)`

Returns the list with separators after `indexes`.

#### `isSeparator(index: int): bool`

True when item `index` is a separator.

#### `withCheckedItem(index: int, checked: bool)`

Returns the list with item `index` checked.

#### `withCheckedItems(indexes: array)`

Returns the list with `indexes` checked.

#### `isItemChecked(index: int): bool`

True when item `index` is checked.

#### `isItemCheckable(index: int): bool`

True when item `index` can be checked.

#### `typeahead(text: string): bool`

Jumps to the next item matching `text`; true when one matched.

#### `expand(): bool`

Expands the focused node; true when it was collapsed.

#### `collapse(): bool`

Collapses the focused node; true when it was expanded.

#### `withWidth(width: int)`

Returns the widget with its width set.

#### `withDismissible(dismissible: bool)`

Returns the widget dismissing on an outside click or not.

#### `withOnClose(callback: any)`

Registers the close callback.

#### `withPanelStyle(background: int, borderColor: int, shadowColor: int)`

Returns the panel with its colours set.

#### `openAt(x: int, y: int)`

Opens the popup at `x, y`.

#### `show()`

Shows the widget.

#### `hide()`

Hides the widget.

#### `close(): bool`

Closes the widget.

#### `dismiss(): bool`

Dismisses the widget.

