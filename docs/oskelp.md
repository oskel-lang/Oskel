# oskelp — the project and package manager

`oskelp` is the Cargo of Oskel. It owns the project: a manifest, a lockfile,
dependency resolution, scaffolding and the build/run/test workflow. It is a
standalone executable, like `bindgen`: it links no engine code and drives
`oskel` (the development VM) and `oskelc` (the host compiler) as child
processes. The language, the bytecode, the VM and the AOT backend are untouched.

```text
oskelp new <dir>        scaffold a project
oskelp init [dir]       add a manifest to an existing directory
oskelp add <name>       add a dependency (registry, --path or --git)
oskelp remove <name>    remove a dependency from the manifest
oskelp package|pkg      compile the entry into a .oskpkg archive
oskelp publish          copy the package into the local registry
oskelp yank <name>      hide a published version from new selections
oskelp update [<name>]  move registry versions and Git refs in the lockfile
oskelp outdated         show the registry updates that are available
oskelp search [<text>]  list registry packages, optionally filtered by name
oskelp info <name>      list every published version of a package
oskelp build            compile a hosted binary to target/<name>
oskelp run              run the entry point on the VM (--native: build and run)
oskelp check            compile without running
oskelp test [<filter>]  run the tests under tests/
oskelp bench [<filter>] time the programs under benches/
                        (`--native` compiles and links them)
oskelp metadata         print the project graph as JSON
oskelp clean            remove target/ and .oskel/
oskelp tree             print the dependency tree
```

## Why a separate binary

`oskel` is the development engine and `oskelc` is the compiler; `oskelp` is the
project layer on top, exactly as `cargo` sits on `rustc`. Keeping it separate
means the engine carries no manifest, filesystem-layout or dependency policy,
`oskelc` stays a pure compiler, and the tool can be built and shipped on its
own. The sources live in `tools/`, outside the three `src/` globs, so `oskelp`
never ends up inside the engine.

## Project layout

```text
hello/
  oskel.toml                 the manifest
  oskel.lock                 the lockfile (generated, commit it)
  src/
    hello/
      main.oskl              the entry point
      greeting.oskl          another module of the same package
  tests/
    smoke.oskl               a test
  benches/
    arrays.oskl              a benchmark
  target/
    hello                    the native binary (generated)
  .oskel/
    deps/                    dependencies (generated)
      utils/
        text.oskl
    git/                     Git checkouts (generated)
  .gitignore                 /target and /.oskel
```

A workspace keeps one of those layouts per member and moves the generated
directories to the root:

```text
workspace/
  oskel.toml                 [workspace] members = ["alpha", "beta"]
  oskel.lock                 one lockfile for every member
  alpha/
    oskel.toml
    src/alpha/
  beta/
    oskel.toml
    src/beta/
  target/                    one target/ for every member
  .oskel/deps/               one dependency tree for every member
```

Every package lives under `src/<package>/`, and every import is qualified:

```oskel
import hello.greeting;          // src/hello/greeting.oskl
import { message } from hello.greeting;
import utils.text;              // .oskel/deps/utils/text.oskl
import std.math;                // the standard library
```

`oskelp` runs the compiler with `OSKEL_MODULE_ROOT=<project>/src` and
`OSKEL_PACKAGES=<project>/.oskel/deps`, so the two lookups agree on every
engine.

## Workspaces

A manifest may declare members instead of (or in addition to) its own package:

```toml
[workspace]
members = ["alpha", "beta"]
```

The directory that holds this manifest owns one `oskel.lock`, one
`.oskel/deps` and one `target/`; each member keeps its own `oskel.toml` and
`src/<member>/`. A member may depend on another member with a path dependency
(`alpha = { path = "../alpha" }`). A registry requirement that names a member
is rejected: the workspace copy is the one the build uses.

- At a virtual workspace root (no `[package]`), `build`, `check`, `test` and
  `bench` cover every member. Inside a member they cover that member, and
  `--package <name>` (`-p <name>`) selects a named one.
- `metadata` always describes the whole workspace; `--package` narrows the
  package list to one member and its dependency closure, and `--no-deps`
  skips resolution.
- `run`, `add`, `remove` and `publish` need exactly one member. They use
  `--package`, then the member the command was invoked from, then the only
  member; an ambiguous virtual root asks for `--package` instead of picking
  one arbitrarily.
- `update` and `outdated` always operate on the whole workspace graph.
- `clean` removes the workspace `target/` and `.oskel/`.
- A root manifest that has both `[package]` and `[workspace]` is itself a
  member and the default target; `-p <member>` selects another one.
- A member cannot itself be a workspace. Duplicate member names and missing
  member manifests are rejected when the workspace loads.

## The manifest: `oskel.toml`

```toml
[package]
name = "hello"
version = "0.1.0"
entry = "src/hello/main.oskl"
authors = ["Ada <ada@example.com>"]

[dependencies]
utils = { path = "../utils" }
text = "^1.0.0"
```

| Key | Required | Meaning |
|-----|----------|---------|
| `package.name` | yes | A valid Oskel identifier; it is the import prefix. |
| `package.version` | yes | `major.minor.patch`, with an optional `-suffix` or `+build`. |
| `package.entry` | no | Defaults to `src/<name>/main.oskl`. |
| `package.authors` | no | An array of strings. |
| `dependencies.<name>` | — | `{ path = "..." }`, `{ git = "...", rev/tag/branch = "..." }`, optionally `version = "..."`, or a version requirement string. |
| `annotations.processors` | no | Programs run over the project's annotation model before every command that compiles. |
| `annotations.output` | no | Where the processors write generated modules; defaults to `src/generated`. |

The parser is a deliberately small TOML subset: comments, `[section]` and
`[section.sub]` headers, basic strings with the usual escapes, integers,
booleans, arrays and inline tables. A string dependency is a registry
requirement (`utils = "^1.2.3"`) unless it names a repository
(`utils = "https://example.com/utils.git"`), in which case it is a Git
dependency with no ref. See below. An unknown key or section is a warning,
not an error, so a manifest written for a later version still loads.

## Dependencies

A path dependency is resolved relative to the manifest that declares it, and
the whole graph is resolved recursively:

- The dependency's own `oskel.toml` must name the same package as the key
  (`utils = { path = "../utils" }` needs `name = "utils"`).
- A `version` in the dependency table must equal the dependency's version
  exactly.
- The graph must be acyclic; a cycle is reported with its path
  (`a -> b -> a`).
- The package namespace is **flat**: one version of a package name per graph.
  Two different locations for the same name are an error, not a silent pick.
- Every dependency must have `src/<its-name>/`; its modules are copied to
  `.oskel/deps/<its-name>/` before the compiler runs.

