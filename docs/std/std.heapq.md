# std.heapq

Standard library: heap queue (priority queue) algorithms.

Imported as `import std.heapq;` (qualified: `std.heapq.heappush`),
`import std.heapq.*;` (unqualified: `heappush`), `import std.heapq as hq;`
or `import { heapify, heappop } from std.heapq;`.

A heap is an ordinary array in binary-heap order: for every index `i`,
`heap[i]` is less than or equal to its children at `2*i+1` and `2*i+2`.
The smallest item is always at `heap[0]`.

  let h = [];
  heappush(h, 3); heappush(h, 1); heappush(h, 2);
  heappop(h)     // 1
  nlargest(2, [5, 1, 4, 2, 3])  // [5, 4]
  merge([[1, 4], [2, 3]])       // [1, 2, 3, 4]

Every `By` variant takes a `less` comparator `(a, b) => bool` so records
can be heaped without a natural `<` operator; the plain functions use
`(a, b) => a < b`. `heapifyBy`/`heappushBy`/... operate in place on the
array, while `nlargestBy`/`nsmallestBy`/`mergeBy` answer a fresh array.

All functions are pure Oskel over array indexing, `len`, `push`, `pop` and
`insert`, so the VM, the AOT binary and WebAssembly agree by construction.

## Functions

### `heapifyBy(xs: array, less: function): void`

Rearrange `xs` into a valid min-heap in place, in O(n).

### `heapify(xs: array): void`

Rearrange `xs` into a valid min-heap in place, using `<`.

### `heappushBy(heap: array, item: any, less: function): void`

Push `item` onto the heap `heap`, maintaining heap order.

### `heappush(heap: array, item: any): void`

Push `item` onto the heap `heap`, using `<`.

### `heappopBy(heap: array, less: function): any`

Remove and answer the smallest item of `heap`. Panics on an empty heap.

### `heappop(heap: array): any`

Remove and answer the smallest item of `heap`, using `<`. Panics on an empty heap.

### `heappushpopBy(heap: array, item: any, less: function): any`

Push `item` and then pop the smallest item, in one pass.

### `heappushpop(heap: array, item: any): any`

Push `item` and then pop the smallest item, using `<`.

### `heapreplaceBy(heap: array, item: any, less: function): any`

Pop the smallest item and then push `item`, in one pass. Panics on an empty heap.

### `heapreplace(heap: array, item: any): any`

Pop the smallest item and then push `item`, using `<`. Panics on an empty heap.

### `nlargestBy(n: int, xs: array, key: function): array`

The `n` largest items of `xs`, in descending order, with `key` applied when sorting.

### `nlargest(n: int, xs: array): array`

The `n` largest items of `xs`, in descending order, using `<`.

### `nsmallestBy(n: int, xs: array, key: function): array`

The `n` smallest items of `xs`, in ascending order, with `key` applied when sorting.

### `nsmallest(n: int, xs: array): array`

The `n` smallest items of `xs`, in ascending order, using `<`.

### `mergeBy(iterables: array, less: function): array`

Merge sorted arrays in `iterables` into one sorted array, keeping equal items in input order.

### `merge(iterables: array): array`

Merge sorted arrays in `iterables` into one sorted array, using `<`.

