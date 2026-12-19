'use strict';

// Drives `extension.js` end to end against the real compiler, with `vscode`
// replaced by a recording stub (`test/support/vscode-stub.js`).
//
// The parser tests cover the text; these cover the wiring, which is where the
// save race and the swallowed rejection lived and where nothing used to run.
//
// `OSKEL_BINARY` is set by `tests/check_vscode_diagnostics.cmake` to the built
// `oskel`. Without it the file skips: the compiler is not a dependency of a
// plain `node --test` run, and a test that silently passes without checking
// anything is worse than one that says it skipped.

const test = require('node:test');
const assert = require('node:assert');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { execFileSync } = require('node:child_process');

const { makeVscode, loadExtension } = require('./support/vscode-stub.js');

const BINARY = process.env.OSKEL_BINARY || '';
const skip = BINARY ? false : 'OSKEL_BINARY is not set; the compiler is not available';

function tempDir() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'oskel-ext-'));
}

function documentFor(file) {
  return {
    languageId: 'oskel',
    isDirty: false,
    uri: { scheme: 'file', fsPath: file, toString: () => `file://${file}` },
    getText: () => fs.readFileSync(file, 'utf8'),
    save: async () => {},
  };
}

// The extension checks asynchronously and its save handler is not awaited by the
// caller, so a test waits for the publication rather than for a fixed delay.
async function until(predicate, what) {
  const deadline = Date.now() + 10000;
  while (Date.now() < deadline) {
    if (predicate()) return;
    await new Promise((resolve) => setTimeout(resolve, 10));
  }
  throw new Error(`timed out waiting for ${what}`);
}

function latest(state) {
  return state.diagnostics[state.diagnostics.length - 1];
}

// Boots the extension with a given configuration and returns the pieces a test
// needs. `subscriptions` is recorded so `deactivate` can be exercised too.
function boot(config) {
  const { vscode, state } = makeVscode();
  state.config = Object.assign({ path: BINARY }, config);
  const extension = loadExtension(vscode);
  const subscriptions = [];
  extension.activate({ subscriptions });
  const command = (id) => state.commands.find((entry) => entry.id === id).fn;
  return { vscode, state, extension, subscriptions, command };
}

test('publishes an error at the line and column the compiler named', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'bad.oskl');
  fs.writeFileSync(file, 'fn main(): void {\n  var x: int = "no";\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();

  const published = latest(state);
  assert.strictEqual(published.list.length, 1);
  const [diagnostic] = published.list;
  assert.strictEqual(diagnostic.message, "cannot assign 'string' to 'int' in 'x'");
  assert.strictEqual(diagnostic.severity, vscode.DiagnosticSeverity.Error);
  assert.strictEqual(diagnostic.source, 'oskel');
  // The code travels from the compiler's JSON document, so a tool can select
  // the diagnostic without matching its prose.
  assert.strictEqual(diagnostic.code, 'semantic');
  // The compiler is 1-based, the editor 0-based.
  assert.deepStrictEqual(
    [diagnostic.range.start.line, diagnostic.range.start.character],
    [1, 15]
  );
  fs.rmSync(dir, { recursive: true, force: true });
});

test('publishes a warning as a warning on a run that exits 0', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'warn.oskl');
  // The overflow warning is emitted for a top-level `const` only; a `const`
  // inside a function is folded without it.
  fs.writeFileSync(file, 'const N = 9223372036854775807 + 1;\nfn main(): void {\n  print(N);\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();

  const published = latest(state);
  assert.strictEqual(published.list.length, 1);
  assert.strictEqual(published.list[0].severity, vscode.DiagnosticSeverity.Warning);
  assert.match(published.list[0].message, /integer overflow/);
  assert.strictEqual(published.list[0].code, 'int-overflow');
  fs.rmSync(dir, { recursive: true, force: true });
});

