# std.crypto

Standard library: cryptographically secure random values.

Imported as `import std.crypto;` (qualified: `std.crypto.hex`),
`import std.crypto.*;` (unqualified: `hex`) or
`import { intBelow, pick } from std.crypto;`.

Every function here draws from `randomBytes(n)`, the language's one
cryptographically secure generator: the operating system's, through
`getrandom(2)` on Linux, `arc4random_buf` on macOS, `RtlGenRandom` on
Windows, and the host's CSPRNG (`crypto.getRandomValues` or WASI's
`random_get`) on WebAssembly. That is the generator a key, a salt, a nonce, a
session identifier or a password-reset token must come from.

`random()`/`seed()` are deliberately **not** used here. They are the
`mt19937_64` stream, reproducible by contract: a seeded program prints the
same sequence on the development VM, `oskel build` and WebAssembly, which is
exactly what makes them unfit for a secret. A generator an attacker can
predict is worse than no generator at all, so the two surfaces never share an
implementation.

The module is pure Oskel over the portable primitive surface -- `randomBytes`,
`len`, indexing, integer arithmetic and string building, with the encoders of
`std.bytes` -- so it runs unchanged on the VM, in a freestanding native image
and on WebAssembly. The one thing it cannot do without a host is produce the
bytes: a bare-metal image has no entropy source, so `randomBytes` is refused
at build time there rather than seeded with a generator whose output a
program could predict.

A word on sizes. `randomBytes` refuses a count above 1 MiB, because its answer
is an array of boxed integers and a bulk buffer belongs in `std.mem`. That
ceiling is far above every use below: a 256-bit key is 32 bytes, a 128-bit
salt is 16, a v4 UUID is 16 and a 32-character token is 24.

## Functions

### `bytes(count: int): array`

Returns `count` cryptographically secure random bytes as an array of
integers in `0..255`.

It is the raw primitive: `randomBytes(32)` is a 256-bit key, `randomBytes(16)`
a 128-bit salt or nonce. `randomBytes(0)` is an empty array and asks the
platform for nothing.

**Parameters**

- `count` — the number of bytes, between `0` and 1048576

**Returns** — the bytes, each an `int` in `0..255`

**Raises** — when `count` is negative, above the ceiling, or not an integer, and
when the platform has no entropy source

**Since** 0.9.0

**See also**

- hex, base64Url, intBelow

**Example**

```oskl
let key = std.crypto.bytes(32);
print(len(key)); // 32
```

### `hex(count: int): string`

Returns `count` random bytes as lower-case hexadecimal text, `2 * count`
characters long.

The text form of bytes: a key fingerprint, a nonce written into a
header or a value pasted into a configuration file.

**Parameters**

- `count` — the number of random bytes

**Returns** — the hexadecimal text, two characters per byte

**Raises** — when `count` is not a valid byte count, as bytes does

**Since** 0.9.0

**Example**

```oskl
print(len(std.crypto.hex(16))); // 32
```

### `base64Url(count: int): string`

Returns `count` random bytes as URL-safe Base64 text, without padding.

The form to use for a token that travels in a URL, a cookie or a header: the
`+`/`/` alphabet is replaced by `-`/`_` and the `=` padding is dropped, so the
value needs no escaping. `base64Url(24)` is a 32-character token, which is
192 bits of entropy.

**Parameters**

- `count` — the number of random bytes

**Returns** — the URL-safe Base64 text, unpadded

**Raises** — when `count` is not a valid byte count, as bytes does

**Since** 0.9.0

**See also**

- hex

**Example**

```oskl
let token = std.crypto.base64Url(24);
print(len(token)); // 32
```

### `intBelow(bound: int): int`

Returns a uniformly distributed integer in `[0, bound)`.

The unbiased form of "a random number below `n`". Taking `randomBytes(4) %
bound` directly is a mistake: when `bound` does not divide 2^32 the low
residues come up more often than the high ones, which is the modulo bias that
has broken real key generators. This function rejects the draws in the
incomplete final block instead, so every value in the range is equally
likely.

**Parameters**

- `bound` — the exclusive upper bound, which must be positive

**Returns** — a value in `[0, bound)`

**Raises** — when `bound` is zero or negative

**Since** 0.9.0

**See also**

- pick

**Example**

```oskl
let die = std.crypto.intBelow(6) + 1; // 1..6, each equally likely
```

### `pick(items: array): any`

Returns a uniformly chosen element of `items`.

Selecting with intBelow keeps every element equally likely; `items[0]`
is not favoured and the last element is not starved, which is what a plain
modulo of a wider draw would do.

**Parameters**

- `items` — the array to choose from, which must not be empty

**Returns** — one of its elements

**Raises** — when `items` is empty

**Since** 0.9.0

**See also**

- intBelow

**Example**

```oskl
let alphabet = ["a", "b", "c"];
print(std.crypto.pick(alphabet));
```

### `equalBytes(a: array, b: array): bool`

Compares two byte arrays without leaking where they differ.

A secret-dependent early exit is what turns a comparison into a timing oracle:
a loop that stops at the first mismatching byte tells an attacker how many
leading bytes of a token were right. The loop that avoids it lives in
std.hash.constantTimeEqual, which reads every byte and folds the
differences into one accumulator, so the work depends on the lengths alone;
this entry point puts it beside the values it is meant for. Arrays of
different lengths are `false` immediately -- length is not a secret.

**Parameters**

- `a` — the first byte array
- `b` — the second byte array

**Returns** — true when both hold the same bytes in the same order

**Since** 0.9.0

**See also**

- bytes, constantTimeEqual

**Example**

```oskl
print(std.crypto.equalBytes([1, 2], [1, 2])); // true
print(std.crypto.equalBytes([1, 2], [1, 3])); // false
```

