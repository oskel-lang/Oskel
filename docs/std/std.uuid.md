# std.uuid

Standard library: UUIDs.

Imported as `import std.uuid;` (qualified: `std.uuid.v4`),
`import std.uuid.*;` (unqualified: `v4`), `import std.uuid as uuid;` or
`import { v4, v5 } from std.uuid;`.

A UUID is the canonical 36-character lowercase string
`xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx`, so no new runtime type is added and
the value composes with maps, JSON and the file system. `parse` accepts the
canonical form in either case, the 32-digit form without hyphens, a value in
braces and the `urn:uuid:` form, and always returns the 16 bytes; `format`
goes back to the canonical lowercase text.

`v4` draws its sixteen bytes from the operating system's CSPRNG
(`randomBytes`), so the identifier is unpredictable and does **not** follow
`seed(n)`: a seeded stream is reproducible by anyone who knows the seed, and
a UUID serves as a capability at least as often as it serves as a name.
`v4FromBytes` builds a version 4 UUID from sixteen bytes the caller already
has, which is what a fixture needs to pin a fixed text, and `v5` is the
deterministic form by design -- the SHA-1 of the namespace bytes followed by
the name bytes -- so reach for it when the value must be reproducible from its
input. `v3` (MD5) and `v1` (time and MAC address) are not provided.

The module is plain Oskel over the portable primitive surface, so it behaves
identically on the development VM, under `oskel build` and on WebAssembly.

## Functions

### `tryParse(text: any): map`

Returns `{ok, value, error}` instead of raising on malformed text.

### `parse(text: any): array`

Parses a UUID into its 16 bytes.

### `isValid(text: any): bool`

True when `text` is a UUID in the canonical form.

### `format(bytes: array): string`

Formats 16 bytes as the canonical `8-4-4-4-12` text.

### `normalize(text: any): string`

Returns the canonical lower-case text of a UUID.

### `nilUuid(): string`

Returns the all-zero UUID text.

### `isNil(text: any): bool`

True for the all-zero UUID.

### `version(text: any): int`

Returns the version nibble of a UUID, or `0` for the nil UUID.

### `variant(text: any): string`

Returns the variant name of a UUID (`rfc4122`, `ncs`, `microsoft`, `future`).

### `compare(left: any, right: any): int`

Returns `-1`, `0` or `1` for the byte order of two UUIDs.

### `v4(): string`

Generates a random (version 4) UUID from the operating system's CSPRNG.

### `v4FromBytes(bytes: array): string`

Builds a version 4 UUID from sixteen bytes of the caller's choosing.

Use it when the bytes come from somewhere else -- a database row, a protocol
that hands over sixteen raw bytes, a fixture that needs a fixed text -- and
`v4` when a fresh unpredictable identifier is what is wanted. The version and
variant bits are set, so the result is a valid v4 UUID whatever the input
holds.

### `v5(namespace: any, name: any): string`

Generates a name-based (version 5) UUID from a namespace and a name.

## Constants and variables

### `NAMESPACE_DNS`

const

The RFC 4122 DNS namespace.

### `NAMESPACE_URL`

const

The RFC 4122 URL namespace.

### `NAMESPACE_OID`

const

The RFC 4122 OID namespace.

### `NAMESPACE_X500`

const

The RFC 4122 X.500 namespace.

