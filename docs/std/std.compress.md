# std.compress

Standard library: DEFLATE, zlib and gzip.

Imported as `import std.compress;` (qualified: `std.compress.gzipDecode`),
`import std.compress.*;` or `import { gzipDecode } from std.compress;`.

`inflate` is the raw DEFLATE decompressor (RFC 1951: stored, fixed-Huffman
and dynamic-Huffman blocks, with the LZ77 window); `zlibDecode` and
`gzipDecode` add the RFC 1950 / RFC 1952 framing and verify the checksum.
`zlibEncode`/`gzipEncode` write a valid stream made of stored (uncompressed)
blocks, so the encoder is exact and needs no match finder; `adler32` is the
zlib checksum (`std.hash.crc32` is the gzip one).

The module is pure Oskel over the portable primitive surface (integer and
bitwise arithmetic, arrays, `panic`), so the VM, a native binary and
WebAssembly agree byte for byte.

## Functions

### `inflate(data: array): array`

Decompresses a raw DEFLATE stream (RFC 1951).

### `adler32(data: array): int`

Returns the Adler-32 checksum of `data`.

### `isZlib(data: array): bool`

True when `data` starts with a zlib header (RFC 1950).

### `isGzip(data: array): bool`

True when `data` starts with a gzip header (RFC 1952).

### `zlibDecode(data: array): array`

Decompresses a zlib stream and verifies its Adler-32.

### `gzipDecode(data: array): array`

Decompresses a gzip stream and verifies its CRC-32 and length.

### `deflate(data: array): array`

Compresses `data` into a raw DEFLATE stream (no zlib or gzip framing).

### `zlibEncode(data: array): array`

Wraps `data` in a zlib stream made of stored DEFLATE blocks.

### `gzipEncode(data: array): array`

Wraps `data` in a gzip stream made of stored DEFLATE blocks.

