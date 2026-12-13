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
  assert.match(html, /id="export"/);
  assert.match(html, /script-src 'nonce-n1'/);
  assert.match(html, /viewBox="0 0 320 200"/);
  assert.match(html, /type: 'add'/);
});

test('the generated program builds the tree the designer holds', { skip }, async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'oskel-design-'));
  const root = design.root();
  design.add(root, 'Checkbox');
  design.add(root, 'Row');
  const file = path.join(dir, 'design.oskl');
  fs.writeFileSync(file, design.toOskel(root, 320, 200));

  const dump = preview.parseDump(await run(file, ['--dump']));
  const shape = (node) => ({ kind: node.kind, children: (node.children || []).map(shape) });
  const expected = (node) => ({ kind: node.kind, children: node.children.map(expected) });
  assert.deepStrictEqual(shape(dump.tree), expected(root));
  assert.ok(dump.commands.length > 0);
  fs.rmSync(dir, { recursive: true, force: true });
});
