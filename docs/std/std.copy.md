# std.copy

Standard library: shallow and deep copies.

Imported as `import std.copy;` (qualified: `std.copy.deepcopy`),
`import std.copy.*;` (unqualified: `deepcopy`), `import std.copy as cp;`
or `import { copy, deepcopy } from std.copy;`.

  let inner = [1, 2];
  let data = { items: inner };
  let shallow = copy(data);
  shallow["items"].push(3);  // inner is [1, 2, 3]
  let deep = deepcopy(data);
  deep["items"].push(4);     // inner is unchanged

`copy` clones one level of arrays and maps; scalars, functions and errors
are immutable and returned as-is. `deepcopy` walks arrays and maps
recursively and handles self-referential containers by remembering the
ancestors on the current recursion path.

Two deliberate adaptations to Oskel's value model:
  - A class instance copied here becomes a plain map (the same result as
    `map.clone()` on every engine): Oskel has no reflection to rebuild a
    class header from user code.
  - Oskel has no object-identity primitive, so cycle detection compares an
    ancestor with `==` (structural equality). Sibling containers that happen
    to be structurally equal are therefore copied independently rather than
    sharing one alias; a true cycle or an ancestor reference is preserved.

The module is pure Oskel over `type`, arrays, maps and `defer`, so VM, AOT
and WebAssembly agree by construction.

## Functions

### `copy(value: any): any`

A shallow copy of `value`; arrays and maps are new, their contents are shared.

### `deepcopy(value: any): any`

A recursive copy of `value`, preserving cycles inside arrays and maps.

