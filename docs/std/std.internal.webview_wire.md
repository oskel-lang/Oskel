# std.internal.webview_wire

Internal standard library: the binary channel between a program and the
script in its `WebView`.

The bridge does not carry JSON. A value crosses as one tag byte per value
over the runtime's own type set, so what arrives is the value that left: a
`double` keeps every bit, an `int` is eight bytes and not a decimal string,
and a map is a count and its entries and not a parser's opinion about
whitespace. The host decodes the same bytes. A toolkit may still move data
between its own layers as JSON, a `GVariant` or an `NSDictionary` -- that is
how WebKit and WebView2 are built -- but it is not this module's contract.

`Value` cannot cross an `extern "C"` boundary: it is the VM's in-process
representation and the three engines do not share one. The message is a
`std.mem.Buffer` of bytes, which every engine can build and read, so the
contract is the same in the VM, a compiled image and a module.

## The format

A message is a version byte followed by one value:

    0x01                    version
    <tag> [payload]         one value

The tags are the constants below. `nil`, `false` and `true` are a tag alone;
an `int` is eight bytes, two's complement, big-endian, under one of two tags
(see below); `double` is an IEEE-754 binary64, big-endian; `string` is a
`u32` byte length and that many UTF-8 bytes; `array` is a `u32` count and
that many values; `map` is a `u32` count and that many key/value pairs, each
key a string value. Every length and count is big-endian, and a map's keys
are written in sorted order, so one value has exactly one encoding.

    1 "hi"         01 05 00000002 6869
    [1, nil]       01 06 00000002 03 0000000000000001 00
    {"a": true}    01 07 00000001 05 00000001 61 02

## What a round trip keeps, and what it does not

  - `nil`, `bool`, `int`, `double`, `string`, `array` and `map` come back
    identical, to the bit.
  - A `float` travels as a `double`, because Oskel holds one as a widened
    binary64 anyway: the value is exact and the declared type is not, so
    `type()` answers `double` after a round trip.
  - A class instance travels as a plain map: a map is what it is at run
    time, and the class name is a header the wire does not carry.
  - A `function`, `ptr`, `cstring`, `range` or `error` is not transportable.
    `encode` refuses it by name instead of inventing a shape for it.

## The two integer tags

A JavaScript number is a binary64, so it represents every integer up to 2^53
exactly and no integer past it. Rather than let the host round a value it
cannot hold, the wire says which case it is carrying:

  - `kTagInt` (3) is an `int` whose magnitude is at most `kMaxSafeInt`
    (2^53). The host hands it over as a JavaScript `Number`, exactly.
  - `kTagBigInt` (8) is any other `int`. The host hands it over as a
    `BigInt` (or, on a host without one, as the decimal text), never as a
    `Number` that would round it.

The payload is the same eight bytes either way, and the decoder accepts both
under either tag -- the distinction is advice to the host, not a second
encoding of the value, so a reader never has to guess what a sender meant.
Oskel itself has no such limit: an `int` is 64 bits in all three engines, so
a round trip inside Oskel keeps every one of them.

Decoding is total: `tryDecode` answers `{ok, value, error}` and never raises,
and `decode` raises `webview.wire: ...` with the byte offset. A truncated
message, an unknown tag, a length that runs past the buffer, a non-string map
key and nesting deeper than `kMaxDepth` are all errors.

## Functions

### `encode(value: any): mem.Buffer`

Encodes one value into a new `Buffer`, which the caller closes. A value that
is not transportable raises `webview.wire: ...` by name.

### `decode(reader: mem.Reader): any`

Decodes one message from `reader`, raising `webview.wire: ...` with the byte
offset when it is malformed. The message starts at the cursor, so a caller
that carries several in one buffer keeps reading from where the last one
ended.

### `tryDecode(reader: mem.Reader): map`

Returns `{ok, value, error}` instead of raising on a malformed message. The
message starts at the reader's cursor and the cursor is left after it.

## Constants and variables

### `kVersion`

const

The wire version this module writes and the only one it reads.

### `kTagNil`

const

The tag of `nil`.

### `kTagFalse`

const

The tag of `false`.

### `kTagTrue`

const

The tag of `true`.

### `kTagInt`

const

The tag of an `int` a JavaScript number represents exactly: eight bytes.

### `kTagDouble`

const

The tag of a `double`: an IEEE-754 binary64, big-endian.

### `kTagString`

const

The tag of a `string`: a `u32` byte length, then that many UTF-8 bytes.

### `kTagArray`

const

The tag of an `array`: a `u32` count, then that many values.

### `kTagMap`

const

The tag of a `map`: a `u32` count, then that many key/value pairs.

### `kTagBigInt`

const

The tag of an `int` past what a JavaScript number represents exactly: eight
bytes, and the host must not narrow it to a `Number`.

### `kMaxSafeInt`

const

The largest `int` a JavaScript number represents exactly (2^53). Above it the
wire uses `kTagBigInt`.

### `kMaxDepth`

const

The deepest nesting `encode` writes and `decode` accepts.

