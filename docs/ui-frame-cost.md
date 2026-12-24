# Frame cost and layers in `std.ui`

This is the design record for how a `std.ui` frame is produced, what it costs,
and whether an animation *layer* is the right next step. It exists because the
obvious answer -- "an animated subtree repaints everything, so cache it in an
offscreen surface" -- is not what the numbers say.

## What a frame does

`std/internal/skia_window.oskl` runs the loop:

1. `ui.flush()` -- run the queued reactive effects; when anything changed,
   `ui.layoutWith(root, w, h, measure)` re-measures and re-places the tree.
2. `ui.tickAnimations(root)` -- advance every `Animated` wrapper and apply its
   tween value to the child. It sets `dirty` and does **not** re-layout: an
   opacity or colour tween needs no measurement, and a tween that changes a
   size calls `layoutWith` itself through its own effect.
3. `ui.commands(root)` -- walk the tree and build the display list: one map per
   command, in a fresh array.
4. `ui.damage(previous, commands, w, h)` -- the smallest rectangle that differs,
   `[]` when nothing does.
5. `skia_ui.renderDamageScaled(commands, canvas, damage, scale)` -- clear the
   damaged band, walk the whole list, and draw only the commands whose bounds
   intersect it (`renderClipped`, `std/internal/skia_ui.oskl:215`), clipped to
   the band.
6. Present.

Two properties are already in place and are worth stating because they bound
the problem:

- **`damage` is minimal.** It unions the bounds of the commands that changed, a
  clip contributes its own rectangle rather than the whole frame, and a
  shadowing rectangle widens its bounds by twice `shadowBlur` plus the absolute
  `shadowDy` (`std/ui.oskl:901`, `docs/ui.md`, "Display-list style").
- **The renderer culls.** A command outside the damaged band is skipped before
  any Skia call, so a small damage rect costs a list walk, not N draw calls.

## What it costs

Measured on the development VM (`oskel`, x86-64 Linux, average of 60 rounds per
figure). The tree is `N` rows of `Row(Text, Button, Text)` inside a `Column`
inside a `Window`, laid out at 900x600:

| rows | commands | `commands()` | `layout` | `commands` + `damage` |
| ---: | -------: | -----------: | -------: | --------------------: |
|   30 |      121 |     0.97 ms  |  1.30 ms |               1.38 ms |
|  120 |      481 |     3.91 ms  |  6.20 ms |               5.68 ms |
|  240 |      961 |     8.66 ms  | 12.28 ms |              12.60 ms |

The cost is linear in the command count: roughly **9 us per command** to rebuild
the display list and **13 us per command** to lay the tree out. A 60 Hz frame
budget is 16.6 ms, so a tree of about 900 commands spends the whole budget in
`commands()` alone, and `commands()` + `layout()` together exhaust it at about
600 commands -- before Skia draws anything.

### Where inside `commands()` the time goes

A command is a map with eleven string keys, and building one is eleven hash
inserts. 961 commands per frame, 60 rounds:

| shape | per frame |
| --- | ---: |
| `{}` and append, no fields | 0.25 ms |
| a literal with the eleven fields | 2.77 ms |
| the eleven field writes into maps that already exist | 1.35 ms |

So the allocation is 9% of the build and the **field writes are the rest**. That
is why `commandsReused` -- which overwrites the maps from two frames ago instead
of building new ones -- halves the command build but moves the whole frame by
about 10%:

| rows | commands | `commands()` | `commandsReused()` |
| ---: | -------: | -----------: | -----------------: |
|  120 |      481 |     4.17 ms  |           3.69 ms |
|  240 |      961 |     8.52 ms  |           7.75 ms |

The remaining lever is the representation itself: a positional command (fields
in slots rather than keys) removes the inserts, but it changes what every
renderer, `damage` and the dump read, so it is a contract decision, not a
refactor. It is deliberately **not** part of this change.

## Reading