`oskelp add utils --path ../utils` writes the dependency into
`[dependencies]`, then refreshes `oskel.lock` and `.oskel/deps` in the same
step; `oskelp remove utils` reverses it. `--path` is resolved against the
current directory and stored relative to the manifest, so the same command
works from the project root or through `--manifest-path`. The editor preserves
comments and line endings, refuses a multi-line entry it cannot delete safely,
and validates the dependency's manifest (its name, and `--version` when given)
before writing anything: a failed `add` leaves `oskel.toml` untouched. Adding
a dependency that is already present is a no-op; passing a different
`--version` for the same path, or a different ref for the same Git URL,
updates the entry.

A **Git dependency** names any repository whose root is an Oskel project:

```toml
[dependencies]
utils = { git = "https://example.com/utils", tag = "v0.1.0" }
text = { git = "https://example.com/text", branch = "main" }
tools = { git = "https://example.com/tools", rev = "0123456" }
```

`oskelp add utils --git <url> [--tag <tag> | --branch <branch> | --rev <rev>]`
writes that table, clones the repository into `.oskel/git/<name>/` and records
the resolved commit in `oskel.lock` as
`git+<url>[?tag=<tag>|?branch=<branch>|?rev=<rev>]#<commit>`. At most one ref
may be given; without one, the remote's default branch is used. `--version`
asserts the dependency's exact `[package] version`, like `--path`. A Git
dependency needs a name and the `git` executable (`$GIT`, or `git` on `PATH`);
a bad ref, a repository without `oskel.toml` and a missing `src/<name>/` fail
before the manifest is written.

A normal build **keeps the commit `oskel.lock` pins**, even when the branch or
tag has moved. `oskelp update [<name>]` drops the pin and resolves the ref
again, and `--locked` refuses a lockfile that no longer matches the manifest.
A repository is cloned in full; submodules are not fetched, and the package
must live at the repository root (a monorepo subdirectory is not supported
yet). Git is the only network transport `oskelp` uses; it serves both Git
dependencies and a Git-backed registry.

Without `--path` or `--git`, `--version` names a **registry requirement**:
`oskelp add utils --version "^0.1.0"` writes `utils = "^0.1.0"`, resolves it
from `$OSKEL_REGISTRY` and refreshes the lockfile and `.oskel/deps`. A
registry add needs a name (there is no path manifest to derive it from); an
unsatisfiable requirement fails before the manifest is written. When
`--version` is omitted, `add` reads the registry, takes the highest
**release** and writes a caret requirement (`^0.2.0`). A package that has only
prereleases is not picked implicitly: pass the exact prerelease version
(`--version 0.2.0-beta.1`), because a caret requirement over a prerelease is
ambiguous.

`.oskel/deps` is regenerated on every build, so a dependency that changes on
disk is picked up. A Git checkout is kept under `.oskel/git`; a normal build
reuses it and the commit `oskel.lock` pins. Both are generated output and
belong in `.gitignore`.

### Registry dependencies

`$OSKEL_REGISTRY` names either a **local directory** or a **Git repository**.
A repository is cloned under `<project>/.oskel/registry/<sha256>` and then read
exactly like a local directory, so a public registry needs no separate server
and no HTTP/TLS stack in the tool. A normal build reuses the cached checkout;
`add`, `update`, `outdated`, `search` and `info` fetch and check out the
repository's current default branch first.

The clone is **shallow, blob-filtered and sparse** (`--depth 1 --filter=blob:none
--sparse`), and the index it reads is the Git tree itself. Package and version
names are tree objects, so listing them needs no package content: a registry of
300 packages x 3 versions lists in milliseconds with a working tree holding 900
manifests and not one `.oskl`. The sources of a version are fetched when a
resolution picks it, and only then.

That is why there is no `index.json`: an index file beside the packages is
derived state a publisher has to regenerate, and a package published without
regenerating it would be invisible. A tree cannot disagree with the content it
describes.

The rule that follows is **readers are sparse, publishers are full**.
`publish` and `yank` write, so they refuse a sparse clone by name and ask for a
full one; a reader never needs to write.

A local directory is read in place and is never sparse. A `file://` repository
is served by the local Git, which honours `--filter` only when
`uploadpack.allowFilter` is set; a server without it answers a full clone, which
is slower but correct.

The layout is the same tree `oskelp publish` writes:

```text
$OSKEL_REGISTRY/
  utils/
    0.1.0/
      oskel.toml
      src/utils/text.oskl
    0.2.0/
      oskel.toml
      src/utils/text.oskl
```

A dependency declared as a string is resolved by:

- Reading the requirement: an exact version, `^`, `~`, `>=`, `>`, `<=`, `<`,
  `=`, `*`/`x` wildcards, and a comma- or space-separated conjunction of
  those (`>=1.0.0 <2.0.0`). A prerelease is selected only by an exact
  requirement for it (`1.2.3-beta.1`), never by a range.
- Listing `<registry>/<name>/<version>/` and keeping the highest version that
  satisfies the requirement.
- Preferring the version in `oskel.lock` when it still satisfies the
  requirement and still exists. A normal build therefore **does not** upgrade
  a registry dependency; `oskelp update` moves the pin.
- Loading the entry's `oskel.toml` and checking that it names the dependency
  and the directory version.

The registry is a flat namespace, like the rest of the graph: one version per
package name. If two parents require incompatible versions, the resolver
reports the version it already selected and the requirement that rejects it;
it does not backtrack to a lower version. Publish a compatible version, or
relax the requirements.

`oskelp publish` copies `oskel.toml` and `src/` into
`<registry>/<name>/<version>/`, refusing to overwrite an existing version. A
package with a **path** dependency cannot be published: the consumer would
resolve that path relative to the registry copy. Publish the dependency and
depend on its version first. A **Git** dependency is kept in the published
manifest, so the consumer resolves the same repository and commit; it needs
`git` and network access. A package that depends on itself is refused too.

`oskelp yank` writes `<registry>/<name>/<version>/.yanked`, which hides that
version from every new selection: `add`, `update` and `outdated` ignore it. The
files are not deleted, and a lockfile that already pins the yanked version keeps
building, so withdrawing a release does not break an existing project. A
`--precise <version>` that names a yanked version fails instead of silently
choosing another one. `--undo` removes the marker; both directions are
idempotent, so repeating the command is safe.

### Publishing in one command

A registry is a Git repository, so a write is four steps: copy the files, stage
them, commit them, push them. `--commit` and `--push` make it one command, and
they do not invent an authentication model: **the credentials are Git's**, so
`oskelp` never asks for a token and never stores one, and a `--push` succeeds
exactly where `git push` in the same checkout would.

```sh
git clone https://github.com/oskel-lang/oskel-registry.git ../oskel-registry
oskelp publish --registry ../oskel-registry --push
oskelp yank pkgdemo --version 0.1.0 --registry ../oskel-registry --push
```

