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

### `inheritViewport(parent: any, child: any): void`

### `paintOrder(children: array): array`

### `eventPath(root: any, target: any): array`

### `dispatchEvent(root: any, target: any, event: any): bool`

### `dispatchNamed(root: any, kind: string, x: int, y: int, bubbles: bool): bool`

### `dispatchWheel(root: any, x: int, y: int, delta: int): bool`

### `dispatchKey(root: any, key: string, ctrl: bool, shift: bool, alt: bool): bool`

### `fixedAdvance(text: string, size: int): int`

### `wrapText(content: string, size: int, maxWidth: int, measure: function): array`

### `contains(node: any, x: int, y: int): bool`

### `findById(node: any, id: string): any`

### `collectWhere(node: any, predicate: function, out: array): void`

### `widgetPath(root: any, target: any): array`

### `scrollIntoView(root: any, target: any): bool`

### `push(out: array, kind: string, x: int, y: int, w: int, h: int, color: int, content: string, size: int): void`

### `pushRound(out: array, kind: string, x: int, y: int, w: int, h: int, color: int, content: string, size: int, radius: int): void`

### `isColumnLike(kind: string): bool`

### `isSingleChild(kind: string): bool`

### `visibleChild(node: any): any`

### `walk(node: any, visit: function): void`

### `visibleModal(node: any): any`

### `collectFocusable(node: any, out: array): void`

### `focusAt(list: array, index: int): any`

### `focusedIndex(list: array): int`

### `focusHit(root: any, x: int, y: int): bool`

### `scrollHit(node: any, x: int, y: int): any`

### `draggingControl(node: any): any`

### `containsNode(node: any, target: any): bool`

### `scrollAncestor(node: any, target: any): any`

### `focusedNode(root: any): any`

### `dismissPopups(node: any): bool`

### `commandBounds(cmd: map): array`

### `unionDamage(state: array, bounds: array): void`

### `clearFocus(root: any): bool`

### `defaultA11yRole(kind: string): string`

### `defaultA11yLabel(node: any, kind: string): string`

### `collectAccessibility(node: any, out: array): void`

## Constants and variables

### `defaultFamily`

var · `string`

### `defaultFile`

var · `string`

