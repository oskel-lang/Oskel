# Collections

`std.collections` has two halves:

- **Free functions** over arrays and maps (`map`, `filter`, `groupBy`,
  `sortBy`, ...). They return a new value and never mutate their input. They
  are described in `docs/language.md` §12.12.
- **Stateful collection classes** that keep their contents between calls. They
  live in their own PascalCase class modules (§18.6), so a program can import
  one class without loading the others:

  ```oskel
  import std.collections.ArrayList;   // ArrayList(...)
  import std.collections.Stack;       // Stack(...)
  import std.collections.LinkedStack; // LinkedStack(...)
  import std.collections.Queue;       // Queue(...)
  import std.collections.LinkedQueue; // LinkedQueue(...)
  import std.collections.ArrayDeque;  // ArrayDeque(...)
  import std.collections.Set;         // Set(...)
  import std.collections.HashSet;     // HashSet(...)
  import std.collections.Multiset;    // Multiset(...)
  import std.collections.LinkedList;  // LinkedList(...)
  import std.collections.HashMap;     // HashMap(...)
  import std.collections.TreeMap;     // TreeMap(...)
  import std.collections.TreeMultiSet; // TreeMultiSet(...)
  import std.collections.SortedMultiSet; // SortedMultiSet(...)
  import std.collections.SkipListSet; // SkipListSet(...)
  import std.collections.SkipListMap; // SkipListMap(...)
  import std.collections.Bimap;       // Bimap(...)
  import std.collections.Table;       // Table(...)
  import std.collections.TrieMap;     // TrieMap(...)
  import std.collections.TrieSet;     // TrieSet(...)
  import std.collections.*;           // every class and free function
  ```

  The thread-safe classes are in `std.collections.concurrent` instead:
  `ConcurrentMap`, `ConcurrentHashMap`, `BlockingQueue`, `ArrayBlockingQueue`,
  `LinkedBlockingQueue`, `PriorityBlockingQueue`, `SynchronousQueue`,
  `DelayQueue`, `ConcurrentLinkedQueue`, `ConcurrentLinkedDeque`,
  `LinkedBlockingDeque`, `CopyOnWriteArrayList` and `CopyOnWriteArraySet` reach
  `std.thread`, so a program that only needs the portable collections must not
  import that facade.

  `ArrayDeque`, `LinkedQueue`, `LinkedStack`, `Multiset`, `TreeMultiSet`,
  `SortedMultiSet` and `TrieSet` are conventional spellings of `Deque`, `Queue`,
  `Stack`, `Bag`, `TreeBag` and `Trie`.
  They delegate to the same implementation, so the two names cannot drift
  apart; `ConcurrentHashMap` is the same spelling for `ConcurrentMap`.

  The grouped facade `std.collections` re-exports all the portable classes, so
  `import std.collections.*;` also makes them available unqualified. A direct
  class-module import is what makes the class name a valid type annotation
  (`let s: Stack = Stack();`); the facade binding is the constructor value.

The portable half is plain Oskel over arrays, maps and closures. There is no
new runtime type, opcode or builtin, so the VM, a native binary (`oskel build`)
and a WebAssembly module behave identically. The concurrent classes are plain
Oskel over `std.thread`, so they run on the VM and a hosted AOT image, not on a
freestanding or WebAssembly destination. `tests/native_build_collection_classes.oskl`,
`tests/native_build_collection_containers.oskl`,
`tests/native_build_collection_aliases.oskl` and
`tests/158_std_collection_advanced.oskl` compare the compiled engines;
`tests/153_std_collection_classes.oskl`,
`tests/160_std_collection_containers.oskl` and
`tests/161_std_collection_aliases.oskl` cover the VM behavior and the panic
paths. The skip lists add `tests/163_std_skip_list.oskl`, which is also on the
AOT parity list. `tests/166_std_collection_extras.oskl` covers `Bimap`,
`TrieMap`, `Multiset` and `TreeMultiSet` on the VM, native and WebAssembly
engines. `tests/167_std_table_trie_set.oskl` does the same for `Table`,
`TrieSet` and `SortedMultiSet`. The concurrent classes have their own hosted fixtures,
`tests/native_build_concurrent_collections.oskl` and
`tests/native_build_blocking_collections.oskl`.

Most mutating methods return the instance, so calls chain; the predicate and
query forms answer a value instead (`remove` is a `bool`, `UnionFind.union`
says whether it merged). `toArray()` always returns a copy, so mutating it
never changes the collection. The sequence-like classes raise on a read from an
empty collection, with `*Or` forms and `isEmpty()` for the expected-empty case;
`SortedMap.get` and `MultiMap.get` answer `nil`/`[]` for a missing key.

## `ArrayList`

A resizable array with O(1) indexed reads and writes. Inserting or removing in
the middle is O(n), like a dynamic array in the host language.

