'use strict';

// The designer's model, its code generation and the page it renders. A
// generator that drops a widget or reorders one would ship a file that builds a
// different tree than the canvas shows, so the generated program is run through
// the real compiler here and its dump is compared with the model.

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFile } = require('node:child_process');

const design = require('../src/ui-design.js');
const preview = require('../src/ui-preview.js');

const BINARY = process.env.OSKEL_BINARY || '';
const skip = BINARY ? false : 'OSKEL_BINARY is not set; the compiler is not available';

function run(file, args) {
  return new Promise((resolve, reject) => {
    execFile(BINARY, [file, ...args], { cwd: path.dirname(file) }, (error, stdout, stderr) => {
      if (error) reject(new Error(`${error.message}\n${stderr}`));
      else resolve(stdout);
    });
  });
}

test('the designer starts with a label and a button', () => {
  const root = design.root();
  assert.strictEqual(root.kind, 'Column');
  assert.deepStrictEqual(root.children.map((child) => child.kind), ['Text', 'Button']);
});

test('a leaf holds no children and an unknown kind is refused', () => {
  const root = design.root();
  assert.strictEqual(design.acceptsChildren('Column'), true);
  assert.strictEqual(design.acceptsChildren('Text'), false);
  assert.throws(() => design.add(root.children[0], 'Text'), /holds no children/);
  assert.throws(() => design.add(root, 'Nope'), /unknown widget/);
});

test('the palette appends, removes and reorders', () => {
  const root = design.root();
  const checkbox = design.add(root, 'Checkbox');
  assert.strictEqual(root.children.length, 3);
  assert.strictEqual(checkbox.text, 'Checkbox');
  assert.strictEqual(design.parentOf(root, checkbox), root);
  assert.strictEqual(design.move(root, checkbox, -1), true);
  assert.strictEqual(root.children[1], checkbox);
  assert.strictEqual(design.move(root, checkbox, -1), true);
  assert.strictEqual(root.children[0], checkbox);
  assert.strictEqual(design.move(root, checkbox, -1), false);
  assert.strictEqual(design.remove(root, root), false);
  assert.strictEqual(design.remove(root, checkbox), true);
  assert.strictEqual(root.children.length, 2);
});

test('the palette carries the new leaves and the single-child containers', () => {
  const root = design.root();
  for (const kind of ['Chip', 'Alert', 'Skeleton', 'EmptyState', 'Card', 'Panel']) {
    assert.ok(design.kinds().includes(kind), `${kind} is missing from the palette`);
  }
  assert.strictEqual(design.acceptsChildren('Card'), true);
  assert.strictEqual(design.acceptsChildren('Panel'), true);
  assert.strictEqual(design.acceptsChildren('Chip'), false);
  assert.strictEqual(design.maxChildren('Card'), 1);
  assert.strictEqual(design.maxChildren('Panel'), 1);
  assert.strictEqual(design.maxChildren('Column'), Infinity);
  for (const kind of ['Chip', 'Alert', 'EmptyState', 'Card']) {
    assert.strictEqual(design.hasText(kind), true, `${kind} takes a label`);
  }
  assert.strictEqual(design.hasText('Skeleton'), false);
  assert.strictEqual(design.hasText('Panel'), false);
  const card = design.add(root, 'Card');
  assert.strictEqual(card.children.length, 1, 'a new card starts with a child');
});

test('a single-child container replaces its child and keeps it', () => {
  const root = design.root();
  const card = design.add(root, 'Card');
  const first = card.children[0];
  const replacement = design.add(card, 'Button');
  assert.strictEqual(card.children.length, 1);
  assert.strictEqual(card.children[0], replacement);
  assert.notStrictEqual(card.children[0], first);
  assert.strictEqual(design.remove(card, replacement), false, 'the only child stays');
  assert.strictEqual(card.children[0], replacement);
  assert.strictEqual(design.duplicate(root, replacement), null, 'no room for a sibling');
});

