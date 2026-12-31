# std.hash

Standard library: hashes and message authentication.

Imported as `import std.hash;` (qualified: `std.hash.sha256`),
`import std.hash.*;` (unqualified: `sha256`), `import std.hash as h;` or
`import { sha256Hex, hmacSha256Hex } from std.hash;`.

Every function accepts either a string (hashed as its UTF-8 bytes) or an
array of bytes in `0..255`, and returns the digest as an array of bytes.
The `...Hex` forms return lowercase hexadecimal text, and `crc32` returns an
unsigned 32-bit integer.

SHA-256, SHA-1 and their HMAC forms are implemented over 32-bit arithmetic
(`&`, `|`, `^`, `<<`, `>>`, `~`), and SHA-512, SHA-384 and HMAC-SHA512 over
64-bit words, so the module is plain Oskel and behaves identically on the
development VM, under `oskel build` and on WebAssembly. SHA-1 is provided for
legacy protocols and UUID v5; use SHA-256 or SHA-512 for new designs, and
SHA-512 where a 64-bit word is the natural unit or a protocol asks for it
(HS512, Ed25519's hash).

The 64-bit half has one trap worth knowing when you extend it: this
language's `>>` is arithmetic, so a word whose top bit is set arrives with
ones above it. `_rotr64` masks them out and `_shr64` exists for the sigma
functions' logical shifts -- writing `x >> 7` on a 64-bit word is a wrong
digest, not a slow one. SHA-384 is the same compression function as SHA-512
with another initial value and a 48-byte answer, so the two share one body.

The hashes are not constant-time, and `constantTimeEqual` is the comparison
helper for a tag or a digest that an attacker can time.

The module is not a replacement for a vetted crypto library when the
threat model needs one: it has no key derivation (see `std.security.hkdf`),
no AES and no streaming API. A digest of a few kilobytes is fast enough;
hashing a large file in one call copies the whole input into the padding
buffer.

## Functions

### `blake2b(input: any, rest...: any): array`

Returns the BLAKE2b digest of `input`, up to 64 bytes.

`options` may carry `digestSize` (1..64, default 64), `key` (up to 64 bytes,
which makes the call a keyed MAC), `salt` (exactly 16 bytes) and `person`
(exactly 16 bytes, for domain separation).

### `blake2bHex(input: any, rest...: any): string`

Returns the BLAKE2b digest of `input` as lower-case hexadecimal.

### `blake2s(input: any, rest...: any): array`

Returns the BLAKE2s digest of `input`, up to 32 bytes: the 32-bit sibling of
BLAKE2b, with a key of up to 32 bytes and 8-byte salt and person fields.

### `blake2sHex(input: any, rest...: any): string`

Returns the BLAKE2s digest of `input` as lower-case hexadecimal.

### `sha3_256(input: any): array`

Returns the SHA3-256 digest of `input`.

### `sha3_256Hex(input: any): string`

Returns the SHA3-256 digest as lower-case hexadecimal.

### `sha3_224(input: any): array`

Returns the SHA3-224 digest of `input`.

### `sha3_224Hex(input: any): string`

Returns the SHA3-224 digest as lower-case hexadecimal.

### `sha3_384(input: any): array`

Returns the SHA3-384 digest of `input`.

### `sha3_384Hex(input: any): string`

Returns the SHA3-384 digest as lower-case hexadecimal.

### `sha3_512(input: any): array`

Returns the SHA3-512 digest of `input`.

### `sha3_512Hex(input: any): string`

Returns the SHA3-512 digest as lower-case hexadecimal.

### `shake128(input: any, length: int): array`

Returns `length` bytes of SHAKE128(`input`).

### `shake128Hex(input: any, length: int): string`

Returns `length` bytes of SHAKE128(`input`) as lower-case hexadecimal.

### `shake256(input: any, length: int): array`

Returns `length` bytes of SHAKE256(`input`).

### `shake256Hex(input: any, length: int): string`

Returns `length` bytes of SHAKE256(`input`) as lower-case hexadecimal.

### `sha256(input: any): array`

Returns the SHA-256 digest of `input` (a string or a byte array).

### `sha256Hex(input: any): string`

Returns the SHA-256 digest as lower-case hexadecimal.

### `sha1(input: any): array`

Returns the SHA-1 digest of `input`.

### `sha1Hex(input: any): string`

Returns the SHA-1 digest as lower-case hexadecimal.

### `sha512(input: any): array`

Returns the SHA-512 digest of `input` (a string or a byte array).

### `sha512Hex(input: any): string`

Returns the SHA-512 digest as lower-case hexadecimal.

### `sha384(input: any): array`

Returns the SHA-384 digest of `input`.

### `sha384Hex(input: any): string`

Returns the SHA-384 digest as lower-case hexadecimal.

### `hmacSha512(key: any, message: any): array`

Returns the HMAC-SHA-512 of `message` under `key`.

### `hmacSha512Hex(key: any, message: any): string`

Returns the HMAC-SHA-512 as lower-case hexadecimal.

### `hmacSha384(key: any, message: any): array`

Returns the HMAC-SHA-384 of `message` under `key`.

### `hmacSha384Hex(key: any, message: any): string`

Returns the HMAC-SHA-384 as lower-case hexadecimal.

### `hmacSha1(key: any, message: any): array`

Returns the HMAC-SHA-1 tag of `message` under `key`, as 20 bytes.

### `hmacSha1Hex(key: any, message: any): string`

Returns the HMAC-SHA-1 tag as lower-case hexadecimal.

### `hmacSha256(key: any, message: any): array`

### `hmacSha256Hex(key: any, message: any): string`

Returns the HMAC-SHA-256 as lower-case hexadecimal.

### `crc32(input: any): int`

Returns the CRC-32 of `input` as an unsigned `int`.

### `constantTimeEqual(left: any, right: any): bool`

Compares two byte arrays without an early exit.