```oskel
let xs = ArrayList();
xs.add(3).add(1).add(2);
xs.get(0);      // 3
xs.sort((a: any, b: any) => a < b);
xs.toArray();   // [1, 2, 3]
```

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Appends and returns the list. |
| `get(index)` / `getOr(index, fallback)` | Reads an element, or the fallback when out of range. |
| `set(index, value)` | Replaces an element and returns the list. |
| `insertAt(index, value)` / `insertAll(index, values)` | Inserts before an index (0..size) and returns the list. |
| `removeAt(index)` | Removes and returns an element; panics when out of range. |
| `remove(value)` | Removes the first structurally equal value and answers whether it existed. |
| `indexOf(value)` / `lastIndexOf(value)` / `contains(value)` | Finds the first or last index, or tests membership. |
| `containsAll(values)` | `true` when every value in `values` is present. |
| `removeIf(f)` | Removes every element for which `f(element)` is true and returns the list. |
| `retainAll(values)` / `removeAll(values)` | Keeps only, or removes every, element present in `values`. |
| `equals(other)` | `true` when `other` is an `ArrayList` with structurally equal elements. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The ends, or the fallback when empty. |
| `slice(start, end)` / `subList(start, end)` | A new list with the elements in `[start, end)`. |
| `sort(less)` / `sorted(less)` | Sorts in place and returns the list, or returns a sorted copy. |
| `reverse()` / `reversed()` | Reverses in place and returns the list, or returns a reversed copy. |
| `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is a copy. |

## `Stack` / `LinkedStack`

Last-in, first-out. `LinkedStack` is the conventional spelling and delegates
to `Stack`.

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

## `Queue` / `LinkedQueue`

First-in, first-out. The consumed prefix is compacted, so a long-lived queue
does not keep removed elements alive. `LinkedQueue` is the conventional
spelling and delegates to `Queue`.

| Method | Result |
| --- | --- |
| `enqueue(value)` / `push(value)` | Appends and returns the queue. |
| `dequeue()` / `dequeueOr(fallback)` | Removes and returns the front element. |
| `peek()` / `peekOr(fallback)` | Returns the front element without removing it. |
| `contains(value)`, `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape. |

## `Deque` / `ArrayDeque`

A double-ended queue; the same class works as a stack or a queue.
`ArrayDeque` is the conventional spelling and delegates to `Deque`.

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

## `HashSet` / `LinkedHashSet`

The conventional names for the insertion-ordered `Set` engine. `HashSet` is
the familiar spelling and `LinkedHashSet` makes the ordering guarantee
explicit; both accept the same type-tagged scalar keys and expose the `Set`
surface. Set algebra returns a `HashSet` (or `LinkedHashSet`), never a plain
`Set`.

```oskel
let s = HashSet();
s.add("b").add("a").add("b");
s.toArray();    // ["b", "a"]
```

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

## `Multiset`

The conventional spelling of `Bag`; it delegates to one. It counts repeated
values and keeps first-seen order.

| Method | Result |
| --- | --- |
| `add(value)` / `addN(value, n)` | Adds one or `n` occurrences. |
| `count(value)`, `contains(value)` | Occurrences of one value and membership. |
| `remove(value)` / `removeAll(value)` | Removes one or every occurrence. |
| `size()`, `uniqueSize()`, `isEmpty()`, `clear()` | Total occurrences, distinct values and the usual shape. |
| `toArray()`, `unique()`, `toMap()`, `each(f)` | Every occurrence, distinct values, type-tagged counts, or one call per occurrence. |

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

## `LinkedList`

A doubly linked list with O(1) insertion and removal at either end.

| Method | Result |
| --- | --- |
| `pushFront(value)`, `pushBack(value)` | Insert at that end and return the list. |
| `popFront()` / `popFrontOr(fallback)`, `popBack()` / `popBackOr(fallback)` | Remove and return that end. |
| `peekFront()` / `peekFrontOr(fallback)`, `peekBack()` / `peekBackOr(fallback)` | Read that end without removing it. |
| `insertAt(index, value)`, `removeAt(index)` | Insert before an index (0..size), or remove at one; an out-of-range index raises. |
| `remove(value)`, `indexOf(value)`, `contains(value)` | Remove the first structurally equal value, find it, or test membership. |
| `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is front to back. |

## `HashMap` / `LinkedHashMap`

A map from scalar keys to arbitrary values. Keys are type-tagged, so `1` and
`"1"` are different keys; values may be any value, including `nil`.
`LinkedHashMap` guarantees insertion order; `HashMap` currently follows the
same order as an implementation detail.

```oskel
let m = HashMap();
m.put("b", 2).put("a", 1);
m.get("a");     // 1
m.has("b");     // true
m.keys();       // ["b", "a"]
```

| Method | Result |
| --- | --- |
| `put(key, value)` / `putIfAbsent(key, value)` | Stores and returns the map, or inserts only when absent and answers whether it did. |
| `replace(key, value)` | Replaces an existing key and answers whether it was present. |
| `putAll(other)` | Copies every entry and returns the map. |
| `get(key)` / `getOr(key, fallback)` / `getOrDefault(key, fallback)`, `has(key)` / `containsKey(key)` | Reads, or tests membership. |
| `containsValue(value)` | `true` when some entry holds that value. |
| `remove(key)` | Removes and answers whether the key was present. |
| `computeIfAbsent(key, f)` | Stores `f(key)` when absent and answers the current value. |
| `computeIfPresent(key, f)` | Applies `f(key, old)` when present; a `nil` result removes the key. |
| `compute(key, f)` | Applies `f(key, old)` for an absent (`nil`) or present key; a `nil` result removes it. |
| `merge(key, value, f)` | Stores `value` when absent, otherwise `f(old, value)`; a `nil` result removes the key. |
| `replaceAll(f)` | Replaces every value with `f(key, value)` and returns the map. |
| `keys()`, `values()`, `entries()` / `entrySet()` | Copies in iteration order; an entry is `[key, value]`. |
| `keySet()` | A `HashSet` of the keys; the map is unchanged. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` / `forEach(f)` | The usual shape; `each` calls `f(key, value)`. |

