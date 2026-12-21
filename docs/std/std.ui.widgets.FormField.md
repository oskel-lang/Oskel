# std.ui.widgets.FormField

`std.ui.widgets.FormField` is a class module: one file, one public class.

## Classes

### `FormField`

A labelled form row: a 12 px label above its child with a 6 px gap.
`withGap` changes the gap; `withRequired` marks the label, `withHelp` adds a
hint below the child and `withError` replaces the hint with a validation
message. It is a plain container and takes no focus.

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
- `gap: int`
- `children: array`
- `label: string`
- `content`
- `helpText: string`
- `errorText: string`
- `required: bool`
- `labelSize: int`
- `labelColor: int`
- `messageSize: int`
- `helpColor: int`
- `errorColor: int`
- `validator: function`

**Methods**

#### `init(label: string, child)`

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

#### `withGap(gap: int)`

Returns the widget with `gap` pixels between children.

#### `withLabelSize(size: int)`

Returns the field with `size` label size.

#### `withLabelColor(color: int)`

Returns the widget with `color` label colour.

#### `withRequired(required: bool)`

Returns the field marked as required; the label gains a trailing `*`.

#### `withHelp(message: string)`

Returns the field with `message` as its hint below the child.

#### `withError(message: string)`

Returns the field with `message` as its validation error.

#### `clearError()`

Returns the field with its validation error removed.

#### `hasError(): bool`

Returns whether the field currently shows a validation error.

#### `withValidator(check: function)`

Returns the field with `check` as its validator.

#### `validate(): bool`

Runs the validator; true when the field passes.

