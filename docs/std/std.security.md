# std.security

Standard library: secure values -- password hashes, key derivation, salts,
tokens and constant-time verification.

Imported as `import std.security;` (qualified: `std.security.hashPassword`),
`import std.security.*;` (unqualified: `hashPassword`) or
`import { hashPassword, verifyPassword } from std.security;`.

It is the layer above std.crypto: that module produces the bytes an
attacker cannot predict, and this one turns them into the shapes an
application stores and checks -- a salted, iterated password hash, a derived
key, a salt of the right size, a constant-time comparison of a tag.

## Storing a password

  import std.security.*;

  let stored = hashPassword(password, 100000);   // write to the database
  if (verifyPassword(attempt, stored)) { ... }    // on every login

`verifyPassword` reads the iteration count, the salt and the digest out of
the stored text, so raising the count later does not invalidate the hashes
already written: an old row keeps verifying with its own (weaker) count, and
a login that succeeds with an outdated count is the moment to recompute the
hash. Never store the password itself, and never compare a hash with `==` --
that stops at the first differing byte and hands an attacker a timing signal
(this module compares every byte).

The stored form is
`pbkdf2-sha256$<iterations>$<salt>$<digest>`, with the salt and the digest
in unpadded URL-safe Base64, so it survives a `VARCHAR` column, a URL, JSON
and a log line without escaping. It is the same shape Django, Passlib and
Werkzeug use, and verifyPassword accepts anything a PBKDF2-HMAC-SHA256
implementation wrote in this form: the fixture pins a hash produced by
Python's `hashlib`, so the format is not only self-consistent.

## The cost, measured

PBKDF2 is *deliberately* slow, and this one is written in Oskel, so the cost
is a real design constraint rather than a footnote. One iteration is one
HMAC-SHA256 over the previous block, and this engine runs it in about

  - about 100 microseconds in a native image (`oskel build`), so 10 000
    iterations cost ~1 s and 100 000 cost ~10 s;
  - about 1.4 milliseconds on the development VM, so 10 000 iterations cost
    ~14 s.

The OWASP recommendation for PBKDF2-HMAC-SHA256 (600 000 iterations) is a
minute of CPU in a native image and over two hours on the interpreter. Pick
the count that costs about a quarter of a second on the machine that will
verify the password: ~2 500 in a native image, ~175 on the VM. That is far
below the OWASP figure, which is the honest limit of a KDF written in a
language without a vector unit or a native SHA-256 -- treat a host-backed KDF
as the next step when a deployment needs the recommended strength, and do not
lower the count to make a test fast: pass a small count in the test itself.

## Deriving a key from a secret

PBKDF2 is for a *password*: a low-entropy human secret that must be stretched
until guessing it is expensive. When the input is already a strong secret -- a
key from std.crypto.bytes, a token, the output of a Diffie-Hellman
exchange -- the stretch is wasted work, and what is needed is a domain-separated
derivation. That is HKDF (RFC 5869), and it is `hkdf`:

import std.security.*;

let master = std.crypto.bytes(32);            // the long-lived secret
let session = hkdf(master, newSalt(16), "app:session:2026-12", 32);

`hkdf` is two steps and both are exposed. `hkdfExtract(salt, secret)` condenses
the secret into a fixed 32-byte pseudo-random key, and `hkdfExpand(prk, info,
length)` stretches it to as many bytes as needed under a context string. The
domain separation is the point: the same master key with two different `info`
values yields two unrelated keys, so one secret can feed a session key, a MAC
key and a storage key without any of them revealing the others. Changing `salt`
is what makes the output of one deployment useless in another.

HKDF is *not* a password hash: it has no work factor, so a low-entropy input
stays cheap to brute-force. Use `deriveKey` for a password and `hkdf` for a
secret that is already random.

## What this module is not

It is not a vetted cryptographic library and it does not try to be one: there
is no Argon2, no scrypt, no AES, no TLS. The primitives it composes are
SHA-256, HMAC-SHA256 and the operating system's CSPRNG, all of which the
standard library already had. It is pure Oskel over the portable primitive
surface -- `randomBytes`, `len`, indexing, `^`, `+`, `str`, string methods and
`pcall` -- so the VM, `oskel build` (freestanding and hosted) and WebAssembly
produce the same values; the fixture compares them byte for byte.

## Functions

### `deriveKey(password: string, salt: array, iterations: int, length: int): array`

Derives `length` key bytes from a password and a salt with PBKDF2-HMAC-SHA256
(RFC 8018 §5.2).

This is the primitive the rest of the module composes: `hashPassword` when the
password is a human secret that must be stored, and a caller that needs key
material for a cipher, a MAC or a token seed. The output is deterministic, so
the same password, salt, count and length always give the same bytes -- which
is why the salt must be random per use (`newSalt`) and stored beside the
result.