test('a canvas click toggles a toggle and moves a slider', () => {
  const root = design.root();
  const checkbox = design.add(root, 'Checkbox');
  assert.strictEqual(design.hasState('Checkbox'), true);
  assert.strictEqual(checkbox.checked, false);
  assert.strictEqual(design.interact(checkbox, { x: 0, y: 0, w: 10, h: 10 }, 3), true);
  assert.strictEqual(checkbox.checked, true);
  const chip = design.add(root, 'Chip');
  design.toggle(chip);
  assert.strictEqual(chip.checked, true);

  const slider = design.add(root, 'Slider');
  assert.strictEqual(design.hasValue('Slider'), true);
  const frame = { x: 100, y: 0, w: 100, h: 10 };
  assert.strictEqual(design.interact(slider, frame, 170), true);
  assert.strictEqual(slider.value, 70);
  assert.strictEqual(design.interact(slider, frame, 170), false, 'the same value is no edit');
  assert.strictEqual(design.setValue(slider, 500), true);
  assert.strictEqual(slider.value, 100);
  assert.strictEqual(design.setValue(slider, -5), true);
  assert.strictEqual(slider.value, 0);
  assert.strictEqual(design.toggle(root.children[0]), false, 'a text has no state');
  assert.strictEqual(design.setValue(root.children[0], 10), false);
});

