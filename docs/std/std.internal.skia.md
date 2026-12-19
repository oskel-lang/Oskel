# std.internal.skia

## Classes

### `Rect`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(handle: ptr, owned: bool): void`

#### `valid(): bool`

#### `close(): void`

#### `left(): float`

#### `top(): float`

#### `right(): float`

#### `bottom(): float`

### `Paint`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(): void`

#### `valid(): bool`

#### `close(): void`

#### `setColor(color: int): void`

#### `setAntiAlias(aa: bool): void`

### `Font`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(): void`

#### `valid(): bool`

#### `close(): void`

#### `setSize(size: float): void`

#### `setFamily(family: string): bool`

#### `setFile(path: string): bool`

#### `setStyle(family: string, file: string, weight: int): bool`

### `Canvas`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(handle: ptr, owned: bool): void`

#### `valid(): bool`

#### `close(): void`

#### `clear(color: int): void`

#### `save(): int`

#### `restore(): void`

#### `scale(sx: float, sy: float): void`

#### `clipRect(rect: Rect): void`

#### `drawRect(rect: Rect, paint: Paint): void`

#### `drawCircle(cx: float, cy: float, radius: float, paint: Paint): void`

### `Surface`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(handle: ptr, owned: bool): void`

#### `valid(): bool`

#### `close(): void`

#### `getCanvas(): Canvas`

#### `makeImageSnapshot(): Image`

### `Image`

**Fields**

- `handle: ptr`
- `owned: bool`

**Methods**

#### `init(handle: ptr, owned: bool): void`

#### `valid(): bool`

#### `close(): void`

#### `width(): int`

#### `height(): int`

## Functions

### `imagePixel(img: Image, x: int, y: int): int`

### `readPixels(img: Image, dst: ptr, rowBytes: int): bool`

### `readPixelsRect(img: Image, dst: ptr, rowBytes: int, x: int, y: int, w: int, h: int): bool`

### `drawText(canvas: Canvas, text: string, x: float, y: float, font: Font, paint: Paint): void`

### `measureText(text: string, size: float): float`

### `measureTextFamily(text: string, size: float, family: string, file: string): float`

### `measureTextStyled(text: string, size: float, weight: int, family: string, file: string): float`

### `drawTextStyled(canvas: Canvas, text: string, x: float, y: float, font: Font, spacing: float, paint: Paint): void`

### `fillRoundRect(canvas: Canvas, x: float, y: float, w: float, h: float, radius: float, corners: int, paint: Paint): void`

### `fillGradientRect(canvas: Canvas, rect: Rect, radius: float, corners: int, from: int, to: int, vertical: bool): void`

### `drawShadow(canvas: Canvas, rect: Rect, radius: float, corners: int, blur: float, dy: float, color: int): void`

### `clipRoundRect(canvas: Canvas, x: float, y: float, w: float, h: float, radius: float, corners: int): void`

### `drawImage(canvas: Canvas, image: Image, x: float, y: float, w: float, h: float, paint: Paint): void`

### `setStroke(paint: Paint, width: float): void`

### `drawLine(canvas: Canvas, x1: float, y1: float, x2: float, y2: float, paint: Paint): void`

## Constants and variables

### `Rects`

let

### `Surfaces`

let

### `Images`

let

## C bindings

### `oskel_Rect_delete(self: ptr): void`

### `oskel_Rect_left(self: ptr): float`

### `oskel_Rect_top(self: ptr): float`

### `oskel_Rect_right(self: ptr): float`

### `oskel_Rect_bottom(self: ptr): float`

### `oskel_Paint_new(): ptr`

### `oskel_Paint_delete(self: ptr): void`

### `oskel_Paint_setColor(self: ptr, color: uint32): void`

### `oskel_Paint_setAntiAlias(self: ptr, aa: bool): void`

### `oskel_Font_new(): ptr`

### `oskel_Font_delete(self: ptr): void`

### `oskel_Font_setSize(self: ptr, size: float): void`

### `oskel_Font_setFamily(self: ptr, family: cstring): bool`

### `oskel_Font_setFile(self: ptr, path: cstring): bool`

### `oskel_Font_setStyle(self: ptr, family: cstring, file: cstring, weight: int32): bool`

### `oskel_Canvas_clear(self: ptr, color: uint32): void`

### `oskel_Canvas_save(self: ptr): int32`

### `oskel_Canvas_restore(self: ptr): void`

### `oskel_Canvas_scale(self: ptr, sx: float, sy: float): void`

### `oskel_Canvas_clipRect(self: ptr, rect: ptr): void`

### `oskel_Canvas_drawRect(self: ptr, rect: ptr, paint: ptr): void`

### `oskel_Canvas_drawCircle(self: ptr, cx: float, cy: float, radius: float, paint: ptr): void`

### `oskel_Surface_unref(self: ptr): void`

### `oskel_Surface_getCanvas(self: ptr): ptr`

### `oskel_Surface_makeImageSnapshot(self: ptr): ptr`

### `oskel_Image_unref(self: ptr): void`

### `oskel_Image_width(self: ptr): int32`

### `oskel_Image_height(self: ptr): int32`

### `oskel_imagePixel(img: ptr, x: int32, y: int32): uint32`

### `oskel_readPixels(img: ptr, dst: ptr, rowBytes: int32): bool`

### `oskel_readPixelsRect(img: ptr, dst: ptr, rowBytes: int32, x: int32, y: int32, w: int32, h: int32): bool`

### `oskel_drawText(canvas: ptr, text: cstring, x: float, y: float, font: ptr, paint: ptr): void`

### `oskel_measureText(text: cstring, size: float): float`

### `oskel_measureTextFamily(text: cstring, size: float, family: cstring, file: cstring): float`

### `oskel_measureTextStyled(text: cstring, size: float, weight: int32, family: cstring, file: cstring): float`

### `oskel_drawTextStyled(canvas: ptr, text: cstring, x: float, y: float, font: ptr, spacing: float, paint: ptr): void`

### `oskel_fillRoundRect(canvas: ptr, x: float, y: float, w: float, h: float, radius: float, corners: int32, paint: ptr): void`

### `oskel_fillGradientRect(canvas: ptr, rect: ptr, radius: float, corners: int32, from: uint32, to: uint32, vertical: bool): void`

### `oskel_drawShadow(canvas: ptr, rect: ptr, radius: float, corners: int32, blur: float, dy: float, color: uint32): void`

### `oskel_clipRoundRect(canvas: ptr, x: float, y: float, w: float, h: float, radius: float, corners: int32): void`

### `oskel_drawImage(canvas: ptr, image: ptr, x: float, y: float, w: float, h: float, paint: ptr): void`

### `oskel_setStroke(paint: ptr, width: float): void`

### `oskel_drawLine(canvas: ptr, x1: float, y1: float, x2: float, y2: float, paint: ptr): void`

### `oskel_Rects_make(l: float, t: float, r: float, b: float): ptr`

### `oskel_Surfaces_raster(w: int32, h: int32): ptr`

### `oskel_Images_load(path: cstring): ptr`

