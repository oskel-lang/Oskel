# std.mem

Standard library: safe memory buffers over the FFI handle.

`ptr`/`cstring` stay opaque: a program passes them to a native and gets them
back, but never dereferences an arbitrary address. This module adds the
ergonomic layer on top:

  import std.mem;

  let b = mem.Buffer(16);          // owns 16 zero bytes
  defer { b.close(); }
  b.setU32BE(0, 0x4F534B45);
  print(b.u32BE(0));               // 1330858821

`Buffer` owns a `buffer(n)` handle, `Span` is a non-owning view over a
`Buffer` (no copy and no pointer arithmetic) and `CString` wraps a C string.
`Reader` and `Writer` are forward cursors over either view, and the float
accessors read and write IEEE-754 binary32/binary64 patterns. Every access is
bounds-checked and every accessor names its endianness. The module is pure
Oskel over the portable primitive surface, so the VM, `oskel build` and
WebAssembly agree by construction.

A raw pointer returned by C cannot be wrapped: the VM has no way to
dereference an opaque token while the AOT backend does, so allowing it would
break parity and safety. Pass an owned `Buffer` as an out-parameter, or copy
a NUL-terminated string through `CString`.

## Classes

### `Span`

A non-owning view over a `Buffer`. Create one with `Buffer.slice`.

**Methods**

#### `init(owner: Buffer, start: int, size: int)`

Creates a view of `size` bytes of `owner` starting at `start`.

#### `length(): int`

Returns the size of the view in bytes.

#### `isClosed(): bool`

True when the owning buffer has been closed.

#### `at(index: int): int`

Returns the byte at `index` inside the view.

#### `setAt(index: int, value: int): void`

Stores `value` at `index` inside the view.

#### `buffer(): Buffer`

Returns the owning `Buffer`.

#### `ptr(): ptr`

Returns a borrowed `ptr` to the first byte of the view.

#### `slice(start: int, end: int): Span`

Returns a narrower view.

#### `bytes(): array`

A copy of the bytes in this view, composable with `std.bytes`.

#### `copy(): Buffer`

A new owned `Buffer` with the bytes of this view.

#### `f32BE(index: int): float`

Reads an IEEE-754 binary32, big-endian at `index`.

#### `f32LE(index: int): float`

IEEE-754 binary32, widened to the language's `float`. The bytes are read
and written through the integer accessors, so the host's byte order never
matters.

#### `f64BE(index: int): double`

Reads an IEEE-754 binary64, big-endian at `index`.

#### `f64LE(index: int): double`

Reads an IEEE-754 binary64, little-endian at `index`.

#### `fill(value: int): void`

Writes `value` into every byte of this view.

#### `i16BE(index: int): int`

Reads a signed 16-bit integer, big-endian at `index`.

#### `i16LE(index: int): int`

Reads a signed 16-bit integer, little-endian at `index`.

#### `i32BE(index: int): int`

Reads a signed 32-bit integer, big-endian at `index`.

#### `i32LE(index: int): int`

Reads a signed 32-bit integer, little-endian at `index`.

#### `i64BE(index: int): int`

Reads a signed 64-bit integer, big-endian at `index`.

#### `i64LE(index: int): int`

The 64-bit pattern is already the signed value, so the unsigned read is
the signed read.

#### `i8(index: int): int`

Reads a signed 8-bit integer at `index`.

#### `setF32BE(index: int, value: double): void`

Writes an IEEE-754 binary32, big-endian at `index`.

#### `setF32LE(index: int, value: double): void`

Writes an IEEE-754 binary32, little-endian at `index`.

#### `setF64BE(index: int, value: double): void`

Writes an IEEE-754 binary64, big-endian at `index`.

#### `setF64LE(index: int, value: double): void`

Writes an IEEE-754 binary64, little-endian at `index`.

#### `setI16BE(index: int, value: int): void`

Writes a signed 16-bit integer, big-endian at `index`.

#### `setI16LE(index: int, value: int): void`

Writes a signed 16-bit integer, little-endian at `index`.

#### `setI32BE(index: int, value: int): void`

Writes a signed 32-bit integer, big-endian at `index`.

#### `setI32LE(index: int, value: int): void`

Writes a signed 32-bit integer, little-endian at `index`.

#### `setI64BE(index: int, value: int): void`

Writes a signed 64-bit integer, big-endian at `index`.

#### `setI64LE(index: int, value: int): void`

A signed 64-bit value already has its two's-complement bytes, so the
unsigned writer is the signed writer.

#### `setI8(index: int, value: int): void`

Writes a signed 8-bit integer at `index`.

