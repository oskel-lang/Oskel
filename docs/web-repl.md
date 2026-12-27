# The browser REPL

`hosts/wasm/repl.html` lets a visitor type Oskel in a page, with no install and
no server: the engine itself is compiled to WebAssembly, so the compiler and the
VM run in the tab. This note is the contract of that artifact.

## What it is

The same `ReplSession` the terminal drives (`src/runtime/repl.{h,cpp}`) is
compiled by Emscripten into one module. The page owns the prompt and the line
editor; the module owns everything else -- parsing, commands, the VM, `_`, the
standard library. `src/runtime/web_repl.cpp` is the only new C++ and it just
forwards a line.

Output is not reformatted: the session prints on `std::cout`/`std::cerr`, and an
Emscripten module routes those to `Module.print`/`printErr`, which the page
renders as the terminal's stdout and stderr.

## Building it

```sh
# once
git clone https://github.com/emscripten-core/emsdk && cd emsdk
./emsdk install 7.0.5 && ./emsdk activate 7.0.5 && source ./emsdk_env.sh

# in this repository, from the root
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOSKEL_WEB_REPL=ON
cmake --build build-web -j"$(nproc)"
```

The tree produces three files that must travel together:

| file | what it holds |
| --- | --- |
| `oskel_repl.js` | the ES module factory, exported as `createOskelRepl` |
| `oskel_repl.wasm` | the engine |
| `oskel_repl.data` | the standard library, preloaded at `/std` |

`-fwasm-exceptions` is not optional: the compiler reports a rejected entry with
a C++ exception, Emscripten compiles those out by default, and without the flag
every `let` aborts the module instead of printing a diagnostic.

## The page's API

| export | answer |
| --- | --- |
| `oskel_repl_start()` | creates the session and prints the banner |
| `oskel_repl_feed(line)` | `0` ready, `1` the entry is still open, `2` the session asked to exit |
| `oskel_repl_continuation()` | non-zero when the next line continues the entry |

```js
import createOskelRepl from './oskel_repl.js';

const out = [];
const module = await createOskelRepl({
  noInitialRun: true,
  locateFile: (file) => new URL(file, import.meta.url).href,
  print: (line) => out.push(line),
  printErr: (line) => out.push(line),
});
module.ccall('oskel_repl_start', null, []);
if (module.ccall('oskel_repl_feed', 'number', ['string'], ['1 + 2']) === 0) {
  // out is ['3']
}
```

## What the browser does not have

The module is a host of its own, and three things a host needs are absent. Each
one is refused with a sentence rather than a crash:

- **No threads.** `import std.thread` is refused at the import, and the thread
  builtins are registered to raise, because constructing a `std::thread` without
  pthreads aborts the whole module.
- **No C library.** `extern "C"` is refused when the program is compiled:
  `dlsym` finds nothing, and a module that raised while binding its C symbols
  would leave the session's module tables half-written.
- **No file system and no `oskel build`.** A browser cannot read a path, so
  `:load` reports the missing file, imports resolve against the preloaded `/std`
  only, and the AOT backend -- which needs a linker -- is not part of the module.

The JIT is x86-64 machine code, so the session runs interpreted and says so once.
`platform()` answers `web`. `input()` reads end-of-input and returns `nil`.

## Publishing

`.github/workflows/pages.yml` builds `build-web` beside the AOT demos and copies
`oskel_repl.js`, `.wasm` and `.data` into `_site/repl/`, with `repl.html` as
`_site/repl.html`; the landing page links it. A push to `main` that touches
`src/`, `std/`, `CMakeLists.txt`, `hosts/wasm/` or the workflow republishes it,
so a merged change to the engine reaches the page without a release.

## Testing

`tests/run_web_repl.cjs` feeds `tests/repl/session.input` to the native REPL and
to the module and compares stdout and stderr line for line (the terminal's
prompt is removed: the page draws its own). The CI job `web-repl` builds both
sides and runs it; `ctest` cannot, because a native tree does not carry the
module.