`computeIfAbsent` does not create a mapping for a `nil` callback result, and
`computeIfPresent`/`compute`/`merge` treat `nil` as a removal, which is why
`put` remains the way to store an explicit `nil`; `replaceAll` stores the value
it is given, `nil` included.

## `SortedSet` / `TreeSet`

A set kept in the order of a caller-supplied comparator. Both names use the
same AVL tree, so insertion, removal and lookup are `O(log n)`; `TreeSet` is
the conventional spelling. `height()` exposes the tree height for diagnostics.

```oskel
let s = SortedSet((a: any, b: any) => a < b);
s.add(3).add(1).add(2);
s.toArray();    // [1, 2, 3]
```

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Adds one or many and returns the set. |
| `contains(value)` | `true` when a comparator-equal value is present. |
| `remove(value)` | Removes it and answers whether it was present. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The extreme members. |
| `between(low, high)` | The members in `[low, high)` comparator order. |
| `union(other)`, `intersection(other)`, `difference(other)` | A new set with the requested combination. |
| `isSubsetOf(other)`, `equals(other)` | Membership and set equality. |
| `size()`, `isEmpty()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is sorted. |
| `height()` | The AVL height, for diagnostics and tests. |

The comparator defines equality too: two values are the same member when
`less(a, b)` and `less(b, a)` are both false. It must accept every value the set
can hold.

## `SortedMap` / `TreeMap`

A map kept in the order of a caller-supplied key comparator. Both names use
the same AVL tree, so insertion, removal and lookup are `O(log n)`; `TreeMap`
is the conventional spelling. `height()` exposes the tree height.

```oskel
let m = SortedMap((a: any, b: any) => a < b);
m.put("b", 2).put("a", 1);
m.keys();       // ["a", "b"]
```

| Method | Result |
| --- | --- |
| `put(key, value)` | Inserts or replaces and returns the map. |
| `get(key)` / `getOr(key, fallback)` | Reads a value, or `nil`/`fallback`. |
| `has(key)`, `remove(key)` | Membership and removal. |
| `firstKey()`, `lastKey()`, `firstEntry()`, `lastEntry()` | The ends, or `nil` when empty. |
| `keys()`, `values()`, `entries()` | Copies in key order; an entry is `[key, value]`. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape; `each` calls `f(key, value)`. |
| `height()` | The AVL height, for diagnostics and tests. |

The comparator defines key equality: two keys are the same entry when
`less(a, b)` and `less(b, a)` are both false.

## `SkipListSet`

A set kept in comparator order by a skip list. Search, insertion and removal
are `O(log n)` on average; `height()` exposes the highest forward-link count.
The level of a node comes from an insertion counter, not a random source, so
the structure is reproducible.

```oskel
let s = SkipListSet((a: any, b: any) => a < b);
s.add(3).add(1).add(2);
s.toArray();    // [1, 2, 3]
```

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Adds one or many and returns the set. |
| `contains(value)`, `remove(value)` | Membership and removal. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The extreme members. |
| `between(low, high)` | The members in `[low, high)` comparator order. |
| `union(other)`, `intersection(other)`, `difference(other)`, `isSubsetOf(other)`, `equals(other)` | The set operations. |
| `size()`, `isEmpty()`, `height()`, `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is sorted. |

## `SkipListMap`

A map kept in comparator order by a skip list. Search, insertion and removal
are `O(log n)` on average; `height()` exposes the highest forward-link count.

```oskel
let m = SkipListMap((a: any, b: any) => a < b);
m.put("b", 2).put("a", 1);
m.keys();       // ["a", "b"]
```

| Method | Result |
| --- | --- |
| `put(key, value)` | Inserts or replaces and returns the map. |
| `get(key)` / `getOr(key, fallback)`, `has(key)`, `remove(key)` | Reads, membership and removal. |
| `firstKey()`, `lastKey()`, `firstEntry()`, `lastEntry()` | The ends, or `nil` when empty. |
| `keys()`, `values()`, `entries()`, `each(f)` | Copies in key order; `each` calls `f(key, value)`. |
| `size()`, `isEmpty()`, `height()`, `clear()` | The usual shape. |