#### `setU16BE(index: int, value: int): void`

Writes an unsigned 16-bit integer, big-endian at `index`.

#### `setU16LE(index: int, value: int): void`

Writes an unsigned 16-bit integer, little-endian at `index`.

#### `setU32BE(index: int, value: int): void`

Writes an unsigned 32-bit integer, big-endian at `index`.

#### `setU32LE(index: int, value: int): void`

Writes an unsigned 32-bit integer, little-endian at `index`.

#### `setU64BE(index: int, value: int): void`

Writes an unsigned 64-bit integer, big-endian at `index`.

#### `setU64LE(index: int, value: int): void`

Writes an unsigned 64-bit integer, little-endian at `index`.

#### `setU8(index: int, value: int): void`

Writes an unsigned 8-bit integer at `index`.

#### `toString(): string`

Decodes the view as UTF-8. For raw bytes use `bytes()`.

#### `u16BE(index: int): int`

Reads an unsigned 16-bit integer, big-endian at `index`.

#### `u16LE(index: int): int`

Reads an unsigned 16-bit integer, little-endian at `index`.

#### `u32BE(index: int): int`

Reads an unsigned 32-bit integer, big-endian at `index`.

#### `u32LE(index: int): int`

Reads an unsigned 32-bit integer, little-endian at `index`.

#### `u64BE(index: int): int`

Reads an unsigned 64-bit integer, big-endian at `index`.

#### `u64LE(index: int): int`

A 64-bit value above 2^63-1 is the corresponding negative `int`, because
every Oskel integer is a signed 64-bit value.

#### `u8(index: int): int`

Reads an unsigned 8-bit integer at `index`.

### `Reader`

A forward cursor over a `Buffer` or `Span`.

let r = Reader(buffer);
let tag = r.readU32BE();
let name = r.readString(r.readU8());

Reads advance `position` by their width. The underlying view stays
bounds-checked, so a read past the end raises the view's own error.

**Methods**

#### `init(view: ByteView)`

Creates a cursor at the start of `view`.

#### `position(): int`

Returns the cursor position.

#### `remaining(): int`

Returns how many bytes are left.

#### `isAtEnd(): bool`

True when the cursor is at the end.

#### `seek(position: int): void`

Moves the cursor to `position`.

#### `skip(count: int): void`

Advances the cursor by `count` bytes.

#### `readU8(): int`

Reads an unsigned 8-bit integer and advances the cursor.

#### `readU16LE(): int`

Reads an unsigned 16-bit little-endian integer and advances the cursor.

#### `readU16BE(): int`

Reads an unsigned 16-bit big-endian integer and advances the cursor.

#### `readU32LE(): int`

Reads an unsigned 32-bit little-endian integer and advances the cursor.

#### `readU32BE(): int`

Reads an unsigned 32-bit big-endian integer and advances the cursor.

#### `readU64LE(): int`

Reads an unsigned 64-bit little-endian integer and advances the cursor.

#### `readU64BE(): int`

Reads an unsigned 64-bit big-endian integer and advances the cursor.

#### `readI8(): int`

Reads a signed 8-bit integer and advances the cursor.

#### `readI16LE(): int`

Reads a signed 16-bit little-endian integer and advances the cursor.

#### `readI16BE(): int`

Reads a signed 16-bit big-endian integer and advances the cursor.

#### `readI32LE(): int`

Reads a signed 32-bit little-endian integer and advances the cursor.

#### `readI32BE(): int`

Reads a signed 32-bit big-endian integer and advances the cursor.

#### `readI64LE(): int`

Reads a signed 64-bit little-endian integer and advances the cursor.

#### `readI64BE(): int`

Reads a signed 64-bit big-endian integer and advances the cursor.

#### `readF32LE(): float`

Reads a 32-bit-bit little-endian float integer and advances the cursor.

#### `readF32BE(): float`

Reads a 32-bit-bit big-endian float integer and advances the cursor.

#### `readF64LE(): double`

Reads a 64-bit-bit little-endian float integer and advances the cursor.

#### `readF64BE(): double`

Reads a 64-bit-bit big-endian float integer and advances the cursor.

#### `readBytes(count: int): array`

Reads `count` bytes and advances.

#### `readString(count: int): string`

Reads `count` bytes and decodes them as UTF-8.

#### `readRemaining(): array`

Reads everything left and advances to the end.

### `Writer`

A forward cursor that writes into a `Buffer` or `Span`.

let w = Writer(buffer);
w.writeU8(3);
w.writeString("osl");

Writes advance `position` by their width and never resize the view; running
out of room raises the view's bounds error.

**Methods**

#### `init(view: ByteView)`