The cost is the point: `iterations` is the work factor, and a bigger count is
a slower derivation. See the module comment for the measured cost per engine.

**Parameters**

- `password` — the password text, taken as its UTF-8 bytes
- `salt` — the per-use random salt, at least 8 bytes (`newSalt` produces 16)
- `iterations` — the work factor, at least 1
- `length` — how many key bytes to answer, 1 to 1024

**Returns** — the derived key bytes

**Raises** — when `iterations` is not positive, when `length` is outside 1..1024,
or when the salt is shorter than 8 bytes

**Since** 0.9.0

**See also**

- hashPassword, verifyPassword, newSalt

**Example**

```oskl
let key = std.security.deriveKey("password", std.security.newSalt(16), 1000, 32);
print(len(key)); // 32
```

### `hkdfExtract(salt: array, secret: any): array`

Condenses a secret into a 32-byte pseudo-random key with HKDF-Extract
(RFC 5869 §2.2).

`PRK = HMAC-SHA256(salt, secret)`. The step is what turns a secret of any
length -- including one with weak structure, such as a shared Diffie-Hellman
value -- into a uniformly distributed key of the hash's size, and it is the
half that fixes the security of the expansion below.

The result is not a key to use directly: it is the input of
hkdfExpand, which is where a context string separates one use from
another. hkdf runs both steps.

**Parameters**

