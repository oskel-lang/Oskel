# std.ui

Standard library: declarative widgets and a headless layout.

Imported as `import std.ui as ui;` (qualified: `ui.Column`), as
`import std.ui.*;`, or with a selective import. The widget classes live in
their own class modules under `std/ui/widgets/`, and the primitives and
tree traversal they share in `std/ui/widgets/internal.oskl`; the layout
containers live in `std/ui/layout.oskl`; this file is the facade.
It re-exports the constructors and keeps the layout, display-list, focus
and pointer entry points.

To extend the base class, import `std.ui.widgets.Component` directly; a class
re-exported through this facade is a value, not a parser-visible class.

The module is pure Oskel over the portable primitive surface (classes,
arrays, maps, indexing, `len`, `int`, `for ... in`, closures and the
operators), so a widget tree behaves identically on the development VM and
under `oskel build`. It produces a display list; a backend (Skia, SDL, a
test) consumes the list. The module never calls a window or graphics API
itself.

`std/ui/reactive.oskl` is the signal graph: `signal` holds mutable state,
`computed` derives a lazily memoized value and `effect` runs a side effect
when anything it read changes. `bind` updates a widget in place and marks
the tree dirty; `flush` runs the queued effects once per frame, and the
window loop calls it. The graph is plain Oskel too, so it behaves
identically on the VM, under `oskel build` and on WebAssembly.

The display list carries `rect`, `text`, `line`, `focus`, `image`, `webview`,
`clip` and `clipEnd` commands. Every command carries a `radius` (zero for a
plain rectangle, with `style.corners` naming which corners it rounds) and an
optional `style` map for what a flat rectangle cannot express: a text
`weight`/`align`/`letterSpacing`, a `gradientTo`/`gradientDir` fill and a
`shadowColor`/`shadowBlur`/`shadowDy` elevation. `docs/ui.md` lists the keys
and the widgets that set them. A `webview` command is a hole the host fills
with an embedded page (`std.ui.webview.WebView`); `ui.webviews` answers the
visible rectangle of each one. `clip` opens a rectangular clip that stays
active until the matching `clipEnd`; a renderer must restore the previous
clip there. `Window.withOverlay` adds one overlay layer that is painted after
the content and hit-tested first, which is how a popup escapes the content
tree.

  import std.ui as ui;

  let root = ui.Window("Demo", 320, 200,
    ui.Column(8, [
      ui.Text("Hello", 24),
      ui.Button("OK", () => print("clicked")),
      ui.Checkbox("Accept", false, (checked) => print(checked)),
    ]));
  ui.layout(root, 320, 200);
  for cmd in ui.commands(root) {
    // cmd.kind names the shape; a backend draws it.
  }

Layout is deliberately small: a column stacks its children, a row places
them side by side, `FlexLayout`/`GridLayout`/`StackLayout` cover flex, grid
and overlay composition, `CenterLayout` centers one child, `SplitLayout`
divides a box into two panes, `BorderLayout` names five regions,
`DockLayout` docks children to the edges, `FlowLayout` wraps a line and
`AspectRatioLayout` locks one child to a ratio; padding insets one child,
and a panel paints a surface around one child. `layout` measures text with a
fixed 0.6 advance per character and a 1.4 line height, which keeps a
headless layout deterministic and is what the display-list screenshot
renderer uses. A renderer that owns a real font passes its own measurer to
`layoutWith` -- `std.ui.window` does, so a real window measures with the
glyphs it draws and `Text`'s `withWrap`, `withLineHeight`, `withAlign`,
`withWeight` and `withLetterSpacing` reach the layout. The tree itself never
calls a graphics API.

## Functions

### `invalidate(): void`

Marks the widget tree as changed, so the next `flush` re-lays it out. A raw
`effect` that mutates a widget calls it; `bind` calls it for you.

### `bind(source: any, apply: function): any`

Runs `apply` whenever `source` or anything else `apply` reads changes. The
first run is immediate. The window loop calls `flush` once per frame and
lays the tree out again when a bound value changed.

  let label = ui.Text("0", 24);
  ui.bind(count, (value: any) => { label.content = str(value); });

### `flush(): bool`

Runs the queued effects and answers whether a bound widget changed, so the
caller can lay the tree out again. The window loop calls it once per frame;
a headless caller calls it before `layout`.

### `imageRect(x: int, y: int, w: int, h: int, naturalWidth: int, naturalHeight: int, fit: string): array`

Fits an image of `naturalWidth` x `naturalHeight` into `x, y, w, h` (`contain` or `cover`) and returns the drawn rectangle.

### `ConfirmDialog(title: string, message: string, confirmLabel: string, onConfirm: function, onClose: any): any`

