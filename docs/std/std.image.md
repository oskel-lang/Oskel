# std.image

Standard library: raster images without a host library.

Imported as `import std.image;` (qualified: `std.image.pngBytes`),
`import std.image.*;` (unqualified: `pngBytes`), `import std.image as img;`
or `import { pngBytes, gifBytes } from std.image;`.

A bitmap is a plain map, so the module adds no runtime type:

```
{ width: int, height: int, pixels: array }   // 0xAARRGGBB per pixel
```

`pngBytes` encodes an 8-bit RGBA PNG (colour type 6, no interlacing) and
`gifBytes` an animated GIF89a with one local palette per frame, 256-colour
adaptive quantization and a NETSCAPE loop block. Both encoders are pure
Oskel over `std.compress` and `std.hash`, so the VM, `oskel build` and
WebAssembly produce the same bytes. Writing the bytes to disk is the
caller's job: a PNG or a GIF is binary and `std.fs` is a text API.

The encoders are deliberately small: PNG uses the zlib encoder in
`std.compress` and one filter byte per scanline (filter 0), and GIF uses the
standard LZW with periodic clear codes. There is no decoder, no scaling and
no alpha in GIF: a pixel is composited over black before it is quantized,
which is what a screenshot needs and what keeps the encoder total.

## Functions

### `bitmap(width: int, height: int, pixels: array): map`

Builds a bitmap map from its parts.

### `fromBgra(width: int, height: int, bytes: array): map`

Packs BGRA bytes (Skia's readback order) into a bitmap.

### `pngBytes(image: map): array`

Encodes a bitmap as the bytes of an RGBA PNG file.

### `gifBytes(frames: array, delayMs: int): array`

Encodes frames as the bytes of an animated GIF89a file.

