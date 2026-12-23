# Launch post (draft)

A draft for Hacker News, Lobsters and r/ProgrammingLanguages. It is a starting
point, not a script: the venues reward a person answering questions, so the
body below is what you post as the first comment, and the hours after the post
matter more than the post.

**Before posting:** the demo must be live (`.github/workflows/pages.yml` has
deployed), the release named in the post must exist, and the claims below must
still match the tree — re-read `docs/benchmarks.md` if a benchmark table was
regenerated since.

## Title

Pick one; Hacker News truncates at 80 characters and edits the title if it
looks like marketing.

- `Oskel: a dynamic language that runs the same source as a VM, a static binary, WASM and bare metal` (95 — too long, trimmed below)
- `Show HN: Oskel – one dynamic language, four backends, byte-identical output` (77)
- `Oskel: a small dynamic language with an AOT backend that matches its VM` (72)

The second one is the safest for HN: it says `Show HN`, it names the property
being shown, and it does not claim a category.

## Body (first comment)

> Oskel is a dynamically typed language I have been writing for a while: a C++17
> engine with a register bytecode VM, an x86-64 AOT backend, a WebAssembly
> backend and a bare-metal target, plus a real standard library and a
> declarative UI toolkit.
>
> The part I would like to show is not the language, it is the parity. The same
> source runs on the VM, compiles to a static ELF/PE with no libc, compiles to a
> `.wasm` module, and compiles to a multiboot kernel that boots under QEMU with
> nothing underneath — and the test suite compares the output of the compiled
> program with the VM's output byte for byte, on every fixture. Two builds of
> the same source are byte-identical, which is what makes the release matrix
> reproducible.
>
> A few other things that are unusual for a one-person language:
>
> - It writes its own ELF, PE and Mach-O. `oskelld` links a hosted binary, and
>   `--linker own` closes a macOS image with its own ad-hoc code signature, so
>   building a native binary needs no C toolchain.
> - `std.ui` is a declarative widget tree: widgets are maps, layout and the
>   display list are pure Oskel (so they compile for WASM), and two backends
>   paint them — SDL3 + Skia on the desktop, Canvas 2D in the browser. The
>   gallery in the demo is the same source as the desktop app.
> - Errors are values, not exceptions: `error(msg, code)`, `isError`, `pcall`,
>   `try expr` (`?`) and `expr catch default`.
> - Real OS threads with no GIL, and `async`/`await` whose scheduler is written
>   in the language itself.
>
> Demo (no install, the gallery compiled to WebAssembly): <PAGES_URL>
>
> The benchmarks against C, Rust, Go, Java, Python, Node and Lua are in the
> repo, including the rows where Oskel loses badly:
> <REPO_URL>/blob/main/docs/benchmarks.md
>
> It is 0.x. WebAssembly and bare metal are marked experimental, arm64 is
> new, and there is no debugger yet. The backlog is public and the gaps are
> written down instead of hidden.

## What to ask for

Asking a specific question is what turns a link into a thread. Pick one:

- Is the "typed signatures, still dynamic values" split a mistake, or the only
  defensible middle for a language that wants an AOT backend without a type
  system?
- Does anything here justify a new language rather than a library? (The honest
  answer is "the four backends and the UI", so say so.)
- For people who ship CLIs: does a static binary with no libc and no build
  system change your choice of language?

## Per-venue notes

- **Hacker News.** Link to the demo, not to the repository, and put the body
  above as the first comment immediately after submitting. Do not ask for
  upvotes. Expect the first comment to be "why not Lua/Rust/Zig" — the "Why
  Oskel" table in the README is the answer, and it is fine to quote it. The
  thread lives or dies in the first 90 minutes; answer everything, including
  the hostile comments, with a fact or a link.
- **Lobsters.** Title without `Show HN:`. Tags: `programming`, `compilers`,
  `wasm`. Lobsters dislikes link-only submissions, so the description field is
  where the body goes.
- **r/ProgrammingLanguages.** Flair it `[PL]` (or the day's "Show and tell"
  thread). They will ask about the type system and the memory model first: the
  answers are "annotations are hints that survive into the artifact but never
  change the code the VM runs" and "reference counting plus a cycle collector;
  the AOT backend uses a bump arena with a mark-and-sweep collector".
- **Do not post to all three at once.** Hacker News first; the other two a day
  later, with a link to the HN thread rather than a second copy of the pitch.

## After the post

- File every bug a commenter finds as a `docs/BACKLOG.md` item in the same
  session, not in a reply that scrolls away.
- If the demo is the bottleneck (load time, a browser that fails), say so in
  the thread and fix the page; a demo that does not load costs more than a slow
  one.
- Keep the release notes current for the next post; the second launch (0.8, or
  "the debugger") is easier than the first.