Builds a dialog with `title`, `message` and a confirm button.

### `applyTheme(root: any, theme: any): void`

Applies `theme` to every widget under `root`.

### `layout(root: any, width: int, height: int): void`

Lays `root` out for a `width` x `height` surface.

### `layoutWith(root: any, width: int, height: int, measure: function): void`

Lays `root` out, measuring text with `measure`.

### `commands(root: any): array`

Returns the display list for the laid-out tree.

### `commandsReused(root: any): array`

Returns the display list, reusing the buffer from two frames ago.

### `webviews(commands: array, width: int, height: int): array`

Returns the visible rectangle and the content box of every web view.

### `describe(root: any): map`

Returns the laid-out tree as nested maps of kind, frame and children.

### `damage(previous: any, current: array, width: int, height: int): array`

Returns the display-list commands that changed between two frames.

### `hitTest(root: any, x: int, y: int): any`

Returns the deepest interactive widget at `x, y`, or `nil`.

### `cursorAt(root: any, x: int, y: int): string`

Returns the pointer cursor kind at `x, y`.

### `findById(root: any, id: string): any`

Returns the widget named `id`, or `nil`.

### `find(root: any, predicate: function): array`

Returns every widget for which `predicate(widget)` is true.

### `findAll(root: any, kind: string): array`

Returns every widget whose `type()` is `kind`.

### `scrollIntoView(root: any, target: any): bool`

Scrolls `target` into view; true when an offset changed.

### `validate(root: any): bool`

Validates every `FormField`; true when all pass.

### `focusNext(root: any): any`

Moves the focus to the next focusable widget and returns it.

### `focusPrevious(root: any): any`

Moves the focus to the previous focusable widget and returns it.

### `clearFocus(root: any): bool`

Clears the focus; true when something had it.

### `activateFocused(root: any): bool`

Activates the focused widget (a button press); true when handled.

### `submitFocused(root: any): bool`

Submits the focused field; true when handled.

### `insertText(root: any, text: string): bool`

Inserts `text` at the focused field's caret; true when handled.

### `composeFocused(root: any, text: string, start: int, length: int): bool`

Replaces `length` characters at `start` with `text` (IME composition).

### `cancelCompositionFocused(root: any): bool`

Cancels the focused field's IME composition.

### `composing(root: any): bool`

True while the focused field composes IME text.

### `textInputArea(root: any): array`

Returns the focused field's caret rectangle.

### `backspaceFocused(root: any): bool`

Deletes the character before the caret; true when handled.

### `deleteFocused(root: any): bool`

Deletes the character after the caret; true when handled.

### `moveCaretFocused(root: any, delta: int): bool`

Moves the caret by `delta` characters.

### `homeFocused(root: any): bool`

Moves the caret to the start of the line.

### `endFocused(root: any): bool`

Moves the caret to the end of the line.

### `documentHomeFocused(root: any): bool`

Moves the caret to the start of the document.

### `documentEndFocused(root: any): bool`

Moves the caret to the end of the document.

### `selectDocumentHomeFocused(root: any): bool`

Extends the selection to the start of the document.

### `selectDocumentEndFocused(root: any): bool`

Extends the selection to the end of the document.

### `selectAllFocused(root: any): bool`

Selects the whole field.

### `extendCaretFocused(root: any, delta: int): bool`

Extends the selection by `delta` characters.

### `wordLeftFocused(root: any): bool`

Moves the caret one word left.

### `wordRightFocused(root: any): bool`

Moves the caret one word right.

### `selectWordLeftFocused(root: any): bool`

Extends the selection one word left.

### `selectWordRightFocused(root: any): bool`

Extends the selection one word right.

### `deleteWordBackwardFocused(root: any): bool`

Deletes the word before the caret.

### `deleteWordForwardFocused(root: any): bool`

Deletes the word after the caret.

### `selectHomeFocused(root: any): bool`

Extends the selection to the start of the line.

### `selectEndFocused(root: any): bool`

Extends the selection to the end of the line.

### `copyFocused(root: any): string`

Returns the selected text, empty when nothing is selected.

### `cutFocused(root: any): string`

Removes and returns the selected text.

### `pasteFocused(root: any, text: string): bool`

Inserts `text` at the caret, replacing the selection.

### `undoFocused(root: any): bool`

Undoes the focused field's last edit.

### `redoFocused(root: any): bool`

Redoes the focused field's last edit.

### `pageFocused(root: any, delta: int): bool`

Moves the caret by `delta` pages.

### `selectPageFocused(root: any, delta: int): bool`

Extends the selection by `delta` pages.

