# std.ui.widgets.Scroll

`std.ui.widgets.Scroll` is a class module: one file, one public class.

## Classes

### `Scroll`

A fixed-size viewport over one child. `viewport` is the visible height;
the child keeps its measured size and is translated by `offset` (and
`offsetX` when horizontal scrolling is enabled). Drawing is clipped to the
viewport, and both offsets clamp to the content. When an axis overflows, a
scrollbar is drawn over its edge; `withScrollbar(false)` hides both.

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
- `viewport: int`
- `autoViewport: bool`
- `step: int`
- `offset: int`
- `offsetX: int`
- `contentHeight: int`
- `contentWidth: int`
- `horizontal: bool`
- `scrollbar: bool`
- `barWidth: int`
- `barMargin: int`
- `minThumbHeight: int`
- `minThumbWidth: int`
- `barColor: int`
- `thumbColor: int`
- `thumbHoverColor: int`
- `thumbPressedColor: int`
- `dragging: bool`
- `draggingX: bool`
- `dragOffset: int`
- `dragOffsetX: int`
- `hoverX: bool`
- `pressedX: bool`
- `child`

**Methods**

#### `init(viewport: int, child)`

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

#### `withStep(step: int)`

Returns the widget with its step set.

#### `withAutoViewport()`

Returns the widget with the window as its viewport.

#### `withScrollbar(enabled: bool)`

Returns the widget with a scrollbar on or off.

#### `withHorizontal(enabled: bool)`

Returns the widget horizontal.

#### `maxOffset(): int`

Returns the maximum vertical scroll offset.

#### `maxOffsetX(): int`

Returns the maximum horizontal scroll offset.

#### `hasScrollbar(): bool`

True when the widget shows a vertical scrollbar.

#### `hasScrollbarX(): bool`

True when the widget shows a horizontal scrollbar.

#### `scrollBy(delta: int): bool`

Scrolls vertically by `delta`; true when it moved.

#### `scrollByX(delta: int): bool`

Scrolls horizontally by `delta`; true when it moved.

#### `scrollTo(value: int): bool`

Scrolls vertically to `value`; true when it moved.

#### `scrollToX(value: int): bool`

Scrolls horizontally to `value`; true when it moved.

#### `page(delta: int): bool`

Moves the caret by `delta` pages; true when it moved.

#### `trackRect(): array`

Returns the track rectangle.

#### `thumbRect(): array`

Returns the thumb rectangle.

#### `hTrackRect(): array`

Returns the horizontal track rectangle.

#### `hThumbRect(): array`

Returns the horizontal thumb rectangle.

#### `dragTo(x: int, y: int): bool`

Drags to `x, y`; true when the drag continued.

#### `activate(): bool`

Activates the widget; true when it handled the activation.

