# std.ui.widgets.internal

Shared primitives and tree traversal for `std.ui`.

A class module exports only its class, so the helpers a widget and the
public entry points share live here. The names are public because a module
cannot import a `_`-prefixed name; this module is internal to `std.ui` and
the facade never re-exports it.

## Functions

### `setDefaultFont(family: string, file: string): void`

### `defaultFontFamily(): string`

### `defaultFontFile(): string`

### `isTextInput(node: any): bool`

### `max(a: any, b: any): any`

### `min(a: any, b: any): any`

### `inheritViewport(parent: any, child: any): void`

### `paintOrder(children: array): array`

### `eventPath(root: any, target: any): array`

### `dispatchEvent(root: any, target: any, event: any): bool`

### `dispatchNamed(root: any, kind: string, x: int, y: int, bubbles: bool): bool`

### `dispatchWheel(root: any, x: int, y: int, delta: int): bool`

### `dispatchKey(root: any, key: string, ctrl: bool, shift: bool, alt: bool): bool`

### `fixedAdvance(text: string, size: int, rest...: any): int`

### `wrapText(content: string, size: int, maxWidth: int, measure: function, rest...: any): array`

### `contains(node: any, x: int, y: int): bool`

### `clampUnit(value: double): double`

### `lerpColor(from: int, to: int, progress: double): int`

### `stateFill(node: any, base: int, hover: int, pressed: int, disabled: int): int`

### `findById(node: any, id: string): any`

### `collectLayer(node: any, out: array): void`

### `fadeRange(out: array, from: int, to: int, alpha: double): void`

### `tickRow(node: any): bool`

### `rowHoverAlpha(node: any, index: int): double`

### `fadeColor(color: int, alpha: double): int`

### `tickTransitions(node: any): bool`

### `collectWhere(node: any, predicate: function, out: array): void`

### `widgetPath(root: any, target: any): array`

### `scrollIntoView(root: any, target: any): bool`

### `beginReusedCommands(): array`

### `endReusedCommands(out: array): array`

### `beginFreshCommands(): array`

### `push(out: array, kind: string, x: int, y: int, w: int, h: int, color: int, content: string, size: int): map`

### `pushRound(out: array, kind: string, x: int, y: int, w: int, h: int, color: int, content: string, size: int, radius: int): map`

### `styleOf(cmd: map): map`

### `withTextStyle(cmd: map, weight: int, align: int, letterSpacing: int): map`

### `withCorners(cmd: map, corners: int): map`

### `withGradient(cmd: map, to: int, direction: int): map`

### `withShadow(cmd: map, color: int, blur: int, dy: int): map`

### `styleInt(cmd: map, key: string, fallback: int): int`

### `styleBool(cmd: map, key: string, fallback: bool): bool`

### `pushLine(out: array, x1: int, y1: int, x2: int, y2: int, color: int, width: int): void`

### `isIcon(name: string): bool`

### `icon(out: array, name: string, x: int, y: int, size: int, color: int): void`

### `checkBox(out: array, x: int, y: int, size: int, color: int, checked: bool): void`

### `isColumnLike(kind: string): bool`

### `isSingleChild(kind: string): bool`

### `visibleChild(node: any): any`

### `walk(node: any, visit: function): void`

### `visibleModal(node: any): any`

### `collectFocusable(node: any, out: array): void`

### `focusAt(list: array, index: int): any`

### `focusedIndex(list: array): int`

### `focusWidget(root: any, target: any): bool`

### `focusHit(root: any, x: int, y: int): bool`

### `scrollHit(node: any, x: int, y: int): any`

### `draggingControl(node: any): any`

### `containsNode(node: any, target: any): bool`

### `scrollAncestor(node: any, target: any): any`

### `focusedNode(root: any): any`

### `dismissPopups(node: any): bool`

### `commandBounds(cmd: map): array`

### `webviewRects(commands: array, width: int, height: int): array`

### `unionDamage(state: array, bounds: array): void`

### `clearFocus(root: any): bool`

### `defaultA11yRole(kind: string): string`

### `roleOf(node: any): string`

### `roleCursor(role: string): string`

### `cursorKindOf(node: any): string`

### `cursorKindAt(node: any, x: int, y: int): string`

### `disabledCursorTarget(node: any, x: int, y: int): any`

### `defaultA11yLabel(node: any, kind: string): string`

### `collectAccessibility(node: any, out: array): void`

## Constants and variables

### `defaultFamily`

var · `string`

### `defaultFile`

var · `string`