### `selectAdjustFocused(root: any, delta: int): bool`

Extends the selection by `delta` characters.

### `adjustFocused(root: any, delta: int): bool`

Adjusts the focused value widget by `delta`.

### `expandFocused(root: any): bool`

Expands the focused tree node.

### `collapseFocused(root: any): bool`

Collapses the focused tree node.

### `scrollAt(root: any, x: int, y: int): any`

Returns the scrollable ancestor of the widget at `x, y`.

### `wheel(root: any, x: int, y: int, delta: int): bool`

Scrolls vertically at `x, y` by `delta`; true when handled.

### `wheelX(root: any, x: int, y: int, delta: int): bool`

Scrolls horizontally at `x, y` by `delta`; true when handled.

### `dispatch(root: any, kind: string, x: int, y: int): bool`

Dispatches `kind` at `x, y`; true when a handler ran.

### `keyDown(root: any, key: string, ctrl: bool, shift: bool, alt: bool): bool`

Routes a key event; true when a handler suppressed the default action.

### `pointerMove(root: any, x: int, y: int): bool`

Moves the pointer to `x, y`.

### `pointerDrag(root: any, x: int, y: int): bool`

Moves the pointer with the button held.

### `pointerDown(root: any, x: int, y: int): bool`

Presses the pointer at `x, y`; true when handled.

### `pointerDownWithShift(root: any, x: int, y: int, shift: bool): bool`

Presses the pointer, extending a selection when `shift`.

### `pointerCancel(root: any): bool`

Cancels the pointer interaction.

### `dismissPopups(root: any): bool`

Closes any open popup; true when one was open.

### `pointerUp(root: any, x: int, y: int): bool`

Releases the pointer at `x, y`; true when handled.

### `click(root: any, x: int, y: int): bool`

Clicks at `x, y` (press and release); true when handled.

### `tickAnimations(node: any): bool`

Advances animations; true when another frame is needed.

### `accessibility(root: any): array`

Returns the accessibility tree in paint order.

## Constants and variables

### `Component`

let

### `Event`

let

### `Window`

let

### `Column`

let

### `Row`

let

### `Padding`

let

### `Panel`

let

### `Spacer`

let

### `Scroll`

let

### `Image`

let

### `Text`

let

### `Button`

let

### `SplitButton`

let

### `Checkbox`

let

### `Slider`

let

### `DoubleSlider`

let

### `List`

let

### `Table`

let

### `TransferList`

let

### `TreeView`

let

### `Breadcrumb`

let

### `Menu`

let

### `MenuItem`

let

### `MenuBar`

let

### `TextField`

let

### `OtpInput`

let

### `SearchField`

let

### `PasswordField`

let

### `NumberField`

let

### `TagInput`

let

### `Input`

let

### `Divider`

let

### `Badge`

let

### `ProgressBar`

let

### `Switch`

let

### `Radio`

let

### `RadioGroup`

let

### `Tabs`

let

### `Expander`

let

### `Rating`

let

### `Card`

let

### `Carousel`

let

### `FormField`

let

### `Chip`

let

### `Pagination`

let

### `Stepper`

let

### `Alert`

let

### `Select`

let

### `TabView`

let

### `Sparkline`

let

### `Spinner`

let

### `Modal`

let

### `Dialog`

let

### `ContextMenu`

let

### `Popover`

let

### `Toast`

let

### `ToastStack`

let

### `Tooltip`

let

### `Icon`

let

### `IconButton`

let

### `Link`

let

### `Avatar`

let

### `Skeleton`

let

### `EmptyState`

let

### `Toolbar`

let

### `StatusBar`

let

### `SegmentedControl`

let

### `ToggleButton`

let

### `Combobox`

let

### `Calendar`

let

### `DatePicker`

let

### `DateRangePicker`

let

### `TimePicker`

let

### `ColorPicker`

let

### `FilePicker`

let

### `CodeEditor`

let

### `Accordion`

let

### `Timeline`

let

### `Drawer`

let

### `CommandPalette`

let

### `FlexLayout`

let

### `GridLayout`

let

### `StackLayout`

let

### `Overlay`

let

### `CenterLayout`

let

### `SplitLayout`

let

### `BorderLayout`

let

### `DockLayout`

let

### `FlowLayout`

let

### `AspectRatioLayout`

let

### `Theme`

let

### `lightTheme`

let

### `darkTheme`

let

### `Tween`

let

### `Animated`

let

### `ease`

let

### `lerp`

let

### `lerpInt`

let

### `clamp01`

let

### `Signal`

let

### `Computed`

let

### `Effect`

let

### `signal`

let

### `computed`

let

### `effect`

let

### `untrack`

let

