# std.ui.widgets.CodeEditor

`std.ui.widgets.CodeEditor` is a class module: one file, one public class.

## Classes

### `CodeEditor`

A multi-line editor with a line-number gutter. It keeps every `Input`
editing, selection, clipboard and IME path; `insertTab()` inserts spaces and
the gutter follows the visible rows as the field scrolls. Syntax
highlighting is deliberately out of scope: a renderer can use the display
list and the source text for that.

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
- `value: string`
- `placeholder: string`
- `onChange: function`
- `onSubmit: function`
- `size: int`
- `padding: int`
- `background: int`
- `focusBackground: int`
- `hoverBackground: int`
- `pressedBackground: int`
- `color: int`
- `placeholderColor: int`
- `disabledBackground: int`
- `disabledColor: int`
- `focusColor: int`
- `focusWidth: int`
- `caret: int`
- `caretX: int`
- `anchor: int`
- `selectionX: int`
- `selectionW: int`
- `selectionColor: int`
- `composition: string`
- `compositionStart: int`
- `compositionLength: int`
- `compositionX: int`
- `compositionW: int`
- `scrollX: int`
- `dragging: bool`
- `charX: array`
- `history: array`
- `future: array`
- `historyLimit: int`
- `clickCount: int`
- `clickTime: double`
- `clickX: int`
- `clickY: int`
- `dragMode: int`
- `shiftSelect: bool`
- `rows: int`
- `lineHeight: int`
- `scrollY: int`
- `caretY: int`
- `lineTexts: array`
- `selectionRects: array`
- `compositionY: int`
- `preferredWidth: int`
- `measureFn: any`
- `scrollPinned: bool`
- `lastCaret: int`
- `lastValue: string`
- `gutterWidth: int`
- `gutterBackground: int`
- `gutterColor: int`
- `tabSize: int`
- `language: string`

**Methods**

#### `init(value: string, placeholder: string, onChange: function)`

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

Returns the deepest interactive component at `x, y`, or `nil`.

#### `setHover(x: int, y: int): bool`

Updates the hover state for `x, y`; true when it changed.

#### `setPressed(x: int, y: int): bool`

Updates the pressed state for `x, y`; true when it changed.

#### `clearPressed(): bool`

Clears the pressed state; true when it was set.

#### `tickTransition(): bool`

Advances the hover and press fades; true while one is in flight.

#### `withSubmit(callback: function)`

Registers the submit callback.

#### `withStyle(background: int, focusBackground: int, color: int, placeholderColor: int)`

Returns the widget with its colours set.

#### `composing(): bool`

True while IME text is being composed.

#### `displayText(): string`

Returns the text shown in the field (the placeholder when empty).

#### `activate(): bool`

Activates the widget; true when it handled the activation.

#### `dragTo(x: int, y: int): bool`

Drags to `x, y`; true when the drag continued.

#### `selectionStart(): int`

Returns the selection start index.

#### `selectionEnd(): int`

Returns the selection end index.

#### `hasSelection(): bool`

True when a selection is active.

#### `setComposition(text: string, start: int, length: int): bool`

Sets the IME composition over `length` characters at `start`.

#### `clearComposition(): bool`

Clears the IME composition; true when one was active.

#### `selectedText(): string`

Returns the selected text.

#### `canUndo(): bool`

True when an edit can be undone.

#### `canRedo(): bool`

True when an edit can be redone.

#### `undo(): bool`

Undoes the last edit; true when it undid.

#### `redo(): bool`

Redoes the last undone edit; true when it redid.

#### `insert(text: string): bool`

Inserts `text` at the caret; true when handled.

#### `backspace(): bool`

Deletes the character before the caret; true when handled.

#### `deleteForward(): bool`

Deletes the character after the caret; true when handled.

#### `selectWordAt(index: int): bool`

Selects the word at `index`; true when it changed.

#### `selectLineAt(index: int): bool`

Selects the line at `index`; true when it changed.

#### `wordLeft(): bool`

Moves the caret one word left; true when it moved.

#### `wordRight(): bool`

Moves the caret one word right; true when it moved.

#### `selectWordLeft(): bool`

Extends the selection one word left; true when it moved.

#### `selectWordRight(): bool`

Extends the selection one word right; true when it moved.

#### `deleteWordBackward(): bool`

Deletes the word before the caret; true when handled.

#### `deleteWordForward(): bool`

Deletes the word after the caret; true when handled.

#### `setCaret(index: int, extend: bool): bool`

Moves the caret to `index`, extending the selection when `extend`.

#### `caretTo(index: int): bool`

Moves the caret to `index`; true when it moved.

#### `selectTo(index: int): bool`

Extends the selection to `index`; true when it moved.

#### `moveCaret(delta: int): bool`

Moves the caret by `delta` characters; true when it moved.

#### `extendCaret(delta: int): bool`

Extends the selection by `delta` characters; true when it moved.

#### `selectAll(): bool`

Selects every item; true when it changed.

#### `copy(): string`

Returns the selected text.

#### `cut(): string`

Removes and returns the selected text.

#### `paste(text: string): bool`

Inserts `text` at the caret, replacing the selection; true when handled.

#### `home(): bool`

Moves the caret to the start of the line; true when it moved.

#### `end(): bool`

Moves the caret to the end of the line; true when it moved.

#### `selectHome(): bool`

Extends the selection to the start of the line; true when it moved.

#### `selectEnd(): bool`

Extends the selection to the end of the line; true when it moved.

#### `documentStart(): bool`

Moves the caret to the start of the document; true when it moved.

#### `documentEnd(): bool`

Moves the caret to the end of the document; true when it moved.

#### `selectDocumentStart(): bool`

Extends the selection to the start of the document; true when it moved.

#### `selectDocumentEnd(): bool`

Extends the selection to the end of the document; true when it moved.

#### `submit(): bool`

Submits the current value; true when handled.

#### `withRows(rows: int)`

Returns the widget with `rows` rows.

#### `withPreferredWidth(width: int)`

Returns the widget with its preferred width.

#### `adjust(delta: int): bool`

Adjusts the value by `delta`; true when it changed.

#### `adjustSelect(delta: int): bool`

Adjusts the selection by `delta`; true when it changed.

#### `page(delta: int): bool`

Moves the caret by `delta` pages; true when it moved.

#### `pageSelect(delta: int): bool`

Extends the selection by `delta` pages; true when it moved.

#### `scrollBy(delta: int): bool`

Scrolls vertically by `delta`; true when it moved.

#### `withGutter(width: int)`

Returns the widget with `width` gutter.

#### `withTabSize(tabSize: int)`

Returns the editor with its tab size set.

#### `withLanguage(language: string)`

Returns the editor with `language`.

#### `lineCount(): int`

Returns the number of hard lines.

#### `insertTab(): bool`

Inserts a tab character; true when handled.