## Navigation contracts

`SortedSet`, `TreeSet`, `SkipListSet`, `SortedMap`, `TreeMap` and
`SkipListMap` implement the compile-time contracts in
`std.collections.contracts`:

```oskel
import { NavigableSet } from std.collections.contracts;
import std.collections.SkipListSet;

let s = SkipListSet((a: any, b: any) => a < b);
s.addAll([1, 3, 5, 7, 9]);
let nav: NavigableSet = s;
nav.floor(6);       // 5
nav.ceiling(6);     // 7
nav.range(3, true, 7, true);   // [3, 5, 7]
```

An interface is compile-time metadata, so `implements` adds no runtime table
entry and `type(s)` still reports the concrete class. The contracts are useful
when a function accepts any ordered collection and only needs the navigation
surface; the concrete class still supplies `add`/`put`.

| Set method | Result |
| --- | --- |
| `floor(value)`, `ceiling(value)` | The greatest member `<= value` / least member `>= value`, or `nil`. |
| `lower(value)`, `higher(value)` | The greatest member `< value` / least member `> value`, or `nil`. |
| `pollFirst()`, `pollLast()` | Removes and returns the first/last member, or `nil` when empty. |
| `range(low, lowInclusive, high, highInclusive)` | A copy of the members in the requested comparator range. |

| Map method | Result |
| --- | --- |
| `floorKey(key)`, `ceilingKey(key)` | The greatest key `<= key` / least key `>= key`, or `nil`. |
| `lowerKey(key)`, `higherKey(key)` | The greatest key `< key` / least key `> key`, or `nil`. |
| `floorEntry(key)`, `ceilingEntry(key)`, `lowerEntry(key)`, `higherEntry(key)` | The matching `[key, value]` entry, or `nil`. |
| `pollFirstEntry()`, `pollLastEntry()` | Removes and returns the first/last entry, or `nil` when empty. |
| `rangeEntries(low, lowInclusive, high, highInclusive)` | A copy of the entries in the requested key range. |

The default bodies walk the ordered snapshot (`toArray`, `keys` or `entries`),
so a navigation query costs `O(n)` plus the returned range; the classes keep
their `O(log n)` insertion, removal and `first`/`last` paths. The inclusive
flags make the endpoint policy explicit instead of relying on a second
overload. `range` and `rangeEntries` return copies, like `toArray`.

## `SortedBag` / `TreeBag`

A multiset kept in comparator order. The counts live in a `SortedMap`, so
every update is `O(log n)`; `TreeBag` is the conventional spelling.

| Method | Result |
| --- | --- |
| `add(value)` / `addN(value, n)` | Adds one or `n` occurrences and returns the bag. A negative `n` raises. |
| `count(value)`, `contains(value)` | Occurrences of one value and membership. |
| `remove(value)` / `removeAll(value)` | Removes one or every occurrence; answers whether any was present. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The extreme distinct values. |
| `size()`, `uniqueSize()`, `isEmpty()`, `clear()` | Total occurrences, distinct values and the usual shape. |
| `toArray()`, `unique()`, `toMap()`, `each(f)` | Every occurrence, distinct values, type-tagged counts, or one call per occurrence. |

## `TreeMultiSet`

The conventional spelling of `TreeBag`; it delegates to one. It is a
comparator-ordered multiset whose counts live in a `SortedMap`, so every update
is `O(log n)`.

| Method | Result |
| --- | --- |
| `add(value)` / `addN(value, n)` | Adds one or `n` occurrences and returns the multiset. A negative `n` raises. |
| `count(value)`, `contains(value)` | Occurrences of one value and membership. |
| `remove(value)` / `removeAll(value)` | Removes one or every occurrence; answers whether any was present. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The extreme distinct values. |
| `size()`, `uniqueSize()`, `isEmpty()`, `clear()` | Total occurrences, distinct values and the usual shape. |
| `toArray()`, `unique()`, `toMap()`, `each(f)` | Every occurrence, distinct values, type-tagged counts, or one call per occurrence. |

## `SortedMultiSet`

The conventional spelling of `TreeBag`; it delegates to one. It is a
comparator-ordered multiset whose counts live in a `SortedMap`, so every update
is `O(log n)`.

| Method | Result |
| --- | --- |
| `add(value)` / `addN(value, n)` | Adds one or `n` occurrences and returns the multiset. A negative `n` raises. |
| `count(value)`, `contains(value)` | Occurrences of one value and membership. |
| `remove(value)` / `removeAll(value)` | Removes one or every occurrence; answers whether any was present. |
| `first()` / `firstOr(fallback)`, `last()` / `lastOr(fallback)` | The extreme distinct values. |
| `size()`, `uniqueSize()`, `isEmpty()`, `clear()` | Total occurrences, distinct values and the usual shape. |
| `toArray()`, `unique()`, `toMap()`, `each(f)` | Every occurrence, distinct values, type-tagged counts, or one call per occurrence. |

## `Graph`

