# oskelv — the image verifier

`oskelv` reads a `.oskc` image and says whether it is sound and, when given a
policy, whether the host permits what it asks for. It never runs the program and
never compiles it.

`DEVELOPMENT.md` splits bytecode verification into two levels: **Level 1**
(structural) runs on every load inside `src/frontend/bytecode_io.cpp`, and
**Level 2** (semantic) is this tool. The loader's half is mandatory because it
must never hand the VM or a backend a chunk it cannot walk; Level 2 is a separate
program because it must not be a self-check.

```sh
oskelv <file.oskc>                              # verify
oskelv <file.oskc> --manifest                   # ... and print what it declares
oskelv <file.oskc> --manifest --json            # the same, as JSON
oskelv <file.oskc> --policy plugin.policy       # ... and enforce a policy
oskelv <file.oskc> --no-ir                      # skip the SSA half
```

## Why it is a separate program

The loader in `src/frontend/bytecode_io.cpp` validates the **format**: framing,
every index, jump targets, constant tags, operand widths. It must, because it
must never hand the VM or a backend a chunk it cannot walk. It deliberately does
not validate **policy**, and it does not lift the chunk to the SSA form.

A verifier living inside the compiler would be a self-check: a bug in the reader
would be a bug in the verdict, and a host loading an artifact would be trusting
the same code that produced it. `oskelv` is a separate binary for the same
reason `codesign --verify` is separate from `ld`: the artifact is the input, and
the producer is not consulted.

That independence is a property to grow, not a claim to make. Today `oskelv`
reuses the decoder for the framing half -- it is a *validator* there, and this
document says so. What it adds is the three checks the decoder does not make.

## The checks

1. **The image decodes.** Framing, indices, jump targets, constant tags. This is
   the loader's own validation, reused.
2. **Every `asm fn` body is one the assembler accepts.** `ret`, `leave`, a write
   to `rbp`/`rsp` and an operand shape the x86-64 backend does not encode are
   refused. The check asks the assembler itself
   (`native_asm::validateAsmBody`), so the vocabulary has one owner and cannot
   drift.
3. **The declared types agree with the frame.** `paramTypes` names as many
   parameters as the frame declares, and every annotated local names a cell the
   frame owns.
4. **The chunk lifts to a verifiable SSA.** `ir::buildModule` walks the
   instruction stream independently of the emitter, and `ir::verify` checks the
   dominance and single-definition rules. `--no-ir` skips this half.

Plus, with `--policy`, the capability check below.

### The body check is not hypothetical

`oskelc -c` compiles to bytecode and never assembles a body, so this program
produces an image:

```oskl
asm fn bad(): int64 {
    mov rax, 1;
    ret;
}
```

```sh
oskelc -c bad.oskl -o bad.oskc     # exit 0: nothing assembles a body here
oskelv bad.oskc                    # exit 65: asm function 'bad': the compiler
                                   #   emits the epilogue; omit 'ret'
```

The image carries a body `oskel build` will refuse. That is the gap a verifier
exists to close: the artifact's own soundness is not something the compiler can
assert about a file it did not just produce. `tests/verify/asm_ret.oskl` and
`oskelv.asm_body` pin it.

It is not a corner case. Every `tests/*.oskl` fixture compiled with
`oskelc -c` and then verified -- 510 files, of which the ones `oskelc` refuses
are skipped -- produced **no false positive**, and the only images `oskelv`
rejected were 22 `asm_*` fixtures whose bodies are invalid on purpose: every
one of them had `oskelc -c` answer 0. So the front end writes 22 kinds of
unassemblable image today. `docs/BACKLOG.md` §20 item 57 records the gap and
what decides it; `oskelv.corpus` re-runs a representative slice of that sweep in
CI, so a check that starts refusing a legitimate program fails a test.

## Exit codes

| code | meaning |
| ---- | ------- |
| 0 | verified, and permitted when a policy was given |
| 64 | usage error, or a malformed policy |
| 65 | the image does not verify |
| 66 | an input could not be read |
| 74 | the manifest could not be written |
| 77 | the image verifies but the policy refuses it |

65 and 77 are deliberately distinct. A host that loads plugins has to tell a
corrupt artifact from a forbidden one, and one exit code with two meanings
leaves that to string matching.

## The manifest

The image already states what it needs, because the compiler records it: the
header carries an ABI capability bitset and a requirement bitset, and each proto
carries its `extern "C"` declarations and the host bindings it uses.

```sh
$ oskelc -c tests/verify/process.oskl -o process.oskc
$ oskelv process.oskc --manifest
version: 12
abi: none
needs: Process
extern: getenv
extern: system
nativeFn: getenv
nativeFn: system
nativeUse: getenv
nativeUse: system
```

`--json` prints the same as one object (`formatVersion`, `abi`, `needs`,
`externs`, `nativeFns`, `nativeUses`, `asmFns`), with `abi` and `needs` as name
arrays so a reader does not have to know the bit numbers. `-o <file>` writes it
where a script can read it.

Nothing in the manifest is inferred from the source: it is the claim the image
makes about itself.

## The policy

A policy is text, one rule per line, `#` starting a comment:

```
default deny
allow needs Sdl Skia Window
allow extern memcpy
deny native system
```

Three rules of the language:

- **The file must state its default** (`default allow` or `default deny`). A
  security control with a hidden default is one whose behaviour nobody can
  predict from reading it.
- **An explicit `deny` beats an `allow`** for the same name, so rule order
  cannot widen a policy by accident.
- **A name this build does not know is an error**, not a silent no-op, so a typo
  in a requirement name is visible rather than making the rule inert.

The subjects are `needs` (the seven requirement bits: `Sdl`, `Skia`, `Sockets`,
`Clib`, `Process`, `Window`, `Tls`), `extern` (the C symbols the image declares)
and `native` (the host bindings it uses).

Every `extern "C"` declaration is subject to the policy even when nothing calls
it, because it is a link-time dependency either way. A `native fn` *declaration*
binds nothing, so only the uses are checked. The compiler records an `extern "C"`
name in both the `extern` and the `native` lists (it is a host binding too), so a
name decided by the `extern` rules is not reported again as a native use: one
symbol, one refusal.

The ABI bits are **not** policy. Whether the destination can marshal a struct by
value is a compatibility question (`abiSatisfies`), not a permission one; mixing
the two would let a policy "permit" something the target cannot do.

## What it does not do

- It is not a sandbox. It answers a question about the artifact; it does not
  confine a program that has already been trusted.
- It does not replace the load-time ABI check. `abiSatisfies` still decides
  whether a given destination can run the image at all.
- It reuses the decoder for the framing half, so a defect in the reader is a
  defect in that part of the verdict. Making the framing check independent --
  a reader written against the format documentation rather than shared with the
  loader -- is the next step, and the reason the checks are already split into
  separate functions.

## Tests

- `tests/unit/verify_test.cpp` (`oskel.gtest`): byte-level corruption, the
  policy grammar, the manifest, and the `asm` body cases, all in memory.
- `tests/verify_image.cmake`, registered as `oskelv.verifies`,
  `oskelv.not_an_image`, `oskelv.asm_body`, `oskelv.policy` and
  `oskelv.corpus`: the real binary over real images, asserting the exit codes
  and the manifest on stdout. `oskelv.corpus` compiles seven opcode-heavy
  fixtures (classes, async, JSON, string methods, ranges, threads) and verifies
  each, which is the false-positive guard.
- `version_consistency_oskelv`: `--version` prints `include/version.h`.
