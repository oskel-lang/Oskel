# Collections

`std.collections` has two halves:

- **Free functions** over arrays and maps (`map`, `filter`, `groupBy`,
  `sortBy`, ...). They return a new value and never mutate their input. They
  are described in `docs/language.md` §12.12.
- **Stateful collection classes** that keep their contents between calls. They
  live in their own PascalCase class modules (§18.6), so a program can import
  one class without loading the others:

  ```oskel
  import std.collections.Stack;       // Stack(...)
  import std.collections.Set;         // Set(...)
  import std.collections.*;           // every class and free function
  ```

  The grouped facade `std.collections` re-exports all of them, so
  `import std.collections.*;` also makes them available unqualified. A direct
  class-module import is what makes the class name a valid type annotation
  (`let s: Stack = Stack();`); the facade binding is the constructor value.

Everything here is plain Oskel over arrays, maps and closures. There is no new
runtime type, opcode or builtin, so the VM, a native binary (`oskel build`) and
a WebAssembly module behave identically. `tests/native_build_collection_classes.oskl`
compares the compiled engines and `tests/153_std_collection_classes.oskl` covers
the VM behavior and the panic paths.

The mutating methods return the instance, so calls chain. `toArray()` always
returns a copy, so mutating it never changes the collection. A read from an
empty collection raises a runtime error; the `*Or` forms and `isEmpty()` cover
the expected-empty case.

## `Stack`

Last-in, first-out.

| Method | Result |
| --- | --- |
| `push(value)` | Adds on top and returns the stack. |
| `pop()` / `popOr(fallback)` | Removes and returns the top element, or `fallback` when empty. |
| `peek()` / `peekOr(fallback)` | Returns the top element without removing it. |
| `contains(value)` | `true` when a structurally equal value is present. |
| `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is bottom first. |

```oskel
let s = Stack();
s.push(1).push(2);
s.pop();    // 2
s.peek();   // 1
```

## `Queue`

First-in, first-out. The consumed prefix is compacted, so a long-lived queue
does not keep removed elements alive.

| Method | Result |
| --- | --- |
| `enqueue(value)` / `push(value)` | Appends and returns the queue. |
| `dequeue()` / `dequeueOr(fallback)` | Removes and returns the front element. |
| `peek()` / `peekOr(fallback)` | Returns the front element without removing it. |
| `contains(value)`, `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape. |

## `Deque`

A double-ended queue; the same class works as a stack or a queue.

| Method | Result |
| --- | --- |
| `pushFront(value)`, `pushBack(value)` | Insert at that end and return the deque. |
| `popFront()` / `popFrontOr(fallback)`, `popBack()` / `popBackOr(fallback)` | Remove and return that end. |
| `peekFront()` / `peekFrontOr(fallback)`, `peekBack()` / `peekBackOr(fallback)` | Read that end without removing it. |
| `contains(value)`, `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is front first. |

## `Set`

An insertion-ordered set of unique values. `1` and `"1"` are different
members: the set indexes with the private type-tagged key from
`std.collections.key`, so a scalar and its string form never collide.

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Adds one or many and returns the set. |
| `contains(value)` | `true` when the value is a member. |
| `remove(value)` | Removes it and answers whether it was present. |
| `union(other)`, `intersection(other)`, `difference(other)` | A new set with the requested combination. |
| `isSubsetOf(other)`, `equals(other)` | Membership and set equality. |
| `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is first-seen order. |

Only scalar keys (`nil`, `bool`, `int`, `float`, `double`, `string`) are
accepted; a container or class instance raises a runtime error, because a
mutable key would change its own index after insertion.

## `Bag`

A multiset: it counts repeated values and keeps first-seen order.

| Method | Result |
| --- | --- |
| `add(value)` / `addN(value, n)` | Adds one or `n` occurrences. |
| `count(value)` | How many occurrences the bag holds. |
| `contains(value)` | `true` when the count is positive. |
| `remove(value)` / `removeAll(value)` | Removes one or every occurrence. |
| `size()` / `uniqueSize()` | Total occurrences / distinct values. |
| `unique()`, `toArray()`, `toMap()` | The distinct values, every value in first-seen order, or `{encodedKey: count}`. |
| `isEmpty()`, `clear()`, `each(f)` | The usual shape. |

`toMap()` exposes the encoded keys (`"int:1"`, `"string:1"`, ...), which is the
only place the private key representation is visible.

## `PriorityQueue`

A binary heap ordered by a caller-supplied comparator. `less(a, b)` must answer
`true` when `a` should leave the queue before `b`:

```oskel
let minHeap = PriorityQueue((a, b) => a < b);
let maxHeap = PriorityQueue((a, b) => a > b);
```

| Method | Result |
| --- | --- |
| `push(value)` / `pushAll(values)` | Inserts and returns the queue. |
| `pop()` / `popOr(fallback)` | Removes and returns the highest-priority element. |
| `peek()` / `peekOr(fallback)` | Returns it without removing it. |
| `contains(value)` | `true` when a structurally equal value is present. |
| `toArray()` | A sorted copy in comparator order; the queue is unchanged. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape; `each` visits in comparator order. |

## `LruCache`

A bounded least-recently-used cache. A read touches the entry; inserting into a
full cache evicts the least recently used one.

| Method | Result |
| --- | --- |
| `put(key, value)` | Inserts or replaces and returns the cache. |
| `get(key)` / `getOr(key, fallback)` | Reads and touches the entry, or `nil`/`fallback`. |
| `peek(key)` | Reads without touching the recency order. |
| `has(key)`, `remove(key)` | Membership and removal. |
| `size()`, `capacity()`, `isEmpty()`, `clear()` | The usual shape. |
| `keys()`, `values()`, `entries()` | The live entries in least-to-most-recent order. |
| `leastRecent()`, `mostRecent()` | The keys at either end, or `nil` when empty. |

A capacity below 1 raises at construction.

## `RingBuffer`

A fixed-capacity circular buffer; writing into a full buffer overwrites the
oldest element.

| Method | Result |
| --- | --- |
| `write(value)` | Writes and returns the buffer. |
| `read()` / `readOr(fallback)` | Removes and returns the oldest element. |
| `peek()` / `peekOr(fallback)` | Reads the oldest element without removing it. |
| `size()`, `capacity()`, `isEmpty()`, `isFull()` | The buffer state. |
| `contains(value)`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is oldest first. |

A capacity below 1 raises at construction.

## Choosing between a class and a free function

Use a free function (`map`, `filter`, `groupBy`, ...) for a one-shot
transformation of an existing array or map. Use a class when the collection is
a piece of program state that grows and shrinks over time -- a work queue, a
depth-first stack, a priority scheduler, a membership set or a bounded cache.
