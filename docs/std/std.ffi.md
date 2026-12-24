# std.ffi

Standard library: the dynamic FFI surface.

`import std.ffi;` (qualified: `std.ffi.open`), `import std.ffi.*;`
(unqualified: `open`), `import std.ffi as ffi;` or
`import { open, resolve } from std.ffi;`.

The three builtins are the primitive (language.md §12.8.4): `dlopen` returns
an opaque library handle, `dlsym` an address and `cfn` a callable bound to a C
prototype. This module names those steps and gives the two failure policies
one home: the plain form raises the builtin's runtime error (naming the
library, the symbol or the signature, so `pcall` can recover), and the
`*OrNil` form answers `nil` so a probe costs no `pcall` at the call site.

  import std.ffi;

  let libm = ffi.open("libm.so.6");
  let cos = ffi.resolve(libm, "cos", "double(double)");
  print(cos(0.0));                            // 1

  // The process's own symbols need no library name.
  let strlen = ffi.resolve(ffi.process(), "strlen", "size_t(cstring)");
  print(strlen("hello"));                     // 5

  if (ffi.has(libm, "pow")) { ... }

The signature is the same C prototype an `extern "C"` declaration spells
(`"double(double,double)"`, `"(int)"` for a `void` return, `"int(void)"` for
no parameters, a trailing `...` for a C variadic), and the call goes through
the same marshalling, so a dynamic call is not a second, weaker ABI.

A **hosted** native image backs all three builtins: `dlopen`/`dlsym` reach
the host's loader and `cfn` binds an address to a prototype the compiler saw
as a literal, so `open`, `symbol`, `has`, `bind`, `bindNamed` and `resolve`
work there too (Linux, macOS x86-64 and Windows). The signature `bind` takes
is a parameter here, but its literal is still in the program's constant pool,
which is what the compiled image matches at run time. A prototype computed
entirely at run time -- concatenated from pieces -- has no thunk, and the call
fails with a message pointing at `extern "C"`. A freestanding image and
WebAssembly reject all three names, because their C symbols are link-time
relocations — exactly what an `extern "C"` block produces (BACKLOG §6 item
46).

A library is never unloaded: a bound function keeps its code mapped for the
life of the process, so there is no `close` here. C's `dlclose` would leave
every callable that came from it pointing at unmapped code.

On Windows only an *exported* symbol of a loaded module can be found, so
`process()` walks the process image, `kernel32.dll`, the CRT and every loaded
module; a name the CRT keeps internal has no export to resolve, and the C89
spelling of the same function usually works where the C99 one does not
(`sprintf` for `snprintf`).

## Functions

### `process(): ptr`

Returns a handle to the running process, for symbols the host exports.

### `open(path: string): ptr`

Loads the shared library at `path`; a failure raises.

### `openOrNil(path: string): ptr?`

Loads the shared library at `path`, or returns `nil` when it cannot.

### `has(lib: ptr, name: string): bool`

True when the library exports `name`.

### `symbol(lib: ptr, name: string): ptr`

Returns the address of `name`; a missing symbol raises.

### `symbolOrNil(lib: ptr, name: string): ptr?`

Returns the address of `name`, or `nil` when it is missing.

### `bind(addr: ptr, signature: string): function`

Builds a callable from an address and a C signature.

### `bindNamed(addr: ptr, name: string, signature: string): function`

Like `bind`, naming the function in error messages.

### `resolve(lib: ptr, name: string, signature: string): function`

Looks `name` up in `lib` and binds it with `signature`.

### `isNull(value: ptr?): bool`

True when a pointer handle is null or `nil`.

### `address(value: ptr): int`

Returns the numeric address behind a `ptr`.

### `pointer(value: int): ptr?`

Wraps an address as a `ptr`, or `nil` for zero.

### `source(value: cstring): ptr?`

Returns the C allocation a returned `cstring` was copied from, or `nil`.

