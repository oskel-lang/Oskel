# std.internal.sdl

## Functions

### `loadU32(buffer: ptr, offset: int): int`

### `storeU32(buffer: ptr, offset: int, value: int): void`

### `loadS32(buffer: ptr, offset: int): int`

### `storeF32(buffer: ptr, offset: int, value: float): void`

### `loadF32(buffer: ptr, offset: int): float`

### `eventBuffer(): ptr`

### `fRectBuffer(): ptr`

### `setFRect(rect: ptr, x: double, y: double, w: double, h: double): void`

### `eventType(event: ptr): int`

### `keyScancode(event: ptr): int`

### `keyCode(event: ptr): int`

### `mouseX(event: ptr): float`

### `mouseY(event: ptr): float`

### `mouseButton(event: ptr): int`

### `mouseButtonDown(event: ptr): bool`

### `wheelX(event: ptr): float`

### `wheelY(event: ptr): float`

### `wheelMouseX(event: ptr): float`

### `wheelMouseY(event: ptr): float`

### `textInput(event: ptr): string`

### `textEditing(event: ptr): string`

### `textEditingStart(event: ptr): int`

### `textEditingLength(event: ptr): int`

### `initVideo(): bool`

### `startTextInput(window: ptr): bool`

### `stopTextInput(window: ptr): bool`

### `setTextInputArea(window: ptr, x: int, y: int, w: int, h: int, cursor: int): bool`

### `clearTextInputArea(window: ptr): bool`

### `clearComposition(window: ptr): bool`

### `shiftDown(): bool`

### `ctrlDown(): bool`

### `altDown(): bool`

### `textInputBlocked(): bool`

### `clipboardText(): string`

### `setClipboardText(text: string): bool`

### `quit(): void`

### `lastError(): string`

### `ticks(): int`

### `delayMs(ms: int): void`

### `setColor(renderer: ptr, r: int, g: int, b: int, a: int): bool`

### `clear(renderer: ptr): bool`

### `fillRect(renderer: ptr, rect: ptr): bool`

### `drawRect(renderer: ptr, rect: ptr): bool`

### `drawLine(renderer: ptr, x1: double, y1: double, x2: double, y2: double): bool`

### `drawPoint(renderer: ptr, x: double, y: double): bool`

### `present(renderer: ptr): bool`

### `createTexture(renderer: ptr, format: int, access: int, w: int, h: int): ptr`

### `destroyTexture(texture: ptr): void`

### `updateTexture(texture: ptr, pixels: ptr, pitch: int): bool`

### `updateTextureRect(texture: ptr, x: int, y: int, w: int, h: int, pixels: ptr, pitch: int): bool`

### `renderTexture(renderer: ptr, texture: ptr): bool`

### `x11Window(window: ptr): any`

Returns the X11 window id behind `window`, or `nil`.

### `win32Window(window: ptr): ptr`

Returns the Win32 `HWND` behind `window`, or `nil`.

### `cocoaWindow(window: ptr): ptr`

Returns the Cocoa `NSWindow*` behind `window`, or `nil`.

### `windowPosition(window: ptr): array`

Returns the window's position on screen in pixels, as `[x, y]`.

## Constants and variables

### `SDL_INIT_VIDEO`

const

### `SDL_PIXELFORMAT_ABGR8888`

const

### `SDL_PIXELFORMAT_ARGB8888`

const

### `SDL_TEXTUREACCESS_STREAMING`

const

### `SDL_BUTTON_LEFT`

const

### `SDL_SYSTEM_CURSOR_DEFAULT`

const

### `SDL_SYSTEM_CURSOR_TEXT`

const

### `SDL_SYSTEM_CURSOR_NOT_ALLOWED`

const

### `SDL_SYSTEM_CURSOR_POINTER`

const

### `SDL_WINDOW_FULLSCREEN`

const

### `SDL_WINDOW_HIDDEN`

const

### `SDL_WINDOW_RESIZABLE`

const

### `SDL_WINDOW_HIGH_PIXEL_DENSITY`

const

### `SDL_EVENT_QUIT`

const

### `SDL_EVENT_WINDOW_EXPOSED`

const

### `SDL_EVENT_WINDOW_RESIZED`

const

### `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`

const

### `SDL_EVENT_WINDOW_MOUSE_LEAVE`

const

### `SDL_EVENT_WINDOW_FOCUS_LOST`

const

### `SDL_EVENT_KEY_DOWN`

const

### `SDL_EVENT_KEY_UP`

const

### `SDL_EVENT_TEXT_EDITING`

const

### `SDL_EVENT_TEXT_INPUT`

const

### `SDL_EVENT_MOUSE_MOTION`

const

### `SDL_EVENT_MOUSE_BUTTON_DOWN`

const

### `SDL_EVENT_MOUSE_BUTTON_UP`

const

### `SDL_EVENT_MOUSE_WHEEL`

const

### `SDLK_BACKSPACE`

const

### `SDLK_TAB`

const

### `SDLK_RETURN`

const

### `SDLK_ESCAPE`

const

### `SDLK_SPACE`

const

### `SDLK_A`

const

### `SDLK_C`

const

### `SDLK_V`

const

### `SDLK_X`

const

### `SDLK_Y`

const

### `SDLK_Z`

const

### `SDLK_DELETE`

const

### `SDLK_HOME`

const

