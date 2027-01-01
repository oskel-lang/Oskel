# GitHub syntax highlighting

github.com takes a file's label, its colour and the grammar it highlights with
from [Linguist](https://github.com/github-linguist/linguist), and Oskel is not
in `lib/linguist/languages.yml`, so an `.oskl` file is shown as plain text.
`docs/BACKLOG.md` §20 #80 tracks the gap; this page is the submission that
closes it, written out so that it is one change to apply when the usage
requirement below is met.

Until it lands, `.gitattributes` pins `*.oskl` to the JavaScript grammar with
`linguist-detectable=false`: the files are coloured, and the repository keeps
reporting itself as the C++ engine it is. Both halves of that line are removed
by the pull request described here.

## Current state

| Fact | Value |
| --- | --- |
| Oskel in `lib/linguist/languages.yml` | no (no `oskel`/`oskl` match anywhere in it or in `grammars.yml`) |
| `.oskl` claimed by another language | no, in neither `extensions` nor `filenames` |
| Grammar | `syntaxes/oskel.tmLanguage.json` in `oskel-lang/oskel-vscode`, `scopeName: source.oskl`, MIT |
| Measured on github.com | `"JavaScript","languageID":183` for an `.oskl` blob, through the interim line in `.gitattributes` |

## Why it is not submitted yet

Linguist accepts a new extension once it is used widely enough to matter: 2000
indexed files per extension, spread across owners, and the language owner's own
repositories are filtered out of that assessment.

Measured on 2027-01-01 through the code-search API (`extension:oskl`): 1316
files indexed, **1294 of them under `oskel-lang`**, 31 outside the
organisation, and the first 100 hits all in this repository. A pull request now
is closed as a hobby language, so what the submission waits for is third-party
adoption, not work.

## The change, in their tree

### 1. `lib/linguist/languages.yml`

The file is sorted by name, so the entry goes between `Org` and `OverPy`:

```yaml
Oskel:
  type: programming
  color: "#2F6FD8"
  extensions:
  - ".oskl"
  tm_scope: source.oskl
  ace_mode: text
  language_id: 821847266
```

- `tm_scope` is the grammar's own `scopeName`, not an invented string.
- `ace_mode: text` for the reason `Gleam`, `Move` and `Roc` carry it: no ACE
  mode exists for the language.
- `color` is the bright end of the badge this repository generates
  (`assets/make-icons.py`: gradient `#1D2B6B` -> `#2F6FD8`, ring white, dot
  `#F5A623`). The dark end, `#1D2B6B`, disappears on GitHub's dark theme, which
  is the rationale their template asks for.
- `language_id` is what `script/update-ids` generates --
  `SHA256("Oskel") % (2**30 - 1)`, which is 821847266 -- and no entry uses it.
  Do not pick one by hand: the script and their CI are what keep it unique.

No `heuristics.yml` change: a heuristic exists to separate two languages that
share an extension, and `.oskl` is claimed by nothing else.

### 2. The grammar

```sh
script/add-grammar https://github.com/oskel-lang/oskel-vscode
```

The script clones the grammar into `vendor/grammars/oskel-vscode`, registers
the submodule at the repository's current head, reads the grammar's
`scopeName` and writes the entry, which comes out as:

```yaml
vendor/grammars/oskel-vscode/syntaxes:
- source.oskl
```

It also caches the licence into `vendor/licenses/config.yml`. It needs Docker,
`git`, `ruby` and `bundle`, so it runs on the machine that submits rather than
in advance. The grammar is MIT, which is on their allowlist
(`vendor/licenses/config.yml`: `apache-2.0`, `bsd-2-clause`, `bsd-3-clause`,
`cc0-1.0`, `isc`, `mit`, ...).

### 3. `samples/Oskel/`

Two real programs, copied verbatim. Both are MIT, `Copyright (c) 2026 Oskel
contributors`.

| Sample | Copied from | Shows |
| --- | --- | --- |
| `mandelbrot.oskl` | `examples/mandelbrot.oskl` | loops, `double` arithmetic, string building |
| `bisect.oskl` | `std/bisect.oskl` | doc comments, `fn` declarations, arrays and the `key` closure the `*By` variants take |

```sh
mkdir -p samples/Oskel
cp examples/mandelbrot.oskl samples/Oskel/mandelbrot.oskl
cp std/bisect.oskl samples/Oskel/bisect.oskl
```

A "hello world" is rejected by their review, which is why both samples are
programs the project actually ships or tests.

### 4. The pull request body

Their template, filled. The first box is deliberately left unticked: it asks
whether the extension is used in hundreds of repositories, and the answer is
what decides whether the pull request should exist at all.

```markdown
## Description

Adds Oskel, the language of https://github.com/oskel-lang/Oskel, as a
programming language for the `.oskl` extension. The grammar is MIT, lives at
https://github.com/oskel-lang/oskel-vscode (`syntaxes/oskel.tmLanguage.json`,
scope `source.oskl`) and already drives that project's VS Code extension and
NetBeans module.

`.oskl` is claimed by no other entry in `languages.yml`, in `extensions` or in
`filenames`, so no heuristic is needed.

## Checklist:

- [ ] **I am adding a new language.**
  - [ ] The extension of the new language is used in hundreds of repositories on GitHub.com.
    - https://github.com/search?type=code&q=NOT+is%3Afork+path%3A*.oskl
  - [x] I have included a real-world usage sample for all extensions added in this PR:
    - Sample source(s):
      - https://github.com/oskel-lang/Oskel/blob/main/examples/mandelbrot.oskl
      - https://github.com/oskel-lang/Oskel/blob/main/std/bisect.oskl
    - Sample license(s): MIT, Copyright (c) 2026 Oskel contributors
      (https://github.com/oskel-lang/Oskel/blob/main/LICENSE)
  - [x] I have included a syntax highlighting grammar: https://github.com/oskel-lang/oskel-vscode
  - [x] I have added a color
    - Hex value: `#2F6FD8`
    - Rationale: the bright end of the gradient in the language's own icon
      badge (`assets/make-icons.py` in that repository, `#1D2B6B` -> `#2F6FD8`);
      the dark end is unreadable on GitHub's dark theme.
```

## Verify before sending

```sh
bundle install
bundle exec rake test        # compiles, generates lib/linguist/samples_data.rb, runs the suite
bundle exec rake check_grammars
```

`rake test` is the gate that matters: it compiles every vendored grammar and
classifies every sample, so a sample that comes back as another language fails
there rather than in review. `script/update-ids --check` must report no missing
id.

## After it lands

Delete the `*.oskl linguist-language=JavaScript linguist-detectable=false` line
from `.gitattributes`, close `docs/BACKLOG.md` §20 #80, and add the language to
the tables that list what the editors and the packaging support.
