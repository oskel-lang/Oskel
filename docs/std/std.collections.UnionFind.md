# std.collections.UnionFind

`std.collections.UnionFind` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.UnionFind;`
bind the class itself instead of the module table (docs/language.md §18.6).

A disjoint-set (union-find) structure with union by size and path
compression.

  import std.collections.UnionFind;

  let uf = UnionFind();
  uf.union("a", "b");
  uf.connected("a", "b")    // true
  uf.find("a")              // "a" or "b" (the representative)
  uf.componentCount()       // 1

Values are normalized with the private type-tagged key, so `1` and `"1"`
are different elements. `find` and `union` add an unknown value first;
`connected` and `componentSize` do not mutate the structure.

## Classes

### `UnionFind`

A disjoint-set structure.

**Methods**

#### `add(value: any): UnionFind`

Adds `value` as a singleton and returns the structure.

#### `find(value: any): any`

Returns the representative of `value`, adding it when it is new.

#### `union(a: any, b: any): bool`

Merges the components of `a` and `b`; returns whether they were apart.

#### `connected(a: any, b: any): bool`

True when `a` and `b` are known and in the same component.

#### `componentSize(value: any): int`

Returns the size of `value`'s component, or 0 when it is unknown.

#### `size(): int`

Returns how many elements the structure holds.

#### `componentCount(): int`

Returns how many disjoint components the structure holds.

#### `groups(): array`

Returns the elements grouped by component, in first-seen order.

#### `clear(): UnionFind`

Empties the structure and returns it.