The per-frame cost of an animation is therefore **rebuilding the display list
and (when a size changes) re-measuring the tree**, not rasterising. A layer that
rasterises a subtree once and re-blits it removes draw calls the renderer
already culls and raster area `damage` already bounds; it would not touch the
two dominant terms.

What a layer *would* buy, and only in a narrow case: a subtree whose drawing is
expensive per pixel (a large `Image`, a long wrapped paragraph, a `Sparkline`
with hundreds of segments) and whose animation changes only its transform or
opacity. There, re-blitting a cached surface replaces re-shaping and re-drawing
that content every frame.

## Options

**A. Reuse the command buffer.** Landed as `ui.commandsReused(root)`: it fills
the array from two frames ago and overwrites the maps it already holds, and the
window loop uses it. Two buffers, not one, because `SkiaFrame` keeps the
previous list to hand to `damage`; alternating means frame `n` overwrites the
buffer from frame `n - 2`, which nobody holds any more. `commands(root)` keeps
its historical contract -- a fresh list a caller may hold indefinitely -- so a
tool or a test is unaffected. The reused command's `style` map is deleted before
the fields are written, or a weight, shadow or gradient would survive the frame
that dropped it (`tests/native_build_ui_command_buffer.oskl` pins both halves).
Measured: the command build drops from 2.77 ms to 1.35 ms at 961 commands, and
the whole frame by about 10% -- see "Where inside `commands()` the time goes".

**B. Re-collect only dirty subtrees.** Each `Component` would carry a `dirty`
flag, and `collect` would splice a clean subtree's previous commands into the
new list. Rejected: the display list is flat, so a subtree's commands do not
sit at a stable index once a sibling above it changes length; splicing would
either shift every later command (the same O(n) work) or need a per-node
command range and a fragment list, which is a second representation to keep in
sync with `damage`, the renderers and the screenshot tool.

**C. A layer command pair.** `layerBegin(key, bounds, opacity, transform)` /
`layerEnd` around a subtree, which a renderer may rasterise into an offscreen
surface keyed by the layer's content generation and re-composite while only the
transform or opacity changes. This is BACKLOG §20 item 54. It is worth building
only for the narrow case above, and it needs three pieces that do not exist:
the `Component.withLayer()` marker, the renderer-side cache, and a `damage` rule
that keeps a layer's old rectangle when only its transform changed (the content
did not change, so the command comparison would answer `[]` and skip the
repaint the moved layer needs).

## Recommendation

1. Do **A** and measure again; it is the only change that moves the dominant
   term, and the display-list screenshot renderer makes it verifiable
   (`cmake -P tools/capture_ui_screenshots.cmake` must reproduce the committed
   PNGs pixel for pixel).
2. Treat **C** as a targeted optimisation for image-heavy subtrees, gated by a
   measurement of that subtree, not as the general animation answer.
3. Never do **B** in a flat display list.

## Reproducing the measurement

```oskl
import std.ui as ui;

fn row(index: int): any {
  return ui.Row(8, [
    ui.Text("Row ${index}", 14),
    ui.Button("Go", () => {}),
    ui.Text("detail ${index}", 12).withColor(0xFF94A3B8),
  ]);
}

fn tree(count: int): any {
  let kids = [];
  for i in 0..count {
    kids.push(row(i));
  }
  return ui.Window("cost", 900, 600, ui.Column(4, kids));
}

let root = tree(240);
ui.layout(root, 900, 600);
print("commands: " + str(len(ui.commands(root))));

let rounds = 60;
var sink = 0;
let start = clock();
for i in 0..rounds {
  sink = sink + len(ui.commands(root));
}
let elapsed = clock();
print("commands(): " + str(int((elapsed - start) * 1000000.0 / double(rounds))) + " us");
```

`layout` and `commands + damage` are timed the same way, around
`ui.layout(root, 900, 600)` and around `ui.damage(previous, current, 900, 600)`
with the previous list carried across rounds. Run it with `oskel <file>`; the
figures above are the development engine's, so a compiled image reports
different absolute values with the same shape.
