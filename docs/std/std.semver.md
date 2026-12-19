# std.semver

Standard library: semantic versions (SemVer 2.0.0) and ranges.

Imported as `import std.semver;` (qualified: `std.semver.parse`),
`import std.semver.*;` (unqualified: `parse`), `import std.semver as semver;`
or `import { parse, satisfies } from std.semver;`.

A version is a map `{major, minor, patch, prerelease, build}`; the two last
fields are arrays of identifiers. `parse` accepts an optional `v` prefix,
`format` writes the canonical text and `compare` implements the SemVer
precedence rules (build metadata is ignored). `satisfies` accepts the
requirement forms a package manifest needs:

  exact          1.2.3
  comparisons    >=1.2.3  >1.2  <=2.0.0  <2
  caret          ^1.2.3  (>=1.2.3 <2.0.0, and ^0.2.3 is >=0.2.3 <0.3.0)
  tilde          ~1.2.3  (>=1.2.3 <1.3.0)
  wildcards      *  1.x  1.2.x
  hyphen range   1.2.3 - 2.3.4
  conjunction    >=1.0.0 <2.0.0   (space separated)
  disjunction    1.x || >=3.0.0

A prerelease version satisfies a range only when a comparator in the range
names a prerelease of the same major.minor.patch, which is the rule npm
uses. A partial version in a comparison is padded with zeros (`>=1.2` is
`>=1.2.0`), while `>` and `<=` on a partial advance to the next wildcard
boundary (`>1.2` is `>=1.3.0`, `<=1.2` is `<1.3.0`).

A malformed version or requirement is a runtime error; `tryParse` and
`isValid` test a version without aborting. The module is plain Oskel over
arrays, maps, strings and integer arithmetic, so it behaves identically on
the development VM, under `oskel build` and on WebAssembly.

## Functions

### `tryParse(text: any): map`

Returns `{ok, value, error}` instead of raising on a malformed version.

### `parse(text: any): map`

Parses a SemVer 2.0.0 version (an optional `v` prefix is accepted).

### `isValid(text: any): bool`

True when `text` is a version.

### `isValidPartial(text: any): bool`

True when `text` is a version or a partial one (`1`, `1.2`, `1.x`).

### `format(version: any): string`

Renders a version in canonical text.

### `compare(left: any, right: any): int`

Returns `-1`, `0` or `1` by SemVer precedence (build metadata is ignored).

### `isPrerelease(version: any): bool`

True when the version has a prerelease part.

### `isStable(version: any): bool`

True when the version has no prerelease part.

### `bump(version: any, part: string): string`

Returns the next version for `major`, `minor` or `patch`.

### `parseRequirement(text: any): map`

Parses a requirement (`^1.2.3`, `~1.2`, `>=1 <2`, `1.x`, ...) into a range.

### `satisfies(version: any, requirement: any): bool`

True when `version` satisfies `requirement`.