Creates a cursor at the start of `view`.

#### `position(): int`

Returns the cursor position.

#### `remaining(): int`

Returns how many bytes are left.

#### `isAtEnd(): bool`

True when the cursor is at the end.

#### `seek(position: int): void`

Moves the cursor to `position`.

#### `skip(count: int): void`

Advances the cursor by `count` bytes.

#### `writeU8(value: int): void`

Writes an unsigned 8-bit integer and advances the cursor.

#### `writeU16LE(value: int): void`

Writes an unsigned 16-bit little-endian integer and advances the cursor.

#### `writeU16BE(value: int): void`

Writes an unsigned 16-bit big-endian integer and advances the cursor.

#### `writeU32LE(value: int): void`

Writes an unsigned 32-bit little-endian integer and advances the cursor.

#### `writeU32BE(value: int): void`

Writes an unsigned 32-bit big-endian integer and advances the cursor.

#### `writeU64LE(value: int): void`

Writes an unsigned 64-bit little-endian integer and advances the cursor.

#### `writeU64BE(value: int): void`

Writes an unsigned 64-bit big-endian integer and advances the cursor.

#### `writeI8(value: int): void`

Writes a signed 8-bit integer and advances the cursor.

#### `writeI16LE(value: int): void`

Writes a signed 16-bit little-endian integer and advances the cursor.

#### `writeI16BE(value: int): void`

Writes a signed 16-bit big-endian integer and advances the cursor.

#### `writeI32LE(value: int): void`

Writes a signed 32-bit little-endian integer and advances the cursor.

#### `writeI32BE(value: int): void`

Writes a signed 32-bit big-endian integer and advances the cursor.

#### `writeI64LE(value: int): void`

Writes a signed 64-bit little-endian integer and advances the cursor.

#### `writeI64BE(value: int): void`

Writes a signed 64-bit big-endian integer and advances the cursor.

#### `writeF32LE(value: double): void`

Writes a 32-bit-bit little-endian float integer and advances the cursor.

#### `writeF32BE(value: double): void`

Writes a 32-bit-bit big-endian float integer and advances the cursor.

#### `writeF64LE(value: double): void`

Writes a 64-bit-bit little-endian float integer and advances the cursor.

#### `writeF64BE(value: double): void`

Writes a 64-bit-bit big-endian float integer and advances the cursor.

#### `writeBytes(values: array): void`

Writes every byte of `values` and advances.

#### `writeString(text: string): void`

Writes the UTF-8 bytes of `text` and advances.

### `Buffer`

An owned, fixed-size byte buffer.

let b = Buffer(4);
defer { b.close(); }
b.setU16BE(0, 0x1234);
print(b.u16BE(0));   // 4660

**Methods**

#### `init(size: int)`

Allocates `size` zeroed bytes.

#### `length(): int`

Returns the size in bytes.

#### `isClosed(): bool`

True after `close`.

#### `at(index: int): int`

Returns the byte at `index`.

#### `setAt(index: int, value: int): void`

Stores `value` at `index`; a value outside `0..255` raises.

#### `ptr(): ptr`

Returns a borrowed `ptr` to the first byte.

#### `ptrAt(index: int): ptr`

Returns a borrowed `ptr` to the byte at `index`.

#### `slice(start: int, end: int): Span`

Returns a `Span` over `[start, end)`.

#### `copyFrom(source: Span, offset: int): void`

Copies `source` into the buffer at `offset`.

#### `close(): void`

Releases the storage; calling it twice is harmless.

#### `bytes(): array`

A copy of the bytes in this view, composable with `std.bytes`.

#### `copy(): Buffer`

A new owned `Buffer` with the bytes of this view.

#### `f32BE(index: int): float`

Reads an IEEE-754 binary32, big-endian at `index`.

#### `f32LE(index: int): float`

IEEE-754 binary32, widened to the language's `float`. The bytes are read
and written through the integer accessors, so the host's byte order never
matters.

#### `f64BE(index: int): double`

Reads an IEEE-754 binary64, big-endian at `index`.

#### `f64LE(index: int): double`

Reads an IEEE-754 binary64, little-endian at `index`.

#### `fill(value: int): void`

Writes `value` into every byte of this view.

#### `i16BE(index: int): int`

Reads a signed 16-bit integer, big-endian at `index`.

#### `i16LE(index: int): int`

Reads a signed 16-bit integer, little-endian at `index`.

#### `i32BE(index: int): int`

Reads a signed 32-bit integer, big-endian at `index`.

#### `i32LE(index: int): int`

Reads a signed 32-bit integer, little-endian at `index`.

