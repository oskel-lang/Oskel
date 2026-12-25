# std.internal.skia_window

Internal: present a `std.ui` tree through Skia and SDL3.

`std.ui.window` is the public entry point. This module owns the SDL window,
the streaming texture and the raster Skia surface; it never appears in user
code or in the public documentation.

A frame compares its display list with the previous one, clears and redraws
only the changed rectangle, copies that rectangle out of the snapshot and
uploads it to the SDL texture. The canvas keeps the rest of the frame, so a
hover repaints one widget instead of the window. A frame with no damage is
not presented, and an iteration with no queued work does not build a display
list at all. Each iteration sleeps only the remainder of a 16 ms slot, so a
frame that takes 6 ms still lands on the next tick instead of at 22 ms.
`maxFrames <= 0` runs until the user closes the window or presses Escape; a
positive value makes the loop finite for a headless test.

Windows are native views too. A `WebView` widget paints a frame, a placeholder
and one `webview` command; once per frame the loop hands `ui.webviews` to the
page engine (`std.internal.webview`), which creates, loads, positions, crops
and retires the real page in a native view above the canvas. A machine with
no toolkit keeps the widget's own frame and placeholder: the engine answers
`available() == false`, says why, and the loop never asks again.

## Classes

### `Target`

Owns the raster surface and the streaming texture that present one frame.
A resize recreates all of them together, so no frame can upload a buffer of
the old size into a texture of the new one.

**Fields**

- `width: int` — The window width in pixels.
- `height: int` — The window height in pixels.
- `logicalWidth: int` — The logical width.
- `logicalHeight: int` — The logical height.
- `scale: double` — The display scale factor.
- `renderer: ptr` — The SDL renderer.
- `texture: ptr` — The streaming texture the frame is uploaded to.
- `surface` — The Skia surface.
- `canvas` — The Skia canvas.
- `pixels: ptr` — The frame pixels.
- `previous` — The previous frame, used for damage tracking.
- `lastCommands: array` — The last display list this target built, which is what the page engine embeds; `previous` is nil only before the first frame.
- `presented: int` — True once the frame was presented.

**Methods**

#### `init(renderer: ptr, width: int, height: int)`

Creates a window and its Skia surface.

#### `close()`

Closes the window.

#### `invalidate(): void`

Requests a repaint.

#### `resize(width: int, height: int): bool`

Resizes the window.

#### `resizePixels(logicalWidth: int, logicalHeight: int, pixelWidth: int, pixelHeight: int): bool`

Resizes the pixel buffer.

#### `frame(root): bool`

Returns the current frame buffer.

## Functions

### `examinedFrames(): int`

Returns how many frames the loop has examined so far.

A qualified read of a module `var` answers the value the module body left in
the exported table, so the counter has to be read through a function once it
changes; `backend.framesExamined` stays 0.

### `windowOrigin(): array`

Returns the window's screen position as of the last frame, as `[x, y]`.

A native view is positioned from it: the display list works in window
coordinates and a page on the desktop lives in screen coordinates, so a moved
window moves its pages with it.

### `pageEngineState(): map`

The page engine's state, as a probe for the window test.

`available` is false when this machine has no toolkit (or no display), and
`reason` then says which one is missing. `views` counts the native views the
engine holds and `loads` how many pages it loaded, so a test can tell "the
page is embedded" from "the widget painted a placeholder" without reading
pixels.

### `systemCursorId(kind: string): int`

### `applyCursor(kind: string): bool`

Applies the pointer cursor `kind`; true when the window changed.

### `frameDelayMs(elapsed: int): int`

Returns the sleep for a frame that took `elapsed` ms.

### `measure(text: string, size: int, rest...: any): int`

Measures `text` with the renderer's font.

### `keyName(code: int): string`

### `click(root: any, x: int, y: int): bool`

Sends a synthetic click at `x, y`.

### `run(title: string, root: any, width: int, height: int, maxFrames: int): int`

Runs the event loop, rendering `root` until the window closes.

## Constants and variables

### `kFrameMs`

const · `int`

The 60 Hz frame budget; the loop sleeps only its remainder after the work.

### `framesExamined`

var · `int`

Frames examined since `run` started; a probe for the headless test.

### `windowOriginXY`

var · `array`

The window's position on screen in pixels, as `[x, y]`, as of the last frame.

### `cursorHandles`

var · `map`

### `cursorKindNow`

var · `string`

