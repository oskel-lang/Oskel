# std.internal.skia_ui

Internal Skia backend for the display list produced by `std.ui`.

`std.ui.window` reaches this module through `std.internal.skia_window`; it
is not public API. The backend owns the Skia objects it creates and closes
them before it returns. It understands the commands `std.ui` emits: `rect`,
`text`, `focus`, `image`, `clip` and `clipEnd`.

## Functions

### `clearCache(): void`

Clears the text and image caches.

### `measure(text: string, size: int, rest...: any): int`

Measures `text` with the renderer's font.

### `fillRect(canvas: skia.Canvas, paint: skia.Paint, x: int, y: int, w: int, h: int): void`

Fills a rectangle.

### `fillRoundRect(canvas: skia.Canvas, paint: skia.Paint, x: int, y: int, w: int, h: int, radius: int, corners: int): void`

Fills a rounded rectangle.

### `render(commands: array, canvas: skia.Canvas): void`

Renders the widget tree.

### `renderClipped(commands: array, canvas: skia.Canvas, x: int, y: int, w: int, h: int): void`

Renders inside a clip.

### `renderDamage(commands: array, canvas: skia.Canvas, damage: array): void`

Renders only the damaged region.

### `renderDamageScaled(commands: array, canvas: skia.Canvas, damage: array, scale: double): void`

Renders the damaged region at a scale.