- `--commit` records **exactly the paths this command wrote** --
  `<name>/<version>/` for `publish`, the `.yanked` marker for `yank` -- with a
  pathspec commit. Another edit in the checkout stays uncommitted instead of
  riding along on the publication, which is what makes a shared clone safe to
  publish from.
- The subject is `publish <name> <version>` (`yank`/`un-yank <name> <version>`);
  `--message <text>` names another, and needs `--commit`.
- `--push` implies `--commit`: a commit that was never made cannot be sent. It
  pushes the current branch to its upstream, so the clone must have one.
- Both flags refuse **before** the copy: `--commit` on a directory that is not a
  Git checkout exits 64 and writes nothing, instead of leaving a version
  published and uncommitted.
- A write that changes nothing commits nothing: repeating a `yank` (or an
  `--undo` that finds no marker) exits 0 and makes no commit.
- `GIT_TERMINAL_PROMPT=0` is set when the caller left it unset, so a missing
  credential fails with the reason instead of blocking an unattended publish.

`oskelp update` re-resolves without the pin for the named package, or for
every package when no name is given, writes `oskel.lock` and refreshes
`.oskel/deps`. For a Git dependency it fetches the configured ref again and
moves the commit pin; a tag or rev that still names the same commit is
unchanged. It prints `updated utils 0.1.0 -> 0.2.0` (or
`everything is up to date`). A named package must be a direct dependency or
already present in the lockfile. `--precise <version>` pins that package to
exactly one published registry version (a downgrade inside the requirement is
allowed) and fails when the version is missing, is not a registry dependency,
or falls outside the manifest requirement; it never silently falls back to
another version. `oskelp outdated` reads the lockfile, compares each registry
package with the registry, and prints the highest version still allowed by a
direct requirement plus a note when a newer version needs a manifest change:

```text
utils 0.2.0 -> 0.2.1 (^0.2.0); latest 0.3.0 needs a new requirement
```

It exits `0` whether or not updates exist; a script that wants to fail on an
outdated lock should inspect the output. `outdated` reports registry packages
only; a Git dependency is moved with `update`.

## The lockfile: `oskel.lock`

`oskelp build`, `run`, `check`, `test`, `add`, `remove` and `update` write
the lockfile when it is missing or stale:

```toml
# Generated by oskelp. Do not edit by hand.
version = 1

[packages.utils]
version = "0.1.0"
source = "path+../utils"

[packages.text]
version = "1.0.0"
source = "registry+text@1.0.0"
checksum = "sha256:6f1c..."

[packages.gitutil]
version = "0.2.0"
source = "git+https://example.com/gitutil?tag=v0.2.0#0123456789abcdef0123456789abcdef01234567"
```

Commit it. A `registry+<name>@<version>` source pins the registry version: a
build reuses it while it still satisfies the manifest, and `oskelp update`
moves it. The same entry records a SHA-256 of the published copy (its manifest,
`src/` and annotation processors), so a registry directory edited after
publication no longer passes for the version the lock names. A path dependency
is not hashed: its content is a working tree, and an edit is the change the next
build is meant to pick up. A Git dependency pins its commit: a build checks that
commit out and leaves a moved branch alone until `oskelp update` resolves it
again.

`--locked` makes the commands refuse to change the lockfile: a missing entry, a
version drift, a moved path, a changed registry or Git source, a changed
registry checksum (or an entry without one) or an entry the manifest no longer
needs fails with the exact reason. The check runs on every resolution, not only under
`--locked`, so an edited registry copy is reported before the build reads it.
A lockfile written before checksums existed is upgraded by the next build
without `--locked`; `--locked` refuses it until that has happened. `--locked`
never writes the lockfile.

## The build cache

`oskelp build` (and `run --native`) does not recompile a program that has not
changed. The compiler writes the files it read (`oskelc --deps-file`): the root
source, every module the program imports and every standard library module those
pull in. `oskelp` keeps a copy of each of them beside the binary, in
`target/.oskelp/<name>/`, together with the entry that describes the build:
the compiler binary, its size and modification time, the target, the mode, the
linker, the emitted artifact kind (`--emit-object` and `--emit-shared`
included), the header path, the entry path, the output path and the size of the
artifact it wrote.

A build is skipped when all of that still matches -- and, for a library build,
when the requested header is still on disk. It prints

```text
up to date target/hello
```

instead of `built target/hello`. Anything else rebuilds: an edited source, an
edited dependency, an edited `std` module, a different `--target`, `--mode`,
`--linker`, `--emit-object`, `--emit-shared` or `--emit-header`, a newer
compiler or linker, a missing artifact or a missing header. `oskelp clean`
removes `target/`, and the cache with it, so it is the way to force a rebuild.

The comparison is on **contents**, not on modification times. An Oskel source is
small enough to compare byte for byte, and a timestamp has one-second
granularity: an edit that keeps the file's size and lands in the same second as
the previous build would pass a timestamp check and leave a stale binary. Two
consequences are worth knowing:

- touching a file without changing it is a cache hit, not a rebuild;
- a `git checkout` that rewrites the same contents keeps the cache valid.

The standard library is covered like any other input, because the compiler lists
the `std` modules it loaded. Rebuilding the engine itself invalidates the cache
too: the compiler's size and modification time are part of the entry.

The cache never decides whether a build succeeds: a program that does not
compile has no entry, so the next build compiles it again and reports the error.

`--deps-file` is part of the compiler's command line, so the `oskelc` (or
`oskel`) that `oskelp` drives has to accept it. Against an older engine the
build answers a usage error, and `oskelp` builds once without the list instead
of failing; no entry is kept, so such a project always rebuilds. The compiler
and the project manager ship together, so this only affects a hand-installed
engine.

## Build profiles

There is exactly one build profile. `oskelp build` has no `--release` and no
`--debug`, and `target/<name>` is the only output, so there is nothing to pick
between: the AOT backend has no optimization level to select, and a flag that
changed nothing would be a cosmetic lie. A Cargo user looks for `--release` by
habit, so its absence is stated here and in `oskelp --help` rather than left to
be discovered: an absent flag is honest, a silent no-op that suggests a
difference the image does not have is not. When the backend grows an
optimization level, the flag arrives with it and this section goes away.

## Annotation processing

A user `@interface` is compile-time metadata: the compiler validates every use
and then erases it, so no run time can read it. A project that wants code out
of those annotations declares a processor, and `oskelp` hands it the model the
compiler produced:

```toml
[annotations]
processors = ["processors/routes.oskl"]
output = "src/generated"
```

Before every command that compiles (`build`, `run`, `check`, `test`, `bench`)
`oskelp` does the following, per package:

1. clears `output`, which belongs to the processors;
2. runs `oskel --annotations-json` once per module under `src/`, writing one
   model per file into `target/annotations/` (`src/app/routes.oskl` becomes
   `target/annotations/app/routes.json`);