test('publishes an empty list for a clean file', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'clean.oskl');
  fs.writeFileSync(file, 'fn main(): void {\n  print("hi");\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();

  assert.deepStrictEqual(latest(state).list, []);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('a missing compiler reports it once instead of silently passing', async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {}\n');
  const { vscode, state, command } = boot({ path: path.join(dir, 'no-such-oskel') });

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();

  assert.strictEqual(state.messages.length, 1);
  assert.match(state.messages[0].message, /cannot run/);
  assert.match(state.messages[0].message, /oskel\.check\.path/);
  // A missing binary must not leave the previous run's squiggles behind.
  assert.deepStrictEqual(latest(state).list, []);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('a disabled check publishes nothing', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { vscode, state, command } = boot({ enable: false });

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();

  assert.deepStrictEqual(latest(state).list, []);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('a document that is not Oskel is ignored', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.txt');
  fs.writeFileSync(file, 'not oskel\n');
  const { vscode, state, command } = boot({});

  const document = documentFor(file);
  document.languageId = 'plaintext';
  vscode.window.activeTextEditor = { document };
  await command('oskel.checkFile')();

  assert.strictEqual(state.diagnostics.length, 0);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('onSave false leaves a save unchecked', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { state } = boot({ onSave: false });

  state.handlers.save(documentFor(file));
  await new Promise((resolve) => setTimeout(resolve, 400));

  assert.strictEqual(state.diagnostics.length, 0);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('a save publishes the diagnostics', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { state } = boot({});

  state.handlers.save(documentFor(file));
  await until(() => state.diagnostics.length > 0, 'the save check to publish');

  assert.strictEqual(latest(state).list.length, 1);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('three rapid saves publish once, from the newest content', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { state } = boot({});

  const document = documentFor(file);
  state.handlers.save(document);
  state.handlers.save(document);
  state.handlers.save(document);
  await until(() => state.diagnostics.length > 0, 'the save check to publish');
  await new Promise((resolve) => setTimeout(resolve, 300));

  // A superseded check must not publish: three checks for the same document
  // would leave three competing results, and the last one to finish wins.
  assert.strictEqual(state.diagnostics.length, 1);
  assert.strictEqual(latest(state).list.length, 1);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('closing a file drops its diagnostics', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();
  assert.strictEqual(latest(state).list.length, 1);

  state.handlers.close(documentFor(file));
  assert.deepStrictEqual(latest(state).list, []);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('the clear command empties the collection', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'a.oskl');
  fs.writeFileSync(file, 'fn main() {\n  var x: int = "no";\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.checkFile')();
  await command('oskel.clearDiagnostics')();

  assert.strictEqual(latest(state).uri, '*');
  assert.deepStrictEqual(latest(state).list, []);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('a check with no active editor does not throw', { skip }, async () => {
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = undefined;
  await command('oskel.checkFile')();

  assert.strictEqual(state.diagnostics.length, 0);
  assert.deepStrictEqual(state.messages, []);
});

test('deactivate disposes without throwing', { skip }, async () => {
  const { extension, subscriptions } = boot({});
  for (const entry of subscriptions) assert.strictEqual(typeof entry.dispose, 'function');
  extension.deactivate();
});

test('Preview UI paints the dump the program prints', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'ui.oskl');
  fs.copyFileSync(path.join(__dirname, 'fixtures', 'ui_preview.oskl'), file);
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.previewUi')();

  assert.strictEqual(state.panels.length, 1);
  const [panel] = state.panels;
  assert.strictEqual(panel.viewType, 'oskel.uiPreview');
  assert.match(panel.webview.html, /<svg/);
  assert.match(panel.webview.html, /Press/);
  assert.match(panel.webview.html, /data-path="2"/);

  // A click answers the widget under the point, and the page swaps in the new
  // paint instead of reloading.
  panel.handler({ type: 'select', x: 10, y: 100 });
  assert.strictEqual(panel.posted.length, 1);
  const render = panel.posted[0];
  assert.strictEqual(render.type, 'render');
  assert.match(render.inspector, /^Button/);
  assert.match(render.inspector, /"Press"/);
  assert.match(render.svg, /stroke="#2d7ff9"/);

  // A tree row selects the same way, by path.
  panel.handler({ type: 'selectPath', path: '0' });
  assert.match(panel.posted[1].inspector, /^Text/);

  // A second preview of the same file repaints the open panel.
  await command('oskel.previewUi')();
  assert.strictEqual(state.panels.length, 1);
  assert.strictEqual(panel.revealed, true);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('Preview UI reports a file it cannot run', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'bad.oskl');
  fs.writeFileSync(file, 'fn main(): void {\n  print(nope);\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.previewUi')();

  assert.strictEqual(state.panels.length, 0);
  assert.strictEqual(state.messages.length, 1);
  assert.match(state.messages[0].message, /no UI preview/);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('Design UI edits a design and exports a program that compiles', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'app.oskl');
  fs.writeFileSync(file, 'fn main(): void {\n  print("hi");\n}\n');
  const { vscode, state, command } = boot({});

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.designUi')();

  assert.strictEqual(state.panels.length, 1);
  const [panel] = state.panels;
  assert.strictEqual(panel.viewType, 'oskel.uiDesign');
  assert.match(panel.webview.html, /data-kind="Text"/);
  assert.match(panel.webview.html, /Export to Oskel/);
  assert.match(panel.webview.html, /Button {2}&quot;Button&quot;/);

  // Adding a widget repaints: the tree gains the new kind.
  await panel.handler({ type: 'add', kind: 'Checkbox' });
  let render = panel.posted[panel.posted.length - 1];
  assert.strictEqual(render.type, 'render');
  assert.match(render.tree, /Checkbox {2}&quot;Checkbox&quot;/);
  assert.match(render.svg, /<rect/);

  // Selecting the new row inspects it, and a canvas click toggles it.
  await panel.handler({ type: 'selectPath', path: '2' });
  render = panel.posted[panel.posted.length - 1];
  assert.match(render.inspector, /^Checkbox/);
  const frame = render.inspector.match(/frame {2}(\d+), (\d+) {2}(\d+) x (\d+)/);
  await panel.handler({
    type: 'select',
    x: Number(frame[1]) + Math.floor(Number(frame[3]) / 2),
    y: Number(frame[2]) + Math.floor(Number(frame[4]) / 2),
  });
  render = panel.posted[panel.posted.length - 1];
  assert.match(render.inspector, /^Checkbox/);
  assert.match(render.inspector, /checked {2}true/);

  // The move reorders it, and duplicate inserts a copy after it.
  await panel.handler({ type: 'move', delta: -1 });
  render = panel.posted[panel.posted.length - 1];
  const rows = [...render.tree.matchAll(/data-path="(\d)"/g)].map((match) => match[1]);
  assert.deepStrictEqual(rows, ['0', '1', '2']);
  await panel.handler({ type: 'duplicate' });
  render = panel.posted[panel.posted.length - 1];
  assert.strictEqual((render.tree.match(/Checkbox {2}&quot;Checkbox&quot;/g) || []).length, 2);

  // A click on the canvas selects the widget under the point.
  await panel.handler({ type: 'select', x: 10, y: 100 });
  assert.strictEqual(panel.posted[panel.posted.length - 1].type, 'render');

  // Deleting the root is refused instead of emptying the design.
  await panel.handler({ type: 'selectPath', path: '' });
  await panel.handler({ type: 'delete' });
  assert.strictEqual(panel.posted[panel.posted.length - 1].status,
    'the root widget cannot be deleted');

  // Export writes a program beside the source and opens it.
  await panel.handler({ type: 'export' });
  const exported = path.join(dir, 'app-ui.oskl');
  assert.ok(fs.existsSync(exported), 'the export wrote the program');
  assert.strictEqual(state.opened, exported);
  execFileSync(BINARY, ['-c', exported], { cwd: dir });

  // A second designer for the same file reveals the open panel.
  await command('oskel.designUi')();
  assert.strictEqual(state.panels.length, 1);
  assert.strictEqual(panel.revealed, true);
  fs.rmSync(dir, { recursive: true, force: true });
});

test('Design UI reports a compiler that cannot lay the design out', { skip }, async () => {
  const dir = tempDir();
  const file = path.join(dir, 'app.oskl');
  fs.writeFileSync(file, 'fn main(): void {}\n');
  const { vscode, state, command } = boot({ path: path.join(dir, 'no-such-oskel') });

  vscode.window.activeTextEditor = { document: documentFor(file) };
  await command('oskel.designUi')();

  assert.strictEqual(state.panels.length, 1);
  const [panel] = state.panels;
  const render = panel.posted[panel.posted.length - 1];
  assert.match(render.status, /layout failed: cannot run/);
  fs.rmSync(dir, { recursive: true, force: true });
});