An undirected graph with non-negative integer weights. Vertices are scalar
values and are type-tagged, so `1` and `"1"` are different vertices. The graph
is not synchronized; use an external mutex when workers share it.

```oskel
let g = Graph();
g.addEdge("a", "b").addWeightedEdge("b", "c", 2);
g.bfs("a");              // ["a", "b", "c"]
g.shortestPath("a", "c"); // ["a", "b", "c"]
```

| Method | Result |
| --- | --- |
| `addVertex(value)` / `addEdge(a, b)` / `addWeightedEdge(a, b, weight)` | Insert and return the graph; a negative weight raises. |
| `hasVertex(value)`, `hasEdge(a, b)`, `weight(a, b)` | Membership and edge weight (`nil` when absent). |
| `removeVertex(value)` / `removeEdge(a, b)` | Remove and answer whether it was present. |
| `vertices()`, `neighbors(value)`, `degree(value)` | Vertices in first-seen order, outgoing neighbors, outgoing degree. |
| `bfs(start)`, `dfs(start)`, `hasPath(start, end)` | Reachability and traversal order. |
| `components()` | Connected components. |
| `shortestDistance(start, end)` / `shortestPath(start, end)` | Dijkstra over non-negative weights; `nil`/`[]` when unreachable. |
| `size()`, `edgeCount()`, `isEmpty()`, `clear()` | The graph state. |

## `Digraph`

A directed graph with the same surface plus incoming access and a topological
order. `components()` returns **weak** components. `topologicalSort()` raises
on a cycle.

| Method | Result |
| --- | --- |
| `inNeighbors(value)`, `inDegree(value)` | Incoming edges. |
| `topologicalSort()` | A topological order, or a runtime error on a cycle. |

## `ConcurrentMap` / `ConcurrentHashMap`

A mutex-protected map from `std.collections.concurrent`. Keys are type-tagged;
`keys`, `values` and `entries` return copies, so iteration does not hold the
lock. `ConcurrentHashMap` is the conventional spelling and delegates to
`ConcurrentMap`.

| Method | Result |
| --- | --- |
| `put(key, value)` / `putIfAbsent(key, value)` | Store and return the map, or insert only when absent and answer whether it did. |
| `get(key)` / `getOr(key, fallback)`, `has(key)` | Reads and membership. |
| `replace(key, value)`, `remove(key)` | Replace or remove and answer whether the key was present. |
| `update(key, f)` | Applies `f(current)` under the lock; `f` must not call this map. |
| `keys()`, `values()`, `entries()`, `size()`, `isEmpty()`, `clear()`, `each(f)` | Copies and the usual shape. |

## `BlockingQueue`

A blocking FIFO queue from `std.collections.concurrent`; capacity 0 is
unbounded.

| Method | Result |
| --- | --- |
| `put(value)` / `offer(value)` | Blocking add, or non-blocking add answering whether it fit. |
| `take()` / `poll()` / `peekOr(fallback)` | Blocking remove, non-blocking remove (`nil` when empty), or read the head. |
| `size()`, `capacity()`, `remainingCapacity()`, `isEmpty()`, `isFull()`, `isClosed()` | Queue state; `remainingCapacity` is `-1` when unbounded. |
| `close()`, `drain()`, `clear()`, `each(f)` | Close and wake waiters, remove every value, or inspect without removing. |

`take` returns an error value after the queue is closed and drained; `put`
raises after close.

## `ArrayBlockingQueue`

A bounded blocking FIFO queue from `std.collections.concurrent`; the capacity
must be positive. It delegates to `BlockingQueue`, so the blocking and closing
rules are identical.

| Method | Result |
| --- | --- |
| `put(value)` / `offer(value)` | Blocking add, or non-blocking add answering whether it fit. |
| `take()` / `poll()` / `peekOr(fallback)` | Blocking remove, non-blocking remove (`nil` when empty), or read the head. |
| `size()`, `capacity()`, `remainingCapacity()`, `isEmpty()`, `isFull()`, `isClosed()` | Queue state. |
| `close()`, `drain()`, `clear()`, `each(f)` | Close and wake waiters, remove every value, or inspect without removing. |

## `LinkedBlockingQueue`

A FIFO queue backed by linked nodes from `std.collections.concurrent`; capacity
0 is unbounded. It parks a producer on a full bounded queue and a consumer on
an empty one, with the same close contract as `BlockingQueue`.

| Method | Result |
| --- | --- |
| `put(value)` / `offer(value)` | Blocking add, or non-blocking add answering whether it fit. |
| `take()` / `poll()` / `peekOr(fallback)` | Blocking remove, non-blocking remove, or read the head. |
| `size()`, `capacity()`, `remainingCapacity()`, `isEmpty()`, `isFull()`, `isClosed()` | Queue state; `remainingCapacity` is `-1` when unbounded. |
| `close()`, `drain()`, `clear()`, `contains(value)`, `each(f)` | Close and wake waiters, or the usual shape. |

## `PriorityBlockingQueue`

An unbounded blocking priority queue from `std.collections.concurrent`,
ordered by a caller-supplied comparator. `put` never blocks; `take` parks while
empty. `toArray()` and `drain()` return the values in priority order.

