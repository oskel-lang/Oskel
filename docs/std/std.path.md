# std.path

Standard library: filesystem paths.

Imported as `import std.path;` (qualified: `std.path.join`),
`import std.path.*;` (unqualified: `join`), `import std.path as p;` or
`import { join, basename } from std.path;`.

A path is an ordinary string, not a new type: the result of `join` feeds
`readFile`/`writeFile`/`fileExists` directly, and a path nests in a
collection, compares and interpolates like any other string. Keeping it a
string is what lets this module compose with the file builtins without a
wrapper to unwrap.

The separator is `/` on every platform. Windows accepts `/` in every API
this language reaches (the file builtins and the C runtime both do), so a
single separator keeps the module deterministic and portable; a Windows path
that already uses `\` is normalised to `/` on the way in (see `toSlashes`).

The module is pure Oskel over the portable primitive surface (indexing,
slicing, `len`, `ord`/`chr`, `str`, `panic`, `for ... in`, closures and
`push`), so it behaves identically on the development VM, under `oskel build`
and on WebAssembly. It avoids the string methods (`.split`, `.join`, ...)
that would build intermediate arrays, and the `pcall` builtin it does not
need.

Deviations from POSIX `posixpath`, all deliberate:
  - `basename("a/b/")` is `"b"`, not `""`: a trailing separator is ignored,
    which is what Rust's `Path::file_name` does and what a caller expects.
    `dirname` follows the same rule, so the two stay inverse.
  - `dirname("a")` is `"."`, not `""`: the parent of a bare name is the
    current directory.
  - `join("a", "/b")` is `"a/b"`, not `"/b"`: a separator between parts
    collapses instead of discarding the parts before it. Building a path
    from pieces never silently drops one.
  - On Windows a drive path (`C:/a`) is absolute and `C:` is its root, so
    `isAbsolute`, `dirname` and `normalize` agree with the file builtins
    there. A bare `C:` is drive-relative and has no root.
`normalize` and `relative` match `posixpath.normpath`/`relpath` exactly.

## Functions

### `toSlashes(p: string): string`

Returns `p` with every `\` replaced by `/`, so a Windows path compares like a POSIX one.

### `join(rest...: string): string`

Joins the arguments with `/`, collapsing duplicate separators.

### `basename(p: string): string`

Returns the last segment of `p` (the file or directory name).

### `dirname(p: string): string`

Returns `p` without its last segment (`"."` when there is none).

### `extension(p: string): string`

Returns the extension of the last segment, including the dot (`""` when absent).

### `stem(p: string): string`

Returns the last segment without its extension.

### `withExtension(p: string, ext: string): string`

Returns `p` with its extension replaced by `ext` (an empty `ext` removes it).

### `withBasename(p: string, name: string): string`

Returns `p` with its last segment replaced by `name`.

### `split(p: string): array`

Returns the segments of `p` as an array.

### `isAbsolute(p: string): bool`

True when `p` is absolute (`/x`, or a drive letter on Windows).

### `isRelative(p: string): bool`

True when `p` is not absolute.

### `normalize(p: string): string`

Resolves `.` and `..` segments and collapses duplicate separators.

### `relative(from: string, to: string): string`

Returns the path from `from` to `to` (both normalized).