### `SDLK_PAGEUP`

const

### `SDLK_END`

const

### `SDLK_PAGEDOWN`

const

### `SDLK_RIGHT`

const

### `SDLK_LEFT`

const

### `SDLK_DOWN`

const

### `SDLK_UP`

const

### `SDL_KMOD_SHIFT`

const

### `SDL_KMOD_CTRL`

const

### `SDL_KMOD_ALT`

const

### `SDL_KMOD_MODE`

const

### `SDL_EVENT_BYTES`

const

### `SDL_FRECT_BYTES`

const

### `SDL_RECT_BYTES`

const

### `SDL_EVENT_TYPE_OFFSET`

const

### `SDL_EVENT_SCANCODE_OFFSET`

const

### `SDL_EVENT_KEY_OFFSET`

const

### `SDL_EVENT_MOTION_X_OFFSET`

const

### `SDL_EVENT_MOTION_Y_OFFSET`

const

### `SDL_EVENT_BUTTON_OFFSET`

const

### `SDL_EVENT_BUTTON_DOWN_OFFSET`

const

### `SDL_EVENT_BUTTON_X_OFFSET`

const

### `SDL_EVENT_BUTTON_Y_OFFSET`

const

### `SDL_EVENT_TEXT_OFFSET`

const

### `SDL_EVENT_TEXT_START_OFFSET`

const

### `SDL_EVENT_TEXT_LENGTH_OFFSET`

const

### `SDL_EVENT_WHEEL_X_OFFSET`

const

### `SDL_EVENT_WHEEL_Y_OFFSET`

const

### `SDL_EVENT_WHEEL_MOUSE_X_OFFSET`

const

### `SDL_EVENT_WHEEL_MOUSE_Y_OFFSET`

const

## C bindings

### `SDL_Init(flags: uint32): bool`

### `SDL_Quit(): void`

### `SDL_GetError(): cstring`

### `SDL_CreateWindow(title: cstring, w: int32, h: int32, flags: uint64): ptr`

### `SDL_DestroyWindow(window: ptr): void`

### `SDL_SetWindowTitle(window: ptr, title: cstring): bool`

### `SDL_SetWindowPosition(window: ptr, x: int32, y: int32): bool`

### `SDL_GetWindowSize(window: ptr, w: ptr, h: ptr): bool`

### `SDL_GetWindowSizeInPixels(window: ptr, w: ptr, h: ptr): bool`

### `SDL_GetWindowPosition(window: ptr, x: ptr, y: ptr): bool`

### `SDL_GetWindowProperties(window: ptr): uint32`

### `SDL_GetPointerProperty(props: uint32, name: cstring, default_value: ptr): ptr`

### `SDL_GetNumberProperty(props: uint32, name: cstring, default_value: int64): int64`

### `SDL_CreateSurface(width: int32, height: int32, format: uint32): ptr`

### `SDL_DestroySurface(surface: ptr): void`

### `SDL_ReadSurfacePixel(surface: ptr, x: int32, y: int32, r: ptr, g: ptr, b: ptr, a: ptr): bool`

### `SDL_WriteSurfacePixel(surface: ptr, x: int32, y: int32, r: uint8, g: uint8, b: uint8, a: uint8): bool`

### `SDL_CreateRenderer(window: ptr, name: cstring): ptr`

### `SDL_DestroyRenderer(renderer: ptr): void`

### `SDL_SetRenderVSync(renderer: ptr, vsync: int32): bool`

### `SDL_SetRenderDrawColor(renderer: ptr, r: uint8, g: uint8, b: uint8, a: uint8): bool`

### `SDL_RenderClear(renderer: ptr): bool`

### `SDL_RenderPoint(renderer: ptr, x: float, y: float): bool`

### `SDL_RenderLine(renderer: ptr, x1: float, y1: float, x2: float, y2: float): bool`

### `SDL_RenderRect(renderer: ptr, rect: ptr): bool`

### `SDL_RenderFillRect(renderer: ptr, rect: ptr): bool`

### `SDL_RenderPresent(renderer: ptr): bool`

### `SDL_CreateTexture(renderer: ptr, format: uint32, access: int32, w: int32, h: int32): ptr`

### `SDL_DestroyTexture(texture: ptr): void`

### `SDL_UpdateTexture(texture: ptr, rect: ptr, pixels: ptr, pitch: int32): bool`

### `SDL_RenderTexture(renderer: ptr, texture: ptr, srcrect: ptr, dstrect: ptr): bool`

### `SDL_PollEvent(event: ptr): bool`

### `SDL_PushEvent(event: ptr): bool`

### `SDL_StartTextInput(window: ptr): bool`

### `SDL_StopTextInput(window: ptr): bool`

### `SDL_SetTextInputArea(window: ptr, rect: ptr, cursor: int32): bool`

### `SDL_ClearComposition(window: ptr): bool`

### `SDL_GetModState(): int32`

### `SDL_CreateSystemCursor(id: int32): ptr`

### `SDL_SetCursor(cursor: ptr): bool`

### `SDL_DestroyCursor(cursor: ptr): void`

### `SDL_GetClipboardText(): cstring`

### `SDL_SetClipboardText(text: cstring): bool`

### `SDL_free(mem: ptr): void`

### `SDL_GetTicks(): uint64`

### `SDL_Delay(ms: uint32): void`