| Method | Result |
| --- | --- |
| `put(value)` / `offer(value)` | Add and return the queue, or add and answer whether it was accepted. |
| `take()` / `poll()` / `peekOr(fallback)` | Blocking least-value remove, non-blocking remove, or read the least value. |
| `size()`, `isEmpty()`, `isFull()`, `capacity()`, `remainingCapacity()`, `isClosed()` | Queue state; the queue is unbounded. |
| `close()`, `drain()`, `clear()`, `contains(value)`, `toArray()`, `each(f)` | Close and wake waiters, or the usual shape. |

## `SynchronousQueue`

A zero-capacity rendezvous queue from `std.collections.concurrent`: a producer
hands its value directly to a waiting consumer. `put` parks until a consumer
takes the value, and `take` parks until a producer arrives. `offer` succeeds
only when a consumer is already waiting.

| Method | Result |
| --- | --- |
| `put(value)` | Hands the value to a consumer, parking until one takes it. |
| `offer(value)` | Hands the value to an already waiting consumer; otherwise `false`. |
| `take()` / `poll()` / `peekOr(fallback)` | Blocking handoff, non-blocking take, or read a waiting value. |
| `size()`, `capacity()`, `remainingCapacity()`, `isEmpty()`, `isFull()`, `isClosed()` | At most one value is waiting. |
| `close()`, `drain()`, `clear()`, `each(f)` | Close and wake both sides, or inspect without removing. |

## `DelayQueue`

A blocking queue from `std.collections.concurrent` whose elements become
available after a per-element delay in milliseconds. The portable wall clock is
`time()` in whole seconds, so a delay is rounded up to the next second; `take`
parks until the earliest deadline passes, and `poll` and `peekOr` only answer an
already-due value. `close` wakes a consumer parked on an empty queue.

| Method | Result |
| --- | --- |
| `put(value, delayMs)` / `offer(value, delayMs)` | Add after a delay and return the queue, or answer whether it was accepted. |
| `take()` / `poll()` / `peekOr(fallback)` | Wait for the earliest deadline, or answer a due value without blocking. |
| `size()`, `isEmpty()`, `isFull()`, `capacity()`, `remainingCapacity()`, `isClosed()` | Queue state; the queue is unbounded. |
| `close()`, `drain()`, `clear()`, `contains(value)`, `toArray()`, `each(f)` | Close and wake a waiter, or the usual shape. |

`take` returns an error value after the queue is closed and drained; `put`
raises after close.

## `ConcurrentLinkedQueue`

An unbounded FIFO queue from `std.collections.concurrent`. One mutex protects
the links; it is thread-safe, not lock-free. `nil` is not a valid element, so
`poll` can answer `nil` for an empty queue without ambiguity.

| Method | Result |
| --- | --- |
| `add(value)` / `offer(value)` | Append and return the queue, or append and answer whether it was accepted. |
| `poll()` / `peek()` / `peekOr(fallback)` | Remove the head, read it, or read it with a fallback. |
| `size()`, `isEmpty()`, `contains(value)` | Queue state and membership. |
| `toArray()`, `drain()`, `clear()`, `each(f)` | A copy, remove every value, empty, or inspect without removing. |

## `ConcurrentLinkedDeque`

A double-ended queue from `std.collections.concurrent`, protected by one mutex.
`nil` is not a valid element.

| Method | Result |
| --- | --- |
| `addFirst(value)` / `addLast(value)` | Add at either end and return the deque. |
| `offerFirst(value)` / `offerLast(value)` | Non-blocking add answering whether it was accepted. |
| `pollFirst()` / `pollLast()` | Remove an end, or `nil` when empty. |
| `peekFirst()` / `peekLast()` / `peekFirstOr(f)` / `peekLastOr(f)` | Read an end without removing it. |
| `size()`, `isEmpty()`, `contains(value)` | Deque state and membership. |
| `toArray()`, `clear()`, `each(f)` | A copy, empty, or inspect without removing. |

## `LinkedBlockingDeque`

A bounded or unbounded blocking double-ended queue from
`std.collections.concurrent`. Capacity 0 is unbounded. A producer parks while a
bounded deque is full and a consumer parks while it is empty; either end is
independent. `nil` is not a valid element.

| Method | Result |
| --- | --- |
| `putFirst(value)` / `putLast(value)` | Blocking add at either end. |
| `offerFirst(value)` / `offerLast(value)` | Non-blocking add answering whether it fit. |
| `takeFirst()` / `takeLast()` | Blocking remove from either end. |
| `pollFirst()` / `pollLast()` | Non-blocking remove, or `nil` when empty. |
| `peekFirst()` / `peekLast()` / `peekFirstOr(f)` / `peekLastOr(f)` | Read an end without removing it. |
| `size()`, `capacity()`, `remainingCapacity()`, `isEmpty()`, `isFull()`, `isClosed()` | Deque state; `remainingCapacity` is `-1` when unbounded. |
| `close()`, `drain()`, `clear()`, `contains(value)`, `toArray()`, `each(f)` | Close and wake waiters, or the usual shape. |