3. merges them into `target/annotations/annotations.json`, a document with
   `formatVersion`, `package`, `modules` (each module's own model, verbatim)
   and `generated` (`{module, processor}` for every module a processor wrote);
4. runs each processor in order, with the same `OSKEL_MODULE_ROOT` and
   `OSKEL_PACKAGES` the compiler gets, and fails the command if one exits
   non-zero;
5. repeats from step 2 while the round changed `output`, up to eight rounds.

A processor is an ordinary Oskel program -- top-level code, not a `main`
function -- that receives two arguments:

```oskel
let argv = args();   // argv[0]: the model, argv[1]: the output directory
```

It reads the JSON with `std.json` and writes the modules it generates into
`argv[1]`. Because `output` lives under `src/`, those modules are ordinary
modules of the package: with the default, `src/generated/routes.oskl` is
imported as `import generated.routes;`. A module file name in PascalCase is a
class module and must export exactly one public name, so a generated namespace
module uses a lowercase name.

A package that another package imports must generate **inside `src/<name>/`**
(`output = "src/annlib/generated"`): a dependency exposes exactly its own
`src/<name>/` directory, materialised as `.oskel/deps/<name>/`, so a module
outside it never reaches a consumer. The default suits an application, whose
modules no one imports. `oskelp publish` runs the processors before copying, so
the published `src/` carries current generated modules, and it ships the
processor files with them, so the published package still builds on its own; a
processor outside the package directory cannot travel and is refused.

The query is available on its own, which is how a processor is debugged:

```sh
oskelp annotations                # the merged document on stdout
oskelp annotations --output m.json
oskelp annotations --package beta
```

It reports the **sources**: it runs no processor, leaves a previous run's
generated modules out of `modules`, and therefore prints an empty `generated`
list. The model of a build, under `target/annotations/annotations.json`, is the
one that carries the rounds' generated modules and their `generated` entries.

Nothing is generated when the section is absent, so a project that does not use
annotations behaves exactly as before. The output directory must be strictly
inside `src/`: it is the only module root, so a generated module anywhere else
could not be imported, and a value naming `src/` itself would be deleted
wholesale by the refresh.

The pass runs in **rounds**, so a processor may consume another processor's
output: a module generated in one round is an ordinary module of the model the
next round collects. A processor never reads back its *own* output -- the
document it receives leaves out the modules it wrote, which the `generated`
list names -- so one pass cannot feed itself. A round whose processors leave
`output` byte for byte unchanged ends the pass; a processor that keeps
generating new modules is stopped after eight rounds with
`annotation processing did not settle after 8 rounds: a processor keeps
generating new modules` and exit 1, rather than looping forever. A chain of
processors therefore settles after one more round than its longest chain of
generated-module dependencies.

## Commands

Every project command -- `build`, `run`, `check`, `test`, `bench`, `metadata`,
`clean` and `tree` -- accepts `--locked`, `--package`, `--target`, `--mode` and
`--manifest-path`, and each uses only what it needs: `check`, `clean`, `tree` and
`metadata` ignore `--target` and `--mode`, so one command line can be reused
across commands. An option a command does not accept at all is an unknown
option.

### `oskelp new <dir>`

Creates the layout above: a manifest, `src/<name>/main.oskl`, a
`src/<name>/greeting.oskl`, a `tests/smoke.oskl` and `.gitignore`. The package
name comes from the directory: `-`, `.` and space become `_`, other invalid
characters are dropped, and a result that starts with a digit is rejected
(pass `--name` to choose one). `--vcs git` runs `git init`.

### `oskelp init [dir]`

Adds the same layout to an existing directory. It refuses to overwrite an
existing `oskel.toml` and leaves existing source files alone. It takes the same
`--name` and `--vcs git` as `new`, and the name otherwise comes from the
directory.

### `oskelp add <name> --path <path> [--version <v>] [--package <name>]`

### `oskelp add <name> --git <url> [--rev <rev> | --tag <tag> | --branch <branch>] [--version <v>] [--package <name>]`

### `oskelp add <name> [--version <requirement>] [--package <name>]`

Adds a dependency to `[dependencies]`, creating the section when the manifest
has none. With `--path`, the name may be omitted
(`oskelp add --path ../utils`) and is then read from the dependency's
`oskel.toml`; `--version` asserts the dependency's exact version. `--git`
takes a repository URL and an optional `--rev`, `--tag` or `--branch`, and
`--version` asserts the package's exact version; a failed clone or an unknown
ref leaves `oskel.toml` untouched. `--path` and `--git` are mutually
exclusive. Without either, `--version` is a registry requirement
(`^0.1.0`, `~1.2.3`,
`>=1.0.0 <2.0.0`, `1.2.*`, …) and the package is resolved from
`$OSKEL_REGISTRY`. Without `--version`, the latest published release becomes
the requirement (`utils = "^0.2.0"`); a prerelease-only package needs an
explicit version. Adding a registry dependency that is already present
refreshes its requirement to the latest release, as `cargo add` does. The
command resolves the new graph before it writes, then
refreshes `oskel.lock` and `.oskel/deps`; a name mismatch, a self-dependency,
a cycle, a missing manifest or an unsatisfiable requirement fails without
touching `oskel.toml`. In a workspace, `--package <name>` chooses the member
to edit; without it the command uses the member it runs in, or the only
member, and asks for `--package` when the root has several.

### `oskelp remove <name> [--package <name>]`

Removes the dependency from `[dependencies]` and refreshes `oskel.lock` and
`.oskel/deps`. It refuses a dependency that is not declared, and refuses to
delete an entry that spans multiple lines (edit that one by hand). A package
still required transitively by another dependency stays in the lockfile.
`--package` selects a workspace member exactly as it does for `add`.

### `oskelp search [<text>]`

Lists the packages in the active registry, one `name latest` per line. A
Git registry is refreshed first. The optional text is a case-insensitive
substring of the package name; no match prints `no packages match '<text>'`
and exits `0`. It reads the registry only, so it works outside a project when
`--manifest-path` is not needed.

### `oskelp info <name>`

Prints the package name and every published version, newest first, marking a
yanked version. A Git registry is refreshed first. An unknown package is a
registry error (exit `1`), and an invalid name is a usage error (exit `64`).

### `oskelp package|pkg [--output <file>] [--package <name>]`

Compiles the package's entry into a `.oskpkg` archive with `oskelc -pkg`. The
default path is `target/<name>-<version>.oskpkg` (the workspace `target/` at a
workspace root), and `--output` names another file. The archive is a stored
ZIP: `META-INF/MANIFEST.MF`, `bin/main.oskc`, and the `README.md`/`resources/`
beside the entry (or at the project root) when they exist. `oskel <file>.oskpkg` runs the entry chunk.
Annotation processors run before the compile, so the archive carries their
generated modules. In a workspace, `--package` selects the member to package.

### `oskelp publish [--registry <dir>] [--package <name>]`

Copies `oskel.toml` and `src/` to
`<registry>/<name>/<version>/`, where `<registry>` is `--registry` or a local
`$OSKEL_REGISTRY`. It refuses a Git registry, because publishing has no
authentication model yet; clone the repository and pass its directory. It
refuses an existing version (versions are immutable), a package with a path
dependency, a package that depends on itself, and a missing entry or
`src/<name>/` directory. The registry directory is created on demand. In a
workspace, `--package` selects the member to publish.

A package with annotation processors is processed before it is copied, so the
published `src/` carries the generated modules a consumer imports, and the
processor files are copied beside them (see
[Annotation processing](#annotation-processing)).

### `oskelp update [<name>] [--precise <version>]`

Re-resolves the graph without the lockfile pin for `<name>`, or without any
pin when no name is given, then rewrites `oskel.lock` and refreshes
`.oskel/deps`. A registry package moves to the newest version its requirement
allows; a Git dependency fetches its configured ref again and moves the commit
pin. It prints each change (`updated utils 0.1.0 -> 0.2.0`) or
`everything is up to date`. `<name>` must be a direct dependency or already
present in the lockfile. `--precise <version>` requires `<name>` and pins it
to exactly that published registry version; the version must exist and satisfy
the manifest requirement, and a path or Git dependency is rejected because it
has no registry version. `--precise` never falls back to another version, so a
typo or an out-of-range version fails instead of silently picking the newest
one. In a workspace, `update` rewrites the one root `oskel.lock` and accepts a
name declared by any member; `--precise` still rejects a path dependency,
including a workspace member.

### `oskelp outdated [--manifest-path <file>]`

Compares the lockfile with `$OSKEL_REGISTRY` (refreshing a Git registry first)
and prints every registry dependency that can move. A direct dependency shows
the highest version still allowed by its requirement, plus the newest version
when that one needs a manifest change:

```text
utils 0.2.0 -> 0.2.1 (^0.2.0); latest 0.3.0 needs a new requirement
helper 1.0.0 -> 1.1.0
```

A transitive dependency has no requirement in the root manifest, so it shows
the registry's latest version. When everything is current it prints
`All registry dependencies are up to date.` The command only reads the
manifest and the registry; it does not write the lockfile. It exits `0` in
both cases. In a workspace it reports the whole graph; a direct requirement
comes from the member that declares it (distinct requirements are listed
together).

### `oskelp yank <name> --version <version> [--undo] [--registry <dir>]`

Writes or removes a `.yanked` marker in `<registry>/<name>/<version>/`. A
yanked version is skipped by `add`, `update` and `outdated`, while an existing
lockfile pin keeps working; `update --precise` that names a yanked version
fails instead of silently choosing another.

### `oskelp build [--target <name>] [--mode <name>] [--linker host|own] [--emit-object | --emit-shared] [--emit-header <file>] [--verbose] [--locked] [--package <name>]`

Resolves the graph, writes or checks the lockfile, materialises
`.oskel/deps`, and runs `oskelc` on the entry point. A build without an explicit
`--target` is **hosted**: `--mode freestanding` and an explicit target keep the
engine's own default. The binary is `target/<name>` (`target/<name>.exe` for a
Windows target). `--target` and `--mode` are passed through to the compiler;
see `oskelc`'s flags.

Every phase is reported, so a compile is never a silent pause:

```text
resolving dependencies
compiling hello (target host, mode hosted)
linking target/hello (own linker)
built target/hello (177.4 kB, 0.01 s)
```

`--verbose` also prints the resolution steps, the exact compiler and linker
command lines, each phase's time and the number of inputs the compiler read
from `--deps-file`.

On x86-64 the default linker is `auto`: `oskelc --emit-object` writes a
relocatable object and `oskelld`, the project's own linker, closes it. If the
own linker cannot close the image (the UI and TLS runtimes add bundled
libraries it does not know), `oskelp` warns and retries the compiler's own host
link step, so the same command still builds the program. `--linker host` skips
the own linker; `--linker own` forces it and reports its failure instead of
falling back. On another host the default is the host linker, and the same
phases are reported as `linking target/hello (host linker)`.

`--emit-object` stops at the relocatable object (`target/<name>.o`, or
`target/<name>.obj` for a Windows target), which is the artifact a C program
links against. `--emit-shared` closes the same object into a shared library
through the host C compiler: `target/<name>.so` on Linux, `.dylib` on macOS and
`.dll` on Windows. `--emit-header <file>` writes the C header of the module's
`export fn` list beside a library build; a relative path is resolved against the
directory the command runs in, and the build prints the header it wrote:

```text
compiling hello (target host, mode hosted, shared library)
built target/hello.so (193.2 kB, 0.02 s)
header target/hello.h
```

`--emit-object` and `--emit-shared` are mutually exclusive, and both require a
hosted image, so an unspecified `--mode` becomes `hosted`; a named freestanding
mode is a usage error. `--emit-header` requires one of the two, because a header
beside an executable would declare symbols the image does not export.
`--emit-shared --linker own` is accepted: on x86-64 Linux, Windows and macOS
the own linker writes the shared library (ELF, DLL or dylib) itself, and every
other target refuses by name, so the compiler is the one that decides. `--linker own` and `--emit-object` are
mutually exclusive: the first stops at the object, the second closes an
executable.

There is one build profile -- no `--release` and no `--debug`; see
[Build profiles](#build-profiles).

If `oskelc` is not installed, `oskelp` falls back to `oskel build`, which starts
`oskelc` with the same arguments (so `$OSKELC` names the compiler either way).
At a virtual workspace root it builds every member into the shared `target/`;
`--package` narrows it to one.

A build whose inputs did not change is not run again: it prints
`up to date target/<name>` instead of `built target/<name>`. See
[the build cache](#the-build-cache).

### `oskelp run [--native] [--target <name>] [--mode <name>] [--linker host|own] [--verbose] [--locked] [--package <name>] [-- <args>...]`

Runs the entry point on the VM (`oskel`), which is the fast development loop.
`--native` builds first and runs the native binary, with the same phases and
the same `--linker`/`--verbose` choices as `oskelp build`; `--linker` requires
`--native`, because the VM path runs no linker. The build progress goes to
**stderr**, so the command's stdout is exactly the program's output; the same
holds for the VM path. Arguments after `--` are passed to the program. In a
workspace it needs one member: `--package`, the member it runs in, or the only
member.

### `oskelp check [--locked] [--package <name>]`

Runs `oskel -c` on the entry point, so syntax, type and import errors are
reported without executing anything. At a virtual workspace root it checks
every member.

### `oskelp test [<filter>] [--native] [--target <name>] [--mode <name>] [--linker host|own] [--verbose] [--locked] [--package <name>]`

Runs every `.oskl` file under `tests/`, recursively, in sorted order. A file
that declares `@Test` functions is a **test module**: each function is one test,
run in its own process, so a panic in one test does not stop the others and the
file's top-level setup is re-run for every test. A file without `@Test`
functions keeps the original whole-program contract: it passes when its process
exits with `0`.

```oskel
// tests/smoke.oskl
import { message } from hello.greeting;

@Test
fn greets() {
  let text = message("test");
  if (text != "Hello, test!") {
    panic("expected 'Hello, test!', got '${text}'");
  }
}
```

`@Test` is a built-in attribute, not a user annotation. It is accepted only on
a top-level `fn` with no parameters and a `void` (or omitted) return type; the
name `Test` is reserved and cannot be declared with `@interface`. The function
is ordinary code, so the VM and the AOT backend compile the same call.

The output names the source and the function, which is what a CI log needs to
identify a failure:

```text
test tests/smoke.oskl::greets ... ok
test tests/attributes.oskl::fails ... FAILED (exit 70)
test result: FAILED. 3 passed; 1 failed
```

`oskelp test <filter>` runs only the tests whose file path or `@Test` name
contains `<filter>` (a case-sensitive substring), like `cargo test <filter>`. A
filter that matches a file path selects every `@Test` in that file; a file
without `@Test` is one whole-program test selected by its path. The summary
reports how many tests were left out, and a filter that matches nothing exits
`0`:

```text
test tests/smoke.oskl::greets ... ok
test result: ok. 1 passed; 0 failed; 3 filtered out
```

A file can also use the `std.test` framework instead of `@Test`. It is an
explicit runner written in Oskel, so it needs no annotation processor: `run`
registers the suites and cases, `std.test` catches each failure with `pcall`,
prints the per-case report and exits `1` when something failed.

```oskel
// tests/arithmetic.oskl
import { run, test, beforeEach, assertEqual } from std.test;

run("arithmetic", () => {
  var value = 0;
  beforeEach(() => { value = 1; });

  test("adds", () => {
    assertEqual(2, value + 1);
  });
});
```

A file that uses `run` has no `@Test` functions, so `oskelp test` runs it as a
whole program; its exit code is the result. A filter selects the file by its
path but cannot select its internal cases, which exist only at run time.
`std.test` also provides nested `suite`, `beforeAll`/`afterAll`,
`beforeEach`/`afterEach`, `assertTrue`, `assertFalse`, `assertNotEqual`,
`assertNil`, `assertNotNil`, `assertContains`, `assertNotContains`,
`assertPanics` and `fail` (see `docs/language.md` §12.29). Do not mix `@Test`
and `run` in one file.

`--native` compiles each generated runner with `oskelc` and runs the binary,
which is the AOT parity check. Each compile reports its source and case before
the test line, and `--verbose` adds the exact command line and phase time:

```text
compiling tests/smoke.oskl::greets (target host, mode hosted, object)
linking target/tests/smoke_oskl.greets (own linker)
test tests/smoke.oskl::greets ... ok
```

The same `auto` linker a project build uses applies here: the object is closed
by `oskelld` on x86-64 and the host linker is the fallback. `--linker own`
forces the own linker and `--linker host` forces the host linker; either
requires `--native`. A test image that needs a bundled or extra library uses
the host fallback automatically. At a virtual workspace root it
tests every member; `--package` narrows it.

A test imports the package under test, not a sibling test file:
`import { message } from hello.greeting;` works because the module root is
`src/`.

`oskelc --list-tests <file.oskl>` prints the same names for tooling; `oskelp`
uses it to discover tests without linking the engine. A file with no `@Test`
functions prints nothing.

### `oskelp bench [<filter>] [--native] [--linker host|own] [--verbose] [--iterations <n>] [--target <name>] [--mode <name>] [--locked] [--package <name>]`

Runs every `.oskl` file under `benches/`, recursively, in sorted order, and
reports the best wall-clock time of `--iterations` runs (default `1`). A bench
file is an ordinary whole program: there is no `@Bench` annotation and no
harness API, so the compiler and the VM stay untouched. The harness times the
process, including the VM or binary startup; a benchmark that needs a tighter
measurement can time its own loop with `clock()` and print the result.

```oskel
// benches/arrays.oskl
var total = 0;
for i in 0..100000 {
  total += i;
}
print("sum=${total}");
```

```text
sum=4999950000
bench benches/arrays.oskl ... ok (42.17 ms)

bench result: ok. 1 benchmark; 0 failed
```

A benchmark that exits non-zero is reported as `FAILED (exit <code>)`, the
remaining files still run, and the command exits `101`; a compile failure in
`--native` is reported the same way with `compile exit <code>`. `--native`
compiles each file once with `oskelc` (falling back to `oskel build`) into
`target/benches/` and times the binary, not the compiler. The filter is a
case-sensitive substring of the file path, like `oskelp test`; a filter that
matches nothing exits `0` and the summary reports `N filtered out`. At a
virtual workspace root the command covers every member; `--package` narrows it
to one.

### `oskelp metadata [--no-deps] [--format-version 1] [--locked] [--package <name>]`

Prints a stable JSON description of the project for editors, scripts and other
tools. The schema is deliberately small:

```json
{
  "version": 1,
  "workspace_root": "/work/ws",
  "target_directory": "/work/ws/target",
  "workspace_members": ["alpha", "beta"],
  "packages": [
    {
      "name": "beta",
      "version": "0.1.0",
      "manifest_path": "/work/ws/beta/oskel.toml",
      "source": null,
      "dependencies": [
        {
          "name": "alpha",
          "version": "0.1.0",
          "path": "/work/ws/alpha",
          "requirement": null,
          "source": "path+alpha"
        }
      ],
      "targets": [
        {"kind": "bin", "name": "beta", "src_path": "/work/ws/beta/src/beta/main.oskl"},
        {"kind": "test", "name": "smoke", "src_path": "/work/ws/beta/tests/smoke.oskl"},
        {"kind": "bench", "name": "arrays", "src_path": "/work/ws/beta/benches/arrays.oskl"}
      ]
    }
  ],
  "resolve": {
    "root": "beta",
    "nodes": [
      {"name": "alpha", "version": "0.1.0", "dependencies": []},
      {"name": "beta", "version": "0.1.0", "dependencies": ["alpha"]}
    ]
  }
}
```

The example is `oskelp metadata --package beta`; `packages` shows only
`beta` for brevity, and the real array also contains `alpha`, its dependency.
Every path uses forward slashes, so the output is the same shape on Linux,
Windows and macOS. `source` is `null` for a workspace member; with resolution
enabled it is `path+<path relative to the workspace root>` for a path
dependency, `registry+<name>@<version>` for a registry package and
`git+<url>...#<commit>` for a Git repository.
`--no-deps` leaves dependency sources `null` because it does not resolve. A
`test` or `bench` target's `name` is its path under `tests/` or `benches/`
without `.oskl`; `bin` uses the package name.

Without `--no-deps`, the command resolves the dependency graph, writes
`oskel.lock` when needed and never materialises `.oskel/deps`. `--locked`
verifies the lockfile instead of writing it. With `--no-deps` it only reads
the manifests: no registry access, no lockfile change, no `.oskel/deps`, and
`resolve` is `null`. With resolution enabled, `--package` keeps the named
member and its dependency closure in `packages` and sets `resolve.root` to it
(with `--no-deps`, just the named member); `workspace_members` still lists
every member. `--format-version` currently accepts only `1`; another
value is a usage error (`64`). A manifest or lockfile that cannot be read is
`66`, and an unresolved dependency is `1`.

### `oskelp annotations [--package <name>] [--output <file>]`

Prints the project's annotation model: one document with `formatVersion`, the
package name and every module's own model (`annotations` and `uses`), in source
order. It is the exact input a processor receives, so it is the way to debug
one. The per-module models and the merged document are written under
`target/annotations/`; `--output` also writes the document to a file. The
command resolves the dependency graph like a build but runs no processor, and
it needs `--package` in a workspace with several members. A module that cannot
be compiled is reported and the command exits with the compiler's status.
See [Annotation processing](#annotation-processing) for the manifest table and
the processor contract, and [annotations.md](annotations.md) for the schema.

### `oskelp fmt [--check] [--package <name>]`

Runs `oskel-fmt` over every `.oskl` file in the package -- `src/`, `tests/`,
`benches/`, annotation processors and any other source directory. The default
rewrites the files in place; `--check` reports the files that would change and
exits `1` without writing. `target/`, `.oskel/` and `.git/` are never
formatted.

At a virtual workspace root it formats every member, or one with `--package`.
`oskelp` looks for `oskel-fmt` beside the engine named by `$OSKEL`/`$OSKELC`,
then on `PATH`; `$OSKEL_FMT` overrides the path.

```text
checking demo (4 files)
src/demo/ugly.oskl
```

### `oskelp clean`

Removes `target/` and `.oskel/`. In a workspace it removes the root copies.
`target/` holds the build cache as well, so a `clean` is also the way to force
a rebuild.

### `oskelp tree [--package <name>]`

Prints the dependency tree:

```text
hello v0.1.0
`-- utils v0.1.0
```

At a virtual workspace root it prints every member under one header; in a
member or with `--package` it prints that member's tree.

### `--manifest-path <file>`

Every project command accepts `--manifest-path <file>` and runs from the
manifest's directory, so a script does not have to `cd` first:

```sh
oskelp build --manifest-path ../hello/oskel.toml
```

## Worked example: `examples/ledger`

The repository ships a complete project built with `oskelp new`:
`examples/ledger` is a double-entry accounting command line. It has a manifest,
a lockfile, `src/ledger/` modules and a `tests/` suite, and it uses only the
standard library.

```sh
oskelp run --manifest-path examples/ledger/oskel.toml      # the demo
oskelp test --manifest-path examples/ledger/oskel.toml     # the project's tests
oskelp build --manifest-path examples/ledger/oskel.toml    # target/ledger
```

The demo prints a trial balance, an income statement and a balance sheet. The
commands add accounts, post balanced entries, import and export CSV, and
persist the ledger as JSON; `examples/ledger/README.md` documents them. The
same project has a second manifest, `oskel.ui.toml`, for the windowed dashboard
(`oskelp run --manifest-path examples/ledger/oskel.ui.toml`); the CLI manifest
never imports SDL or Skia, so the freestanding build is unchanged. The
`oskelp.example_ledger` CTest drives the real binary through the same workflow
and compares the VM and native trial balances byte for byte; it also checks
that both manifests compile.

## Worked example: `examples/baremetal-hello`

A second complete project, also created with `oskelp new`, is a multiboot
kernel for the bare-metal target:

```sh
oskelp build --target x86_64-freestanding-sysv \
  --manifest-path examples/baremetal-hello/oskel.toml
cd examples/baremetal-hello && ./scripts/run-qemu.sh
```

The Oskel code reads the multiboot memory map, CPUID, the TSC and the CMOS
real-time clock, waits for the PIT interrupt and prints a boot report over
COM1. `oskelp test` still runs the pure formatting tests on the development
VM; only `oskelp build --target x86_64-freestanding-sysv` produces the kernel.
The `oskelp.example_baremetal` CTest checks and tests the project, builds the
image and boots it under QEMU when `qemu-system-x86_64` is available. See
`examples/baremetal-hello/README.md` for the hardware details.

## The implementation (`tools/oskelp`)

The project manager is an Oskel program: `tools/oskelp` is a package of its own
(`src/oskelp/*.oskl`, `tests/*.oskl`). The `oskelp` executable is that program
compiled to a hosted image, so it does not start the VM; the installed package
still ships the sources under `share/oskelp/src` for the project suite. Build
the image with the engine and the project's own linker:

```sh
OSKEL_MODULE_ROOT=tools/oskelp/src oskel build --mode hosted --linker own \
    tools/oskelp/src/oskelp/main.oskl -o oskelp-oskl
```

It covers `new`, `init`, `add`, `remove`, `build`, `run`, `check`, `test`,
`bench`, `tree`, `clean`, `publish`, `yank`, `update`, `outdated`, `search`,
`info`, `metadata` and `annotations`, including `--locked`, `--precise` and
the `[workspace]` member selection. It reads and writes `oskel.toml` through
`std.toml` (edited as text, so comments and ordering survive), `oskel.lock`
(version 1, `[packages.<name>]` with `version` and `source`, where the source is
`path+<as written>`, `registry+<name>@<version>` or
`git+<url>[?tag=...|?branch=...|?rev=...]#<commit>`), and `.oskel/deps/<name>`
holding the contents of each dependency's `src/<name>/`. The resolution prefers
a pinned version or commit while it still satisfies the manifest, a path
dependency is loaded where it lives, a registry dependency comes from
`$OSKEL_REGISTRY`, and a Git dependency is cloned under `.oskel/git/<name>`
with the host `git` command.

`oskelp.oskl_suite` runs the package's own suite through the native image;
`oskelp.oskl_native` rebuilds the same program with `oskel build --mode hosted`
and runs the suite through that image where the AOT backend can run; and
`oskelp.end_to_end` drives the image through the whole user workflow -- a
path dependency, a Git dependency (a tag, a moving branch, `--locked` and
`update`), a published registry dependency, `--locked`, `update`,
`update --precise`, `yank`, `outdated`, `metadata`, `bench`, the build cache, a
two-member workspace with its error paths, annotation processors (the model,
the generated modules, the stale-output refresh, the failure paths and
publish/consume), `-p` and `--help`. The native test keeps the
tool a VM/AOT fixture for the engine: `std.toml`, `std.semver`, `std.fs`,
`std.fs.dir`, `std.os.process`, `std.path` and the process helpers all have to
behave identically for it to pass.

Annotation processing is `annotations.oskl`: it collects the model, merges the
per-module documents by concatenation (there is no second JSON writer) and runs
the processors; `commands.oskl` and the publish path call it. `manifest.oskl`
owns the `[annotations]` table, so its validation and warnings live with the
rest of the manifest.

The build cache is `cache.oskl`: it keeps the entry under
`target/.oskelp/<name>/` and answers whether a build can be skipped. Its unit
tests live in `tests/cache.oskl`; they pin the rules the end-to-end case cannot
state directly -- an identical rewrite stays valid, a same-size edit does not,
a deleted input or binary does not, and a malformed entry is a rebuild rather
than a crash.

Two details are visible in the source and worth knowing:

- The environment travels on the shell command line (`VAR=value cmd` under
  POSIX, `set "VAR=value" && cmd` under cmd.exe) because Oskel has no
  `setenv`; `$OSKEL_MODULE_ROOT` and `$OSKEL_PACKAGES` reach the child that
  way and nothing leaks into the parent.
- A native binary cannot read its own `argv[0]`, so the tool does not probe
  for a sibling of itself: `$OSKEL`/`$OSKELC`/`$OSKELLD` win, `oskelld` is
  then looked for beside `$OSKELC`/`$OSKEL` (the installed tools sit together),
  and `PATH` is last.

`[workspace]` is covered too: `workspace.oskl` loads the root, the synthetic
root manifest and the member table, and every command resolves at the workspace
directory, so one `oskel.lock`, one `.oskel/deps` and one `target/` are shared.
The command line covers the option sets: a valued option with no value, a
positional argument a command does not take and a second name or filter are
reported consistently, `--` is an unknown option to the hand-written commands,
an unexpected argument to the project ones and forwarded by `run`, and
`-h`/`--help` prints the help and stops. The build's `--verbose`, `--linker`,
`--emit-object`, `--emit-shared` and `--emit-header` combinations are covered
too, including the ones it refuses before starting the compiler. The manifest
surface covers the warnings, `authors`, the identifier and version validation,
the default entry and the dependency load errors.

## Environment variables

| Variable | Meaning |
|----------|---------|
| `OSKEL` | Path to the `oskel` binary (default: `PATH`). |
| `OSKELC` | Path to the `oskelc` binary (default: `PATH`). |
| `OSKELLD` | Path to the `oskelld` linker the default `auto` and `--linker own` drive (default: beside `$OSKELC`/`$OSKEL`, then `PATH`). |
| `OSKELP_SOURCE_DIR` | Fallback launcher only: overrides the directory holding the Oskel `oskelp` sources. The native image uses no source tree. |
| `OSKEL_FMT` | Path to `oskel-fmt` (default: beside `$OSKELC`/`$OSKEL`, then `PATH`). |
| `OSKEL_MODULE_ROOT` | Overrides the module root for `oskel`/`oskelc`; `oskelp` sets it to `<project>/src`. |
| `OSKEL_PACKAGES` | The installed-packages root; `oskelp` sets it to `<project>/.oskel/deps`. |
| `OSKEL_REGISTRY` | The registry root: a local directory or a Git repository URL with `<root>/<name>/<version>/`. A Git repository is cached under `.oskel/registry`. Required by a registry dependency, by `add` without `--version`, by `outdated`, by `update --precise`, by `search`/`info`, and by `publish`/`yank` unless `--registry` names a local directory. |
| `GIT` | The Git executable used by a Git dependency (default: `git` on `PATH`). Git is not needed by a project without one. |

`OSKEL_MODULE_ROOT` and `OSKEL_PACKAGES` are the two compiler-side hooks the
tool relies on. Both engines go through `resolverFor`, so the VM and the AOT
backend resolve a package's own `src/` and its materialised dependencies
identically.

## Exit codes

| Code | Meaning |
|------|---------|
| `0` | Success. |
| `1` | A dependency, lockfile, build or format-check failure. |
| `64` | Command-line usage error. |
| `65` | Compile error (propagated from the compiler). |
| `66` | A manifest or project file could not be read or parsed. |
| `70` | Runtime error (propagated from the VM). |
| `101` | At least one test failed. |

## Current limitations

- The registry is a local directory or a Git repository; there is no HTTP
  registry server and no package signature. Registry entries carry a SHA-256
  content hash in `oskel.lock`, and a Git registry is read-only for `oskelp`
  because publishing has no authentication model yet.
- A Git dependency must be an Oskel project at the repository root; a
  subdirectory of a monorepo and Git submodules are not supported yet. Git
  dependencies need the host `git` executable and network access for the
  first clone; the pinned commit is reused offline. A Git URL that names a
  local path is not portable when the package is published; use a URL a
  consumer can reach.
- A flat package namespace: one version per package name, from one location.
  The resolver does not backtrack; two incompatible requirements for one name,
  or two repositories providing it, are an error.
- A published package cannot keep a path dependency, including a dependency
  on another workspace member.
- `oskelp package` writes the runnable `.oskpkg` artifact; `publish` still
  copies the source tree the registry resolves. The archive is not a registry
  entry format and carries no `.osklib` yet.
- One build profile: the executable is `target/<name>`, and
  `--emit-object`/`--emit-shared` choose a different artifact from the same
  profile, because the AOT backend has no optimization level to select. Read
  this as "there is one profile", not "the release profile is missing"; see
  [Build profiles](#build-profiles).
- The own linker compiles to a relocatable object and closes it with `oskelld`,
  which resolves libc and libm itself. It exists for Linux x86-64, Windows
  x86-64 and macOS (x86-64 and arm64); a Linux arm64 host is refused by the
  linker. On x86-64 it is the default, with the host linker as the fallback; a
  program that needs a bundled or extra library (the UI and TLS runtimes, a
  socket library on Windows) builds through that fallback. `--linker host`
  skips the own attempt, and `--linker own` reports the unresolved symbol
  instead of falling back.
- No expected-failure tests or parallel test execution; a test is a `@Test`
  function or a whole file that exits `0`.
- Annotation processing runs in rounds (up to eight) and a generated module may
  declare a new `@interface` for a later round to use. The direction that does
  not work is a *source* module using an annotation a processor generates: the
  first model collection validates every source before the first processor
  runs.

These are tracked in `docs/BACKLOG.md` §20.