test('the program carries the state the canvas set', () => {
  const root = design.root();
  const checkbox = design.add(root, 'Checkbox');
  design.toggle(checkbox);
  const slider = design.add(root, 'Slider');
  design.setValue(slider, 30);
  const chip = design.add(root, 'Chip');
  design.toggle(chip);
  design.add(root, 'Alert');
  design.add(root, 'Skeleton');
  design.add(root, 'EmptyState');
  const source = design.toOskel(root, 320, 200);
  assert.match(source, /let checked0 = ui\.signal\(true\);/);
  assert.match(source, /let value1 = ui\.signal\(30\);/);
  assert.match(source, /let checked2 = ui\.signal\(true\);/);
  assert.match(source, /ui\.Checkbox\("Checkbox", checked0\.get\(\), \(checked: bool\) => \{/);
  assert.match(source, /ui\.Slider\(0, 100, value1\.get\(\), \(value: int\) => \{/);
  assert.match(source, /ui\.Chip\("Chip", checked2\.get\(\), \(selected: bool\) => \{/);
  assert.match(source, /checked0\.set\(checked\);/);
  assert.match(source, /value1\.set\(value\);/);
  assert.match(source, /_ = ui\.effect\(\(\) => \{/);
  assert.match(source, /root\.children = content\(\)\.children;/);
  assert.match(source, /ui\.Alert\("Something happened", nil\)/);
  assert.match(source, /ui\.Skeleton\(120, 16\)/);
  assert.match(source, /ui\.EmptyState\("Nothing here", "Nothing here yet\.", nil\)/);
});

test('duplicating copies the subtree and refuses the root', () => {
  const root = design.root();
  const row = design.add(root, 'Row');
  const text = design.add(row, 'Text');
  text.text = 'Copy me';
  const copy = design.duplicate(root, row);
  assert.ok(copy);
  assert.notStrictEqual(copy, row);
  assert.strictEqual(copy.children[0].text, 'Copy me');
  assert.notStrictEqual(copy.children[0], text);
  copy.children[0].text = 'Changed';
  assert.strictEqual(text.text, 'Copy me', 'the copy is deep');
  assert.strictEqual(root.children.indexOf(copy), root.children.indexOf(row) + 1);
  assert.strictEqual(design.duplicate(root, root), null);
});

test('a card maps its dumped child through the wrapper column', () => {
  const root = design.root();
  const card = design.add(root, 'Card');
  const text = card.children[0];
  const dump = {
    tree: {
      kind: 'Column', x: 0, y: 0, w: 10, h: 10,
      children: [
        { kind: 'Text', x: 0, y: 0, w: 10, h: 5, children: [] },
        { kind: 'Button', x: 0, y: 5, w: 10, h: 5, children: [] },
        {
          kind: 'Card', x: 0, y: 0, w: 10, h: 10,
          children: [{
            kind: 'Column', x: 0, y: 0, w: 10, h: 10,
            children: [{ kind: 'Text', x: 0, y: 0, w: 10, h: 5, children: [] }],
          }],
        },
      ],
    },
  };
  const cardDump = dump.tree.children[2];
  const inner = cardDump.children[0];
  assert.strictEqual(design.nodeFor(root, card, dump), cardDump);
  assert.strictEqual(design.nodeFor(root, text, dump), inner.children[0]);
  assert.strictEqual(design.widgetAt(root, dump, inner.children[0]), text);
  assert.strictEqual(design.widgetAt(root, dump, inner), card);
});

test('an empty state answers a click inside its own text', () => {
  const root = design.root();
  const empty = design.add(root, 'EmptyState');
  const dump = {
    tree: {
      kind: 'Column', x: 0, y: 0, w: 10, h: 10,
      children: [
        { kind: 'Text', x: 0, y: 0, w: 10, h: 5, children: [] },
        { kind: 'Button', x: 0, y: 5, w: 10, h: 5, children: [] },
        {
          kind: 'EmptyState', x: 0, y: 0, w: 10, h: 10,
          children: [
            { kind: 'Text', x: 0, y: 0, w: 10, h: 5, children: [] },
            { kind: 'Text', x: 0, y: 5, w: 10, h: 5, children: [] },
          ],
        },
      ],
    },
  };
  const emptyDump = dump.tree.children[2];
  assert.strictEqual(design.nodeFor(root, empty, dump), emptyDump);
  assert.strictEqual(design.widgetAt(root, dump, emptyDump.children[0]), empty);
  assert.strictEqual(design.widgetAt(root, dump, emptyDump), empty);
});

test('only a text-bearing widget takes a label', () => {
  const root = design.root();
  const text = root.children[0];
  assert.strictEqual(design.hasText('Text'), true);
  assert.strictEqual(design.hasText('Switch'), true);
  assert.strictEqual(design.hasText('Divider'), false);
  assert.strictEqual(design.hasText('Slider'), false);
  assert.strictEqual(design.setText(text, 'Hello'), true);
  assert.strictEqual(text.text, 'Hello');
  assert.strictEqual(design.setText(root, 'x'), false);
  assert.strictEqual(design.setText(null, 'x'), false);
});

test('the program escapes a quote in a label', () => {
  const root = design.root();
  root.children[0].text = 'He said "hi"';
  const source = design.toOskel(root, 320, 200);
  assert.match(source, /He said \\"hi\\"/);
  assert.match(source, /ui\.Column\(theme\.spacingMedium, \[/);
  assert.match(source, /ui\.Button\("Button", \(\) => \{ \}\)/);
  assert.match(source, /"tree": ui\.describe\(root\)/);
});

test('every palette kind writes a program', () => {
  const root = design.root();
  const row = design.add(root, 'Row');
  for (const kind of design.kinds()) {
    if (kind !== 'Row') design.add(row, kind);
  }
  const source = design.toOskel(root, 320, 200);
  for (const kind of design.kinds()) {
    assert.match(source, new RegExp(`ui\\.${kind}\\(`), `${kind} is missing from the program`);
  }
});

test('names a widget path and finds the dumped node', () => {
  const root = design.root();
  assert.strictEqual(design.pathOf(root, root), '');
  assert.strictEqual(design.pathOf(root, root.children[1]), '1');
  assert.strictEqual(design.pathOf(root, { kind: 'elsewhere', children: [] }), null);
  const dump = {
    tree: {
      kind: 'Column',
      x: 0,
      y: 0,
      w: 10,
      h: 10,
      children: [
        { kind: 'Text', x: 0, y: 0, w: 10, h: 5, children: [] },
        { kind: 'Button', x: 0, y: 5, w: 10, h: 5, children: [] },
      ],
    },
  };
  assert.strictEqual(design.nodeFor(root, root.children[1], dump).kind, 'Button');
  assert.strictEqual(design.widgetAt(root, dump, dump.tree.children[1]), root.children[1]);
  assert.strictEqual(design.widgetAt(root, dump, null), null);
});

test('the tree marks the selected path', () => {
  const root = design.root();
  const html = design.designTree(root, '1');
  assert.match(html, /data-path="0"/);
  assert.match(html, /class="row sel" data-path="1"/);
  assert.match(html, /Button {2}&quot;Button&quot;/);
});

test('the inspector reports the label and the frame', () => {
  const root = design.root();
  const sheet = design.inspectorFor(root.children[0], { x: 0, y: 14, w: 320, h: 19 });
  assert.match(sheet, /^Text/);
  assert.match(sheet, /label {2}"Text"/);
  assert.match(sheet, /frame {2}0, 14 {2}320 x 19/);
  assert.match(design.inspectorFor(root, null), /children {2}2/);
  assert.strictEqual(design.inspectorFor(null, null), 'Select a widget.');
});

test('the page carries the palette, the toolbar and the CSP', () => {
  const root = design.root();
  const html = design.renderDesignHtml({
    root,
    selected: root,
    selectedPath: '',
    kind: 'Button',
    dump: { width: 320, height: 200, background: 0xff202020, commands: [], tree: null },
    dumpNode: null,
    status: '',
    nonce: 'n1',
    width: 320,
    height: 200,
  });
  for (const kind of design.kinds()) {
    assert.match(html, new RegExp(`data-kind="${kind}"`));
  }
  assert.match(html, /id="add"/);
  assert.match(html, /id="delete"/);
  assert.match(html, /id="duplicate"/);
  assert.match(html, /id="export"/);
  assert.match(html, /id="label"/);
  assert.match(html, /type: 'setText'/);
  assert.match(html, /type: 'duplicate'/);
  assert.match(html, /script-src 'nonce-n1'/);
  assert.match(html, /viewBox="0 0 320 200"/);
  assert.match(html, /type: 'add'/);
});

test('the generated program builds the tree the designer holds', { skip }, async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'oskel-design-'));
  const root = design.root();
  for (const kind of ['Checkbox', 'Switch', 'Slider', 'ProgressBar', 'Link', 'Badge', 'Avatar', 'Divider', 'Spinner', 'Chip', 'Alert', 'Skeleton', 'EmptyState', 'Card', 'Panel', 'Row']) {
    design.add(root, kind);
  }
  design.toggle(root.children.find((child) => child.kind === 'Checkbox'));
  design.setValue(root.children.find((child) => child.kind === 'Slider'), 30);
  const file = path.join(dir, 'design.oskl');
  fs.writeFileSync(file, design.toOskel(root, 320, 200));

  const dump = preview.parseDump(await run(file, ['--dump']));
  // A card wraps its content in a column of its own, and an empty state builds
  // internal children the model does not show; compare what the model owns.
  const kidsOf = (node, model) => {
    if (model.kind === 'Card') {
      const inner = node.children && node.children[0];
      return inner && inner.children ? inner.children : [];
    }
    return node.children || [];
  };
  const shape = (node, model) => ({
    kind: node.kind,
    children: model.children.map((child, index) => shape(kidsOf(node, model)[index], child)),
  });
  const expected = (node) => ({ kind: node.kind, children: node.children.map(expected) });
  assert.deepStrictEqual(shape(dump.tree, root), expected(root));
  assert.ok(dump.commands.length > 0);
  fs.rmSync(dir, { recursive: true, force: true });
});
