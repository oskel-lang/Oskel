# std.crypto.aes

Standard library: AES-256-GCM authenticated encryption (FIPS 197 for the
block cipher, NIST SP 800-38D for the mode).

Imported as `import std.crypto.aes;` (qualified: `std.crypto.aes.aesGcmSeal`).
It is a separate module from `std.crypto` on purpose: a program that only
needs random bytes or hex should not carry a block cipher, and the two have
nothing else in common.

The pair to use is `aesGcmSeal` and `aesGcmOpen`: the tag travels appended to
the ciphertext, so a caller cannot store one without the other. `aesGcmOpen`
verifies the tag before it decrypts a single byte and raises
`std.crypto.aes: authentication failed` when it does not match -- it never
returns partial or unauthenticated plaintext.

**The nonce is the one thing this API cannot check for you.** GCM breaks
catastrophically if one key encrypts two messages under the same nonce: an
attacker recovers the authentication key and can forge anything. A 12-byte
nonce is required (the size SP 800-38D calls the standard case, and the only
one implemented here, so the IV hashing path does not exist), and
`aesGcmSealRandom` draws that nonce from the operating system's CSPRNG and
returns it beside the ciphertext: use it unless you are counting nonces
yourself, and never reuse one.

AES-256 (fourteen rounds), the S-box and the GHASH multiplication are plain
Oskel over bytes, so the VM, `oskel build` and WebAssembly produce the same
ciphertext. The implementation is not constant-time -- the S-box is a table
lookup and GHASH multiplies bit by bit -- so it is the right tool for a
protocol over a network and not for an attacker who can measure this
process's cache behaviour. It is also not a streaming API: the whole message
is held in memory, which suits a token, a record or a frame, not a file.

## Functions

### `aesGcmSeal(key: any, nonce: any, plaintext: any, aad: any): array`

Seals `plaintext` under `key` and `nonce`, returning ciphertext ++ tag.

### `aesGcmOpen(key: any, nonce: any, sealed: any, aad: any): array`

Opens a sealed message, raising when the tag does not verify.

### `aesGcmSealRandom(key: any, plaintext: any, aad: any): map`

Seals with a random nonce; returns `{nonce, sealed}`.