- `salt` — the per-protocol random salt; an empty array is allowed (RFC 5869
§2.2 defines it as 32 zero bytes, which HMAC's own key padding produces), but
a random one is what keeps two deployments from deriving the same keys
- `secret` — the input key material, taken as UTF-8 bytes when it is a string

**Returns** — the 32-byte pseudo-random key

**Raises** — when `salt` is not an array of bytes, and when `secret` is neither a
string nor an array of bytes (`hash.hmacSha256` reports that one, since it is
the call that reads it)

**Since** 0.9.0

**See also**

- hkdfExpand, hkdf, deriveKey

**Example**

```oskl
let prk = std.security.hkdfExtract([], "a strong secret");
print(len(prk)); // 32
```

### `hkdfExpand(prk: array, info: any, length: int): array`

Expands a pseudo-random key into `length` bytes of key material with
HKDF-Expand (RFC 5869 §2.3).

`T(1) = HMAC(prk, info || 0x01)`, `T(i) = HMAC(prk, T(i-1) || info || i)`, and
the answer is the first `length` bytes of the concatenation. `info` is the
domain separator: two expansions of one `prk` under two different values are
independent keys, so the context belongs in it (`"app:session"`,
`"app:storage"`, the protocol version, the user id) and never a secret.

**Parameters**

- `prk` — the pseudo-random key from hkdfExtract, at least 32 bytes
- `info` — the context that separates this use from every other one, taken
as UTF-8 bytes when it is a string; may be empty
- `length` — how many key bytes to answer, 1 to 8160 (255 blocks of 32)

**Returns** — the derived key bytes

**Raises** — when `prk` is shorter than 32 bytes, when `length` is outside
1..8160, or when `info` is neither a string nor an array of bytes

**Since** 0.9.0

**See also**

- hkdfExtract, hkdf

**Example**

```oskl
let prk = std.security.hkdfExtract([], "a strong secret");
print(len(std.security.hkdfExpand(prk, "app:session", 32))); // 32
```

### `hkdf(secret: any, salt: array, info: any, length: int): array`

Derives `length` bytes of key material from a strong secret with HKDF-SHA256
(RFC 5869), the context in `info` separating one use from another.

This is the primitive for a secret that is already unpredictable -- a key,
a token, the output of a key exchange -- where deriveKey (PBKDF2) is
the one for a password: HKDF has no work factor, so a low-entropy input stays
cheap to brute-force and must not be passed here.

The salt may be empty and should not be: `newSalt(16)` costs nothing and
keeps two deployments from deriving the same keys from the same secret.

**Parameters**

- `secret` — the input key material, taken as UTF-8 bytes when it is a string
- `salt` — the per-protocol random salt, 0 bytes or more (`newSalt` produces 16)
- `info` — the context that separates this use from every other one, taken
as UTF-8 bytes when it is a string; empty when the protocol has one purpose
- `length` — how many key bytes to answer, 1 to 8160

**Returns** — the derived key bytes

**Raises** — when `length` is outside 1..8160, or when a value is neither a string
nor an array of bytes

**Since** 0.9.0

**See also**

- deriveKey, hkdfExtract, hkdfExpand, newSalt

**Example**

```oskl
let key = std.security.hkdf("a strong master secret", std.security.newSalt(16),
"app:session", 32);
print(len(key)); // 32
```

### `newSalt(length: int): array`

Returns a fresh random salt of `length` bytes.

A salt makes two equal passwords hash differently, which is what stops a
precomputed table from cracking the whole user table at once. It is not a
secret: store it beside the hash (the stored text `hashPassword` writes does
that for you) and never reuse one.

**Parameters**

- `length` — the number of bytes, at least 16

**Returns** — the random bytes

**Raises** — when `length` is below 16

**Since** 0.9.0

**See also**

- deriveKey

**Example**

```oskl
let salt = std.security.newSalt(16);
print(len(salt)); // 16
```

### `hashPassword(password: string, iterations: int): string`

Hashes a password for storage: a random salt, `iterations` of PBKDF2 and a
self-describing text.

`verifyPassword` reads everything it needs out of the answer, so the caller
stores one string and never keeps the salt or the count separately. Call it
once per password change, on the machine that serves the login, and store the
text as-is.

**Parameters**

- `password` — the password text
- `iterations` — the work factor, at least 1 (see the module comment for
what one iteration costs on each engine)

**Returns** — the stored form, `pbkdf2-sha256$<iterations>$<salt>$<digest>`

**Raises** — when `iterations` is not positive

**Since** 0.9.0

**See also**

- verifyPassword, deriveKey

**Example**

```oskl
let stored = std.security.hashPassword("correct horse battery staple", 1000);
print(stored.startsWith("pbkdf2-sha256$1000$")); // true
```

### `verifyPassword(password: string, stored: string): bool`

Checks a password against a stored hash, in time that does not depend on
where the two differ.

It is total: a stored value that is not a `pbkdf2-sha256` hash -- an empty
column, a row an attacker wrote, a hash from another algorithm -- answers
`false` instead of raising, so a login handler does not need a `pcall` and a
malformed row cannot take the process down.

The comparison is constantTimeEqual, so the number of iterations the
attacker can infer from timing is the only one the stored text already states.

**Parameters**

- `password` — the password text being checked
- `stored` — the value `hashPassword` produced (or another implementation's
PBKDF2-HMAC-SHA256 hash in the same form)

**Returns** — true when the password matches

**Since** 0.9.0

**See also**

- hashPassword, constantTimeEqual

**Example**

```oskl
let stored = "pbkdf2-sha256$16$MDEyMzQ1Njc4OWFiY2RlZg$e_xNIG-u35H7_Ug15qrmyQGKFarHPWX0owCkiM0XOpM";
print(std.security.verifyPassword("wrong", stored)); // false
```

### `hmacVerify(key: any, message: any, tag: any): bool`

Verifies a message authentication tag in constant time.

The safe way to check an HMAC: comparing the tag with `==` stops at the first
differing byte, so the time a rejection takes tells an attacker how many
leading bytes were correct, and repeated guesses walk the tag out one byte at
a time. The tag is the value `std.hash.hmacSha256` (or another HMAC-SHA256)
produced for the same key and message.

**Parameters**

- `key` — the shared key, a string or a byte array
- `message` — the message the tag covers, a string or a byte array
- `tag` — the tag to check, a string or a byte array

**Returns** — true when the tag is the one this key and message produce

**Since** 0.9.0

**See also**

- constantTimeEqual, fingerprint

**Example**

```oskl
let tag = std.hash.hmacSha256("key", "message");
print(std.security.hmacVerify("key", "message", tag)); // true
```

### `constantTimeEqual(left: any, right: any): bool`

Compares two byte strings (or two strings) without stopping at the first
difference.

Use it for a tag, a digest, a token or a session identifier: anything an
attacker can send a candidate for. It is std.hash.constantTimeEqual,
re-exported here beside the values it is meant for.

**Parameters**

- `left` — the first value, a string or a byte array
- `right` — the second value, a string or a byte array

**Returns** — true when both hold the same bytes in the same order

**Since** 0.9.0

**Example**

```oskl
print(std.security.constantTimeEqual("abc", "abd")); // false
```

### `fingerprint(key: any): string`

Returns a short, non-secret identifier for a key.

The value to log when an operator needs to tell two keys apart: sixteen
hexadecimal characters derived from the key's SHA-256, so it identifies the
key without revealing it and without the key being recoverable from it. Never
log the key itself, and never accept a fingerprint where the key belongs --
it is an identifier, not a credential.

**Parameters**

- `key` — the key material, a string or a byte array

**Returns** — 16 lowercase hexadecimal characters

**Since** 0.9.0

**Example**

```oskl
let id = std.security.fingerprint(std.crypto.bytes(32));
print(len(id)); // 16
```