#### `i64BE(index: int): int`

Reads a signed 64-bit integer, big-endian at `index`.

#### `i64LE(index: int): int`

The 64-bit pattern is already the signed value, so the unsigned read is
the signed read.

#### `i8(index: int): int`

Reads a signed 8-bit integer at `index`.

#### `setF32BE(index: int, value: double): void`

Writes an IEEE-754 binary32, big-endian at `index`.

#### `setF32LE(index: int, value: double): void`

Writes an IEEE-754 binary32, little-endian at `index`.

#### `setF64BE(index: int, value: double): void`

Writes an IEEE-754 binary64, big-endian at `index`.

#### `setF64LE(index: int, value: double): void`

Writes an IEEE-754 binary64, little-endian at `index`.

#### `setI16BE(index: int, value: int): void`

Writes a signed 16-bit integer, big-endian at `index`.

#### `setI16LE(index: int, value: int): void`

Writes a signed 16-bit integer, little-endian at `index`.

#### `setI32BE(index: int, value: int): void`

Writes a signed 32-bit integer, big-endian at `index`.

#### `setI32LE(index: int, value: int): void`

Writes a signed 32-bit integer, little-endian at `index`.

#### `setI64BE(index: int, value: int): void`

Writes a signed 64-bit integer, big-endian at `index`.

#### `setI64LE(index: int, value: int): void`

A signed 64-bit value already has its two's-complement bytes, so the
unsigned writer is the signed writer.

#### `setI8(index: int, value: int): void`

Writes a signed 8-bit integer at `index`.

#### `setU16BE(index: int, value: int): void`

Writes an unsigned 16-bit integer, big-endian at `index`.

#### `setU16LE(index: int, value: int): void`

Writes an unsigned 16-bit integer, little-endian at `index`.

#### `setU32BE(index: int, value: int): void`

Writes an unsigned 32-bit integer, big-endian at `index`.

#### `setU32LE(index: int, value: int): void`

Writes an unsigned 32-bit integer, little-endian at `index`.

#### `setU64BE(index: int, value: int): void`

Writes an unsigned 64-bit integer, big-endian at `index`.

#### `setU64LE(index: int, value: int): void`

Writes an unsigned 64-bit integer, little-endian at `index`.

#### `setU8(index: int, value: int): void`

Writes an unsigned 8-bit integer at `index`.

#### `toString(): string`

Decodes the view as UTF-8. For raw bytes use `bytes()`.

#### `u16BE(index: int): int`

Reads an unsigned 16-bit integer, big-endian at `index`.

#### `u16LE(index: int): int`

Reads an unsigned 16-bit integer, little-endian at `index`.

#### `u32BE(index: int): int`

Reads an unsigned 32-bit integer, big-endian at `index`.

#### `u32LE(index: int): int`

Reads an unsigned 32-bit integer, little-endian at `index`.

#### `u64BE(index: int): int`

Reads an unsigned 64-bit integer, big-endian at `index`.

#### `u64LE(index: int): int`

A 64-bit value above 2^63-1 is the corresponding negative `int`, because
every Oskel integer is a signed 64-bit value.

#### `u8(index: int): int`

Reads an unsigned 8-bit integer at `index`.

### `CString`

A NUL-terminated C string with a known length.

let name = CString("oskel");
defer { name.close(); }
print(name.toString(), name.length());

`CString(text)` owns a fresh copy. `CString(value)` where `value` is already
a `cstring` borrows it; use `cstringOwn` to take ownership.

**Methods**

#### `init(value: any)`

Wraps `value`; the runtime decides whether it borrows or copies.

#### `length(): int`

Returns the byte length, excluding the NUL.

#### `isClosed(): bool`

True after `close`.

#### `at(index: int): int`

Returns the byte at `index`.

#### `bytes(): array`

Returns the bytes, excluding the NUL.

#### `toString(): string`

Decodes the bytes as UTF-8.

#### `ptr(): cstring`

Returns the underlying `cstring`.

#### `close(): void`

Releases an owned copy; calling it twice is harmless.

## Interfaces

### `ByteView`

A view over a byte buffer: typed reads and writes plus the bulk helpers.

**Methods**

#### `length(): int`

#### `at(index: int): int`

#### `setAt(index: int, value: int)`

#### `u8(index: int): int`

Reads an unsigned 8-bit integer at `index`.

#### `u16LE(index: int): int`

Reads an unsigned 16-bit integer, little-endian at `index`.

#### `u16BE(index: int): int`

Reads an unsigned 16-bit integer, big-endian at `index`.

#### `u32LE(index: int): int`

Reads an unsigned 32-bit integer, little-endian at `index`.

