# Oskel examples

Every `.oskl` file here is a complete, runnable program. They fall into two
groups: **programs** that do something useful, and **feature demos** that show
one part of the language at a time.

Run any of them with the development engine (the VM):

```sh
oskel examples/fizzbuzz.oskl
```

Programs that stay inside the native subset also compile to a self-contained
static binary with the AOT backend:

```sh
oskel build examples/calc.oskl -o calc
./calc
```

`oskel build` emits Linux x86-64 freestanding/hosted, Windows x86-64, bare
metal and WebAssembly images; hosted macOS x86-64 is supported too. The examples
below note which ones build.

## Full projects

### `ledger/` — a double-entry accounting CLI

A complete project scaffolded with `oskelp new`, not a single file: a chart of
accounts, balanced journal entries, a trial balance, an income statement, a
balance sheet, JSON persistence, CSV import/export and a `std.cli` command
line. Amounts are exact `std.decimal` values, and the VM and native binaries
print the same reports.

```sh
oskelp run --manifest-path examples/ledger/oskel.toml
oskelp test --manifest-path examples/ledger/oskel.toml
oskelp build --manifest-path examples/ledger/oskel.toml && ./examples/ledger/target/ledger
```

See [`ledger/README.md`](ledger/README.md) for the commands, the data formats
and the modules it exercises. The `oskelp.example_ledger` CTest runs the demo,
the project's tests and the file-backed commands, and compares the native
trial balance with the VM's.

### `osklog/` — a static log, JSON and CSV query CLI

A complete `oskelp` project that builds to one static executable: filter JSON
lines, CSV and plain-text logs with a regex, query structured fields with
`--where`, project with `--select` and summarize a numeric field with `--stats`.
It reads files, directories, globs and standard input, auto-detects the format,
and prints a colored table, JSON lines, CSV or the original line. The JSON-lines
path scans only the requested fields, so a query does not build a map for every
record.

```sh
cd examples/osklog
oskelp build
./target/osklog --stats latency_ms samples/access.log
oskelp test
```

See [`osklog/README.md`](osklog/README.md) for the full command line, the
cross-compilation commands (`--linker own` for a Windows PE or macOS Mach-O)
and the startup/throughput benchmarks. The `oskelp.example_osklog` CTest runs
the project's unit tests, builds the binary and compares the native queries
with the VM's.

### `baremetal-hello/` — a real multiboot kernel

A complete `oskelp` project that boots with no operating system underneath.
It is a multiboot 1 kernel for `x86_64-freestanding-sysv`: the prelude builds
the page tables, enters long mode and installs its own IDT/GDT, then the Oskel
program reads the multiboot memory map, CPUID, the TSC and the CMOS real-time
clock through port I/O, waits for the PIT timer interrupt and prints a boot
report over COM1.

```sh
oskelp build --target x86_64-freestanding-sysv \
  --manifest-path examples/baremetal-hello/oskel.toml
cd examples/baremetal-hello && ./scripts/run-qemu.sh
```

It needs `qemu-system-x86_64` to run; the image is not a Linux executable.
`oskelp test` runs the pure formatting tests on the development VM, and the
`oskelp.example_baremetal` CTest builds the image and boots it under QEMU when
the emulator is on `PATH`. See
[`baremetal-hello/README.md`](baremetal-hello/README.md) for the hardware
details and the raw QEMU command.

## Programs

### `calc.oskl` — an arithmetic expression evaluator

A lexer, a recursive-descent parser and a tree-walking evaluator: a calculator
that turns a string such as `2 * (3 + 4) ** 2 - 8 / 4` into a value. It is the
flagship example — a real program, not a tour of features.

```sh
oskel examples/calc.oskl
oskel build examples/calc.oskl -o calc && ./calc
```