`takeFirst`/`takeLast` return an error value after the deque is closed and
drained; the put forms raise after close.

## `CopyOnWriteArrayList`

A thread-safe list from `std.collections.concurrent`. A mutation copies the
backing array and publishes the new snapshot under a mutex, so a reader that
took a snapshot never observes a half-written change.

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Append one or many and return the list. |
| `addIfAbsent(value)` | Append only when absent; answers whether it inserted. |
| `get(index)` / `getOr(index, fallback)` / `set(index, value)` | Indexed read, fallback read, or replace. |
| `removeAt(index)` / `remove(value)` | Remove by position or by equality. |
| `contains(value)`, `indexOf(value)`, `lastIndexOf(value)` | Membership and positions. |
| `size()`, `isEmpty()`, `first()` / `firstOr(f)`, `last()` / `lastOr(f)` | Size and ends. |
| `toArray()` / `snapshot()`, `clear()`, `each(f)` | A copy of the current snapshot, empty, or inspect. |

## `CopyOnWriteArraySet`

A thread-safe set from `std.collections.concurrent`, backed by
`CopyOnWriteArrayList` and therefore sharing its snapshot semantics. Equality
is structural.

| Method | Result |
| --- | --- |
| `add(value)` / `addAll(values)` | Insert when absent and return the set. |
| `remove(value)` / `contains(value)` | Membership changes and queries. |
| `size()`, `isEmpty()`, `toArray()` / `snapshot()`, `clear()`, `each(f)` | The usual shape. |

## `MultiMap`

A map from a key to the list of values stored under it.

| Method | Result |
| --- | --- |
| `put(key, value)` / `add(key, value)` | Appends one value and returns the map. |
| `get(key)` / `getOr(key, fallback)` | A copy of the values, or `[]`/`fallback`. |
| `containsKey(key)`, `containsEntry(key, value)` | Key and entry membership. |
| `remove(key)`, `removeValue(key, value)` | Remove every value under a key, or one value. |
| `keys()`, `values()`, `entries()` | Keys, every value flattened, or every `[key, value]` pair. |
| `size()`, `keyCount()`, `isEmpty()`, `clear()`, `each(f)` | Values / distinct keys and the usual shape. |

Keys use the private type-tagged index, so `1` and `"1"` are distinct.

## `TreeMultiMap`

A map from a key to the list of values stored under it, with the keys kept in
the order of a caller-supplied comparator. It implements `NavigableMap`, so the
key navigation methods work over the distinct keys.

| Method | Result |
| --- | --- |
| `put(key, value)` / `add(key, value)` | Appends one value and returns the map. |
| `get(key)` / `getOr(key, fallback)` | A copy of the values, or `[]`/`fallback`. |
| `containsKey(key)`, `containsEntry(key, value)` | Key and entry membership. |
| `remove(key)`, `removeValue(key, value)` | Remove every value under a key, or one value. |
| `keys()` | The distinct keys, in comparator order. |
| `values()` | Every value, flattened in key order. |
| `entries()` | Every `[key, values]` entry, in key order. |
| `pairs()` | Every `[key, value]` pair, flattened in key order. |
| `firstKey()`, `lastKey()`, `firstEntry()`, `lastEntry()` | The first/last key or `[key, values]` entry. |
| `floorKey`, `ceilingKey`, `lowerKey`, `higherKey` | The `NavigableMap` key navigation forms. |
| `floorEntry`, `ceilingEntry`, `lowerEntry`, `higherEntry`, `pollFirstEntry`, `pollLastEntry`, `rangeEntries` | The `NavigableMap` entry and range forms; each entry carries the key's value array. |
| `size()`, `keyCount()`, `isEmpty()`, `height()`, `clear()`, `each(f)` | Values / distinct keys and the usual shape. |

Values under one key keep insertion order. The tree stores one array per key,
so a lookup is `O(log n)` and appending a value is `O(log n)` plus the array
append.

## `Bimap`

A bijective map: every key maps to exactly one value, and every value maps back
to exactly one key. Keys and values use the private type-tagged index, so `1`
and `"1"` are distinct.

| Method | Result |
| --- | --- |
| `put(key, value)` | Maps the pair and returns the bimap; refuses a value another key owns. |
| `forcePut(key, value)` | Maps the pair, removing any previous owner of either side. |
| `get(key)` / `getOr(key, fallback)` | The value under a key, or `nil`/`fallback`. |
| `getKey(value)` / `getKeyOr(value, fallback)` | The key that maps to a value, or `nil`/`fallback`. |
| `hasKey(key)` / `containsKey(key)`, `hasValue(value)` / `containsValue(value)` | Membership on either side. |
| `containsEntry(key, value)` | `true` when the exact pair is mapped. |
| `removeKey(key)` / `remove(key)`, `removeValue(value)` | Removes a pair from either side. |
| `keys()`, `values()`, `entries()` | Copies in insertion order. |
| `inverse()` | A new bimap with the two sides exchanged. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape. |

