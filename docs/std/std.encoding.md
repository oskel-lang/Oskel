# std.encoding

Standard library: text encodings.

Imported as `import std.encoding;` (qualified: `std.encoding.base32Encode`),
`import std.encoding.*;` or `import { base32Encode } from std.encoding;`.

`base32Encode`/`base32Decode` are RFC 4648 base32 (padding on write,
accepted or omitted on read), `base85Encode`/`base85Decode` are Ascii85
(the btoa alphabet, with the `z` shortcut for four zero bytes), and
`punycodeEncode`/`punycodeDecode` are RFC 3492 over one label, which is
what turns a non-ASCII host name into its `xn--` form.

`std.bytes` owns hexadecimal and base64; this module adds the encodings it
does not carry. It is pure Oskel over strings and arrays, so the VM, a
native binary and WebAssembly agree byte for byte.

## Functions

### `base32Encode(data: array): string`

The RFC 4648 base32 text of `data`, with `=` padding.

### `base32Decode(text: string): array`

The bytes a base32 text stands for; padding is optional.

### `base85Encode(data: array): string`

The Ascii85 text of `data`.

### `base85Decode(text: string): array`

The bytes an Ascii85 text stands for; `<~`/`~>` are optional.

### `punycodeEncode(text: string): string`

The RFC 3492 punycode form of one label (`ñandú` -> `and-9ia`).

### `punycodeDecode(text: string): string`

The label a punycode text stands for.

