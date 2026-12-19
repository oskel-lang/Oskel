# std.ui.widgets.MenuItem

`std.ui.widgets.MenuItem` is a class module: one file, one public class.

## Classes

### `MenuItem`

One row of a `Menu`: a label plus an optional shortcut, icon and check or
disabled state. A plain string still works; mixing strings and `MenuItem`
values in the same menu is supported.

**Fields**

- `label: string`
- `shortcut: string`
- `icon: string`
- `disabled: bool`
- `checkable: bool`
- `checked: bool`

**Methods**

#### `init(label: string)`

Creates an item with `label`.

#### `withShortcut(shortcut: string)`

Returns the item with `shortcut` shown at the right edge.

#### `withIcon(icon: string)`

Returns the item with a vector `icon` name (or text glyph) before the label.

#### `withDisabled(disabled: bool)`

Returns the item with its `disabled` flag set.

#### `withCheckable(checkable: bool)`

Returns the item with a check box shown before the label.

#### `withChecked(checked: bool)`

Returns the item checked; checking an item makes it checkable.

