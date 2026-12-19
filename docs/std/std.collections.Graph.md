# std.collections.Graph

`std.collections.Graph` is a class module: one file, one public class.
The PascalCase file name is what makes `import std.collections.Graph;`
bind the class itself instead of the module table (docs/language.md §18.6).

An undirected graph with optional non-negative integer edge weights.

  import std.collections.Graph;

  let g = Graph();
  g.addEdge("a", "b").addEdge("b", "c");
  g.bfs("a")            // ["a", "b", "c"]
  g.components()        // [["a", "b", "c"]]
  g.shortestPath("a", "c")   // ["a", "b", "c"]

Vertices are scalar values (`nil`, `bool`, `int`, `float`, `double`,
`string`) and are type-tagged, so `1` and `"1"` are different vertices.
The graph is not synchronized; use an external mutex when workers share it.
`Digraph` is the directed variant.

## Classes

### `Graph`

An undirected graph with non-negative integer edge weights.

**Methods**

#### `init(): void`

Creates an empty undirected graph.

#### `isDirected(): bool`

True when this graph is directed.

#### `addVertex(value: any): Graph`

Adds a vertex and returns the graph, for chaining.

#### `hasVertex(value: any): bool`

True when the graph has `value` as a vertex.

#### `addEdge(a: any, b: any): Graph`

Adds an unweighted edge (weight 1) and returns the graph.

#### `addWeightedEdge(a: any, b: any, weight: int): Graph`

Adds an edge with `weight` and returns the graph.

#### `hasEdge(a: any, b: any): bool`

True when the edge `a -> b` exists (or `a -- b` when undirected).

#### `weight(a: any, b: any): any`

The edge weight, or `nil` when the edge is absent.

#### `removeEdge(a: any, b: any): bool`

Removes an edge; returns whether it was present.

#### `removeVertex(value: any): bool`

Removes a vertex and every incident edge.

#### `vertices(): array`

Every vertex in first-seen order.

#### `neighbors(value: any): array`

The outgoing neighbors of `value`, in edge-insertion order.

#### `inNeighbors(value: any): array`

The incoming neighbors of `value` (the same as `neighbors` when undirected).

#### `degree(value: any): int`

The number of outgoing edges from `value`.

#### `inDegree(value: any): int`

The number of incoming edges to `value`.

#### `size(): int`

Number of vertices.

#### `edgeCount(): int`

Number of edges.

#### `isEmpty(): bool`

True when the graph has no vertices.

#### `clear(): Graph`

Empties the graph and returns it.

#### `bfs(start: any): array`

Vertices reachable from `start` in breadth-first order.

#### `dfs(start: any): array`

Vertices reachable from `start` in depth-first order.

#### `hasPath(start: any, end: any): bool`

True when `end` is reachable from `start`.

#### `components(): array`

Connected components; for a `Digraph` these are weak components.

#### `topologicalSort(): array`

A topological order; panics on an undirected graph or a cycle.

#### `shortestDistance(start: any, end: any): any`

The shortest distance, or `nil` when unreachable.

#### `shortestPath(start: any, end: any): array`

The shortest path as vertices, or `[]` when unreachable.