#### `u32BE(index: int): int`

Reads an unsigned 32-bit integer, big-endian at `index`.

#### `u64LE(index: int): int`

A 64-bit value above 2^63-1 is the corresponding negative `int`, because
every Oskel integer is a signed 64-bit value.

#### `u64BE(index: int): int`

Reads an unsigned 64-bit integer, big-endian at `index`.

#### `i8(index: int): int`

Reads a signed 8-bit integer at `index`.

#### `i16LE(index: int): int`

Reads a signed 16-bit integer, little-endian at `index`.

#### `i16BE(index: int): int`

Reads a signed 16-bit integer, big-endian at `index`.

#### `i32LE(index: int): int`

Reads a signed 32-bit integer, little-endian at `index`.

#### `i32BE(index: int): int`

Reads a signed 32-bit integer, big-endian at `index`.

#### `i64LE(index: int): int`

The 64-bit pattern is already the signed value, so the unsigned read is
the signed read.

#### `i64BE(index: int): int`

Reads a signed 64-bit integer, big-endian at `index`.

#### `setU8(index: int, value: int): void`

Writes an unsigned 8-bit integer at `index`.

#### `setU16LE(index: int, value: int): void`

Writes an unsigned 16-bit integer, little-endian at `index`.

#### `setU16BE(index: int, value: int): void`

Writes an unsigned 16-bit integer, big-endian at `index`.

#### `setU32LE(index: int, value: int): void`

Writes an unsigned 32-bit integer, little-endian at `index`.

#### `setU32BE(index: int, value: int): void`

Writes an unsigned 32-bit integer, big-endian at `index`.

#### `setU64LE(index: int, value: int): void`

Writes an unsigned 64-bit integer, little-endian at `index`.

#### `setU64BE(index: int, value: int): void`

Writes an unsigned 64-bit integer, big-endian at `index`.

#### `setI8(index: int, value: int): void`

Writes a signed 8-bit integer at `index`.

#### `setI16LE(index: int, value: int): void`

Writes a signed 16-bit integer, little-endian at `index`.

#### `setI16BE(index: int, value: int): void`

Writes a signed 16-bit integer, big-endian at `index`.

#### `setI32LE(index: int, value: int): void`

Writes a signed 32-bit integer, little-endian at `index`.

#### `setI32BE(index: int, value: int): void`

Writes a signed 32-bit integer, big-endian at `index`.

#### `setI64LE(index: int, value: int): void`

A signed 64-bit value already has its two's-complement bytes, so the
unsigned writer is the signed writer.

#### `setI64BE(index: int, value: int): void`

Writes a signed 64-bit integer, big-endian at `index`.

#### `f32LE(index: int): float`

IEEE-754 binary32, widened to the language's `float`. The bytes are read
and written through the integer accessors, so the host's byte order never
matters.

#### `f32BE(index: int): float`

Reads an IEEE-754 binary32, big-endian at `index`.

#### `f64LE(index: int): double`

Reads an IEEE-754 binary64, little-endian at `index`.

#### `f64BE(index: int): double`

Reads an IEEE-754 binary64, big-endian at `index`.

#### `setF32LE(index: int, value: double): void`

Writes an IEEE-754 binary32, little-endian at `index`.

#### `setF32BE(index: int, value: double): void`

Writes an IEEE-754 binary32, big-endian at `index`.

#### `setF64LE(index: int, value: double): void`

Writes an IEEE-754 binary64, little-endian at `index`.

#### `setF64BE(index: int, value: double): void`

Writes an IEEE-754 binary64, big-endian at `index`.

#### `bytes(): array`

A copy of the bytes in this view, composable with `std.bytes`.

#### `toString(): string`

Decodes the view as UTF-8. For raw bytes use `bytes()`.

#### `copy(): Buffer`

A new owned `Buffer` with the bytes of this view.

#### `fill(value: int): void`

Writes `value` into every byte of this view.

## Functions

### `fromString(text: string): Buffer`

Copies `text` into a new `Buffer`.

### `fromBytes(bytes: array): Buffer`

Copies `bytes` into a new `Buffer`.

### `fromCString(value: cstring): Buffer`

Copies a NUL-terminated C string into a `Buffer`.

### `cstringView(value: cstring): CString`

Wraps `value` without taking ownership.

### `cstringOwn(value: cstring): CString`

Takes ownership of `value`.

### `scoped(body: fn(): any): any`

Runs `body` and releases the arena memory it allocated when it returns a scalar.

### `cstringFromBuffer(value: Buffer): CString`

Returns a `CString` over the buffer bytes, NUL-terminated.

