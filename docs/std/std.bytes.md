# std.bytes

Standard library: bytes and binary codecs.

Imported as `import std.bytes;` (qualified: `std.bytes.hexEncode`),
`import std.bytes.*;` (unqualified: `hexEncode`), `import std.bytes as b;`
or `import { hexEncode, base64Decode } from std.bytes;`.

A byte is an `int` in `0..255`; a byte string is an array of bytes. Keeping
the representation an ordinary array means every collection helper composes
with it, and the module needs no new runtime type. `fromString`/`toString`
convert through UTF-8, `hexEncode`/`hexDecode` and the Base64 pair are the
text encodings, and `readU16LE`/`writeU32BE`/... are the fixed-width binary
codecs a file format or a network frame needs.

The module is pure Oskel over the portable primitive surface (indexing,
slicing, `len`, `ord`/`chr`, `str`, `type`, `panic`, `for ... in`,
closures), so it behaves identically on the development VM, under
`oskel build` and on WebAssembly. Every public function validates its byte
array and raises a runtime error on a value outside `0..255`; `isValid`
checks without raising.

Base64 uses the RFC 4648 standard alphabet with `=` padding. The URL-safe
pair uses `-` and `_` and omits the padding, while the decoder accepts both
padded and unpadded input in either alphabet.

## Functions

### `isValid(bytes: any): bool`

True when `bytes` is an array of integers in `0..255`.

### `fromString(s: string): array`

Encodes the UTF-8 bytes of `s` as an array.

### `byteLength(s: string): int`

Returns the number of UTF-8 bytes in `s`.

### `toString(bytes: array): string`

Decodes a UTF-8 byte array; invalid UTF-8 raises.

### `hexEncode(bytes: array): string`

Returns the lower-case hexadecimal text of `bytes`.

### `hexDecode(text: string): array`

Decodes hexadecimal text (either case, an optional `0x`) into bytes.

### `base64Encode(bytes: array): string`

Encodes `bytes` with the RFC 4648 Base64 alphabet, padded.

### `base64UrlEncode(bytes: array): string`

Encodes `bytes` with the URL-safe Base64 alphabet, unpadded.

### `base64Decode(text: string): array`

Decodes Base64 text in either alphabet, padded or not.

### `base64UrlDecode(text: string): array`

Decodes URL-safe Base64 text in either alphabet, padded or not.

### `readU8(bytes: array, offset: int): int`

Reads a unsigned 8-bit integer at `offset`.

### `readI8(bytes: array, offset: int): int`

Reads a signed 8-bit integer at `offset`.

### `readU16LE(bytes: array, offset: int): int`

Reads a unsigned 16-bit little-endian integer at `offset`.

### `readU16BE(bytes: array, offset: int): int`

Reads a unsigned 16-bit big-endian integer at `offset`.

### `readI16LE(bytes: array, offset: int): int`

Reads a signed 16-bit little-endian integer at `offset`.

### `readI16BE(bytes: array, offset: int): int`

Reads a signed 16-bit big-endian integer at `offset`.

### `readU32LE(bytes: array, offset: int): int`

Reads a unsigned 32-bit little-endian integer at `offset`.

### `readU32BE(bytes: array, offset: int): int`

Reads a unsigned 32-bit big-endian integer at `offset`.

### `readI32LE(bytes: array, offset: int): int`

Reads a signed 32-bit little-endian integer at `offset`.

### `readI32BE(bytes: array, offset: int): int`

Reads a signed 32-bit big-endian integer at `offset`.

### `writeU8(value: int): array`

Returns the bytes of a unsigned 8-bit `value`.

### `writeI8(value: int): array`

Returns the bytes of a signed 8-bit `value`.

### `writeU16LE(value: int): array`

Returns the bytes of a unsigned 16-bit little-endian `value`.

### `writeU16BE(value: int): array`

Returns the bytes of a unsigned 16-bit big-endian `value`.

### `writeI16LE(value: int): array`

Returns the bytes of a signed 16-bit little-endian `value`.

### `writeI16BE(value: int): array`

Returns the bytes of a signed 16-bit big-endian `value`.

### `writeU32LE(value: int): array`

Returns the bytes of a unsigned 32-bit little-endian `value`.

### `writeU32BE(value: int): array`

Returns the bytes of a unsigned 32-bit big-endian `value`.

### `writeI32LE(value: int): array`

Returns the bytes of a signed 32-bit little-endian `value`.

### `writeI32BE(value: int): array`

Returns the bytes of a signed 32-bit big-endian `value`.

### `concat(left: array, right: array): array`

Returns the concatenation of two byte arrays.

### `slice(bytes: array, start: int, end: int): array`

Returns the bytes in `[start, end)`.

### `indexOf(bytes: array, needle: array): int`

Returns the first index of `needle` in `bytes`, or `-1`.

### `contains(bytes: array, needle: array): bool`

True when `bytes` contains `needle`.

### `startsWith(bytes: array, prefix: array): bool`

True when `bytes` starts with `prefix`.

### `endsWith(bytes: array, suffix: array): bool`

True when `bytes` ends with `suffix`.

### `equals(left: array, right: array): bool`

True when both arrays hold the same bytes.

### `compare(left: array, right: array): int`

Returns `-1`, `0` or `1` for the lexicographic order of the two arrays.

### `reversed(bytes: array): array`

Returns a reversed copy.

### `repeat(bytes: array, count: int): array`

Returns `bytes` repeated `count` times.

### `zero(count: int): array`

Returns `count` zero bytes.

### `isAscii(bytes: array): bool`

True when every byte is below `0x80`.

