# std.ui.widgets.Dialog

`std.ui.widgets.Dialog` is a class module: one file, one public class.

## Classes

### `Dialog`

A Modal with a message body and a caller-supplied button row. Build the
buttons after the dialog exists, so a handler can close it:

let dialog = ui.Dialog("Delete?", "This cannot be undone.", 380, 210,
close);
dialog.withButtons([
ui.Button("Cancel", () => dialog.close()),
ui.Button("Delete", () => { remove(); dialog.close(); }),
]);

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
- `title: string`
- `child`
- `width: int`
- `height: int`
- `onClose: any`
- `visible: bool`
- `dismissible: bool`
- `padding: int`
- `titleHeight: int`
- `closeSize: int`
- `scrimColor: int`
- `background: int`
- `borderColor: int`
- `color: int`
- `mutedColor: int`
- `closeHoverColor: int`
- `cardX: int`
- `cardY: int`
- `cardW: int`
- `cardH: int`
- `pressedIndex: int`
- `hoverClose: bool`
- `shadowColor: int`
- `shadowBlur: int`
- `shadowDy: int`
- `titleWeight: int`
- `message: string`
- `messageText`
- `actionRow`
- `messageColor: int`
- `messageSize: int`

**Methods**

#### `init(title: string, message: string, width: int, height: int, onClose: any)`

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

#### `withSize(width: int, height: int)`

Returns the widget with its padding and font size set.

#### `withDismissible(dismissible: bool)`

Returns the widget dismissing on an outside click or not.

#### `withPadding(padding: int)`

Returns the widget with `padding` pixels of inner space.

#### `withStyle(background: int, borderColor: int, color: int, mutedColor: int)`

Returns the widget with its colours set.

#### `withScrim(color: int)`

Returns the overlay with its scrim colour.

#### `withVisible(visible: bool)`

Returns the widget shown or hidden.

#### `show()`

Shows the widget.

#### `hide()`

Hides the widget.

#### `close(): bool`

Closes the widget.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `withButtons(buttons: array)`

Returns the dialog with `buttons`.

#### `withMessageStyle(color: int, size: int)`

Returns the widget with its message colour and size set.