It exercises functions and recursion, closures and lambdas (including mutual
recursion between the parser's precedence levels), arrays and maps, `for-in`,
`switch`, ranges, string interpolation and slicing, `in`, `type`, `len`,
`assert`, ternaries and the full operator set. It also carries its own
`assert`-based checks, so it doubles as a test.

**AOT-clean.** It stays on the portable primitive surface, so `oskel build`
produces a native binary that agrees with the VM byte for byte. This is checked
by the `oskel.build_binary_calc` test.

### `mandelbrot.oskl` — the Mandelbrot set in ASCII

Renders the Mandelbrot set on a grid of complex points and maps each escape
count to a character, so the image is plain text on stdout. It is the
floating-point counterpart to `calc.oskl`.

```sh
oskel examples/mandelbrot.oskl
oskel build examples/mandelbrot.oskl -o mandelbrot && ./mandelbrot
```

It exercises floating-point arithmetic and comparisons, nested `while` loops,
arrays, string building and indexing, the modulo operator and `assert`.

**AOT-clean.** The `oskel.build_binary_mandelbrot` test checks that the VM and
the native binary print the same image.

### `tui_editor.oskl` — a minimal terminal text editor

A real interactive application: it opens a file, edits it with the arrow keys,
and saves with `:w`/`:wq`. It showcases FFI, pointer buffers, file I/O and
`args()` together in one program.

```sh
oskel examples/tui_editor.oskl notes.txt   # interactive
echo "" | oskel examples/tui_editor.oskl   # self-test (no tty)
```

Keys: arrows to move, `Enter` and `Backspace` to edit, `Ctrl-S` to save,
`Ctrl-C` to quit, `:` to enter a command (`:w`, `:q`, `:wq`, `:h`).

**Hosted AOT, not freestanding.** It uses POSIX `extern "C"` FFI (`system`,
`isatty`, `read`), pointer buffers, file I/O and `args()`. The AOT backend
supports all of these in `--mode hosted`, but a freestanding image has no host
to resolve the symbols. The suite runs it on the VM because it needs a tty; it
also exercises `struct`, closures for undo/redo, `defer` to restore the
terminal, `switch`, optional types and unions, `@MustUse` and variadic
parameters.

When stdin is not a terminal — a pipe, or CTest — it runs a deterministic
self-test instead of the interactive loop, so `examples.tui_editor` verifies it
without needing a tty. The test is registered on UNIX only, because the editor
drives the terminal through POSIX C functions.

## Desktop UI (`examples/ui/`, `examples/sdl/`)

These demos open a real window, so they need SDL3 and the Skia shim. The
release SDK bundles both; a source build fetches the same pair with
`cmake -P tools/prepare_ui_deps.cmake` (or points at its own copies through
`OSKEL_UI_LIBDIR`). The widget layer itself is pure Oskel and stays testable
without a display; only the presentation path needs the libraries.

### `ui/todo.oskl` — a task list with checkboxes and an input

The flagship desktop demo: `std.ui` builds the widget tree and
`std.ui.window` runs the event loop. Each row is a checkbox plus a compact
remove button; the input adds a task and Return submits it, and the summary row
clears the finished or all tasks. The tree is rebuilt in place, so the window
reflects every click. Its palette comes from `std.ui.theme` and the rows,
cards, buttons and input carry rounded corners.

![Oskel Todo](ui/screenshots/todo.png)

Regenerate the screenshots with `cmake -P tools/capture_ui_screenshots.cmake`
(the tool builds the UI bundle once and renders through the engine's own Skia
backend; add `-DTOOL_ARGS="--renderer native"` to capture the real window).

```sh
# after `cmake -P tools/prepare_ui_deps.cmake` and a CMake build
OSKEL_UI_LIBDIR=build-cmake/ui ./build-cmake/oskel examples/ui/todo.oskl
```

A numeric argument bounds the run and drives one pointer click headlessly, so
the same file can be exercised without a device:

```sh
OSKEL_UI_LIBDIR=build-cmake/ui ./build-cmake/oskel examples/ui/todo.oskl 2
```

The native form is a hosted build; the compiler selects it from the imported
UI modules and links the bundle:

```sh
OSKEL_UI_LIBDIR=build-cmake/ui ./build-cmake/oskel build examples/ui/todo.oskl -o oskel-todo
./oskel-todo
```

### `ui/window.oskl` — the themed window

A small complete `std.ui` + `std.ui.window` program built from design tokens:
a title, a button row, a checkbox and a card of rounded controls. The "Dark
theme" button rebuilds the content with the other palette, which is the
shortest demonstration of `ui.applyTheme` and `withRadius`. Start here when
reading the widget API.

![Oskel Window](ui/screenshots/window.png)

### `ui/gallery.oskl` — application widgets

A dark-theme page with the application widgets together: `Select`, `Spinner`,
`Badge`, `TabView`, `Breadcrumb` and a resizable `Table` in a rounded panel,
plus a progress bar, switch and checkbox footer, a `Toast` and a `Tooltip`
overlay. "Open dialog" opens a themed `Modal`; the screenshot keeps it closed
so the page stays readable.

![Oskel Gallery](ui/screenshots/gallery.png)

### More desktop examples

Expand a group to preview each program. Follow its filename to read the source.

<details>
<summary>Windows and layout</summary>

#### [`ui/hello.oskl`](ui/hello.oskl)

![A small window with a click counter](ui/screenshots/hello.png)

#### [`ui/reactive.oskl`](ui/reactive.oskl)

![A counter with labels bound to its state](ui/screenshots/reactive.png)

#### [`ui/fonts.oskl`](ui/fonts.oskl)

![Text rendered with different fonts](ui/screenshots/fonts.png)

#### [`ui/layouts.oskl`](ui/layouts.oskl)

![Six basic layout containers](ui/screenshots/layouts.png)

#### [`ui/layout_containers.oskl`](ui/layout_containers.oskl)

![Border, dock, flow and aspect ratio layouts](ui/screenshots/layout_containers.png)

#### [`ui/carousel.oskl`](ui/carousel.oskl)

![A gallery with previous and next controls](ui/screenshots/carousel.png)

</details>

<details>
<summary>Forms and inputs</summary>

#### [`ui/search_field.oskl`](ui/search_field.oskl)

![Package search with a clear button and results](ui/screenshots/search_field.png)

#### [`ui/password_field.oskl`](ui/password_field.oskl)

![Masked and revealed passwords](ui/screenshots/password_field.png)

#### [`ui/otp_input.oskl`](ui/otp_input.oskl)

![A six-digit verification code](ui/screenshots/otp_input.png)

#### [`ui/number_field.oskl`](ui/number_field.oskl)

![A ticket quantity with plus and minus buttons](ui/screenshots/number_field.png)

#### [`ui/tag_input.oskl`](ui/tag_input.oskl)

![An editor with removable tags](ui/screenshots/tag_input.png)

#### [`ui/input_scroll.oskl`](ui/input_scroll.oskl)

![Scrolling multiline text while the caret stays in place](ui/screenshots/input_scroll.gif)

#### [`ui/date_range_picker.oskl`](ui/date_range_picker.oskl)

![A trip date range selected across two calendars](ui/screenshots/date_range_picker.png)

#### [`ui/time_picker.oskl`](ui/time_picker.oskl)

![A time field in a scheduling form](ui/screenshots/time_picker.png)

#### [`ui/transfer_list.oskl`](ui/transfer_list.oskl)

![Moving team members between two lists](ui/screenshots/transfer_list.png)

#### [`ui/select_fuzzy.oskl`](ui/select_fuzzy.oskl)

![Fuzzy search matching Apple, Grape and Pineapple for ape](ui/screenshots/select_fuzzy.gif)

</details>

<details>
<summary>Menus and overlays</summary>

#### [`ui/menu_item.oskl`](ui/menu_item.oskl)

![Menu items with icons and keyboard shortcuts](ui/screenshots/menu_item.png)

#### [`ui/menu_typeahead.oskl`](ui/menu_typeahead.oskl)

![Typing a prefix to select a menu item](ui/screenshots/menu_typeahead.gif)

#### [`ui/menubar_typeahead.oskl`](ui/menubar_typeahead.oskl)

![Typing a prefix to open a top-level menu](ui/screenshots/menubar_typeahead.gif)

#### [`ui/context_menu.oskl`](ui/context_menu.oskl)

![A context menu over a project row](ui/screenshots/context_menu.png)

#### [`ui/split_button.oskl`](ui/split_button.oskl)

![A deployment action with a menu of targets](ui/screenshots/split_button.png)

#### [`ui/dialog.oskl`](ui/dialog.oskl)

![A confirmation dialog over a settings page](ui/screenshots/dialog.png)

#### [`ui/popover.oskl`](ui/popover.oskl)

![A filter popover anchored to a toolbar button](ui/screenshots/popover.png)

#### [`ui/toast_pause.oskl`](ui/toast_pause.oskl)

![A toast timer pausing on hover](ui/screenshots/toast_pause.gif)

</details>

<details>
<summary>Data views and widget collections</summary>

#### [`ui/table_sticky.oskl`](ui/table_sticky.oskl)

![Rows scrolling under a fixed table header](ui/screenshots/table_sticky.gif)

#### [`ui/table_virtual_sort.oskl`](ui/table_virtual_sort.oskl)

![Sorting a 1000-row virtualized table by name](ui/screenshots/table_virtual_sort.gif)

#### [`ui/table_typed_sort.oskl`](ui/table_typed_sort.oskl)

![Sorting a numeric column by value](ui/screenshots/table_typed_sort.gif)

#### [`ui/virtual_tree.oskl`](ui/virtual_tree.oskl)

![Scrolling through a large tree of items](ui/screenshots/virtual_tree.gif)

#### [`ui/sparkline.oskl`](ui/sparkline.oskl)

![Line and bar sparklines](ui/screenshots/sparkline.png)

#### [`ui/widgets_batch1.oskl`](ui/widgets_batch1.oskl)

![Toolbar, icons, toggles and avatars](ui/screenshots/widgets_batch1.png)

#### [`ui/widgets_batch2.oskl`](ui/widgets_batch2.oskl)

![Calendar, file browser and editor](ui/screenshots/widgets_batch2.png)

#### [`ui/widgets_batch3.oskl`](ui/widgets_batch3.oskl)

![Timeline, drawer and command palette](ui/screenshots/widgets_batch3.png)

#### [`ui/widgets_batch4.oskl`](ui/widgets_batch4.oskl)

![Sliders, ratings, tabs and pagination](ui/screenshots/widgets_batch4.png)

</details>

### `sdl/window.oskl` — raw SDL3

A moving rectangle drawn with the low-level `std.internal.sdl` bindings, the
layer the UI backend sits on. User code normally imports `std.ui` and
`std.ui.window` instead.

## Feature demos

Smaller programs, each focused on one area.

| File | Shows |
| --- | --- |
| `hello.oskl` | Greeting and string interpolation. |
| `fizzbuzz.oskl` | Loops, conditionals and modulo. |
| `fibonacci.oskl` | Recursion and an iterative version. |
| `closures.oskl` | Closures and functions that remember state. |
| `collections.oskl` | Arrays, maps, filtering, reduction and sorting. |
| `structs.oskl` | `struct`: a named, checked map shape. |
| `builtins.oskl` | The public standard-library builtins. |
| `imports.oskl` | The four Java-style `import` forms, with `examples/modules/geometry.oskl`. |
| `math_imports.oskl` | The `std.math` standard library through every import form. |
| `json.oskl` | The `std.json` standard library: parsing, serializing and the value mapping. |
| `datetime.oskl` | The `std.datetime` standard library: dates, times, the Unix epoch, ISO-8601 and the clock. |
| `path.oskl` | The `std.path` standard library: joining, splitting and normalising filesystem paths. |
| `collections_stdlib.oskl` | The `std.collections` standard library: the array helpers (mapping, filtering, folding, grouping, sorting) and the collection classes (`ArrayList`, `Stack`, `Queue`, `Deque`, `Set`/`HashSet`/`LinkedHashSet`, `Bag`, `PriorityQueue`, `LruCache`, `RingBuffer`, `LinkedList`, `HashMap`/`LinkedHashMap`, `SortedSet`/`TreeSet`, `SortedMap`/`TreeMap`, `SortedBag`/`TreeBag`, `MultiMap`, `Trie`, `UnionFind`, `BitSet`, `Graph`, `Digraph`), over a small data set. The thread-safe `ConcurrentMap`/`BlockingQueue` pair is documented in `docs/collections.md` and has its own hosted fixture. |
| `wordcount.oskl` | A map-based frequency count. |
| `full.oskl` | A single program that touches most features; prints `full_example_output.txt`. |

## How the examples are tested

`CMakeLists.txt` globs `examples/*.oskl` and runs each one as a CTest script
test (`examples.<name>`), so every top-level example must exit cleanly. The
programs that build with the AOT backend are additionally compiled and run by
`oskel.build_binary_calc` and `oskel.build_binary_mandelbrot`, which compare the
native output against the VM.

The demos under `examples/ui/` and `examples/sdl/` are not part of that glob:
they need SDL3 and the Skia shim, which a plain checkout does not have. The
widget half is covered by `tests/native_build_ui.oskl`, and the window half by
`tests/run_skia_case.cmake` when those libraries are present.