`put` replaces the value a key already had; it raises when another key already
owns the new value. Use `forcePut` for the replacing form.

## `Table`

A row/column table. Row and column keys use the private type-tagged index, so
`1` and `"1"` are distinct; values may be any value, including `nil`.

| Method | Result |
| --- | --- |
| `put(row, column, value)` | Stores one cell and returns the table. |
| `get(row, column)` / `getOr(row, column, fallback)` | The cell value, or `nil`/`fallback`. |
| `has(row, column)` / `contains(row, column)` | `true` when the cell exists. |
| `remove(row, column)` | Removes one cell; answers whether it existed. |
| `removeRow(row)` / `removeColumn(column)` | Removes every cell in a row or column. |
| `row(row)` / `rowEntries(row)` | `[column, value]` pairs in column order. |
| `column(column)` / `columnEntries(column)` | `[row, value]` pairs in row order. |
| `rowKeys()`, `columnKeys()` | Keys that still have at least one cell. |
| `cells()` / `cellSet()` | Every `[row, column, value]` cell in row/column order. |
| `rowSize(row)`, `columnSize(column)`, `rowCount()`, `columnCount()` | Cell counts per row/column and live key counts. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape; `each` calls `f(row, column, value)`. |
| `transpose()` | A new table with rows and columns exchanged. |

A row or column exists only while it has a cell, so removing its last cell
removes the key too.

## `Trie`

A prefix tree over strings.

| Method | Result |
| --- | --- |
| `insert(word)` | Inserts a word and returns the trie. |
| `contains(word)` | `true` when that exact word was inserted. |
| `startsWith(prefix)` | `true` when any inserted word has the prefix. |
| `remove(word)` | Removes a word and prunes the empty branch. |
| `words()` / `keys()` | Every word in depth-first insertion order. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape. |

## `TrieMap`

A prefix tree that maps string keys to arbitrary values. `has` distinguishes a
stored `nil` from an absent key; prefix queries walk only the matching branch.

| Method | Result |
| --- | --- |
| `put(key, value)` | Stores a value and returns the map. |
| `get(key)` / `getOr(key, fallback)` | The value under a key, or `nil`/`fallback`. |
| `has(key)` | `true` when the key is stored, even with a `nil` value. |
| `remove(key)` | Removes a key and prunes the empty branch. |
| `keys()`, `values()`, `entries()` | Copies in depth-first insertion order. |
| `keysWithPrefix(prefix)` / `valuesWithPrefix(prefix)` / `entriesWithPrefix(prefix)` | The keys, values or entries under a prefix. |
| `startsWith(prefix)` | `true` when any stored key has the prefix. |
| `longestPrefixOf(text)` | The longest stored key that prefixes `text`, or `nil`. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape. |

## `TrieSet`

The conventional set spelling of `Trie`; it delegates to one. It stores
strings in a prefix tree and answers exact and prefix membership.

| Method | Result |
| --- | --- |
| `add(word)` / `insert(word)` | Inserts a word and returns the set. |
| `contains(word)`, `startsWith(prefix)` | Exact and prefix membership. |
| `remove(word)` | Removes a word and prunes the empty branch. |
| `words()` / `keys()` / `toArray()` | Every word in depth-first insertion order. |
| `size()`, `isEmpty()`, `clear()`, `each(f)` | The usual shape. |

## `UnionFind`

A disjoint-set structure with union by size and path compression.

| Method | Result |
| --- | --- |
| `add(value)` | Adds a singleton and returns the structure. |
| `find(value)` | The component representative, adding an unknown value first. |
| `union(a, b)` | Merges the components and answers whether they were apart. |
| `connected(a, b)` | `true` when both are known and share a component. |
| `componentSize(value)`, `componentCount()`, `size()` | Component and structure sizes. |
| `groups()` | Every component as an array, in first-seen order. |
| `clear()` | Empties the structure. |

Keys use the private type-tagged index, so `1` and `"1"` are distinct.

## `BitSet`

A set of non-negative integers stored as 32-bit words.

| Method | Result |
| --- | --- |
| `add(index)` / `addAll(indices)` | Sets bits and returns the set. |
| `remove(index)` | Clears a bit; answers whether it was set. |
| `toggle(index)` | Flips a bit and returns the set. |
| `has(index)`, `count()` / `size()`, `isEmpty()` | Membership and cardinality. |
| `union(other)`, `intersection(other)`, `difference(other)` | A new set with the requested combination. |
| `isSubsetOf(other)`, `equals(other)` | Bit-set inclusion and equality. |
| `clear()`, `toArray()`, `each(f)` | The usual shape; `toArray` is ascending. |

A negative index raises a runtime error.

## Choosing between a class and a free function

Use a free function (`map`, `filter`, `groupBy`, ...) for a one-shot
transformation of an existing array or map. Use a class when the collection is
a piece of program state that grows and shrinks over time -- a work queue, a
depth-first stack, a priority scheduler, a membership set or a bounded cache.
