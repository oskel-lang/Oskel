'use strict';

// Runs the compiler in check mode (`oskel -c`) and publishes what it says as
// editor diagnostics, so a type error shows on the line that caused it instead
// of in a terminal the author has to switch to.
//
// The save-time check is the default because the compiler already prints
// `file:line:col: error: message` and exits 65, which is everything a
// `DiagnosticCollection` needs. `oskel-lsp` adds live diagnostics and
// formatting through the same front end; it is started by an explicit command
// so a user without the server installed keeps the save-time path unchanged.
//
// The binary is `oskel`, the development engine: `oskelc -c` is not a check but
// a compile to a `.oskc` image beside the source, and a check must not write into
// the user's tree. `oskel -c` runs the same front end and emits nothing.

const vscode = require('vscode');
const path = require('path');
const fs = require('fs');
const os = require('os');
const { execFile } = require('child_process');
const { parseDiagnostics, parseCheckJson, messageForFailure } = require('./src/diagnostics.js');
const uiPreview = require('./src/ui-preview.js');
const uiDesign = require('./src/ui-design.js');
const { SaveGuard } = require('./src/save-guard.js');
const { LspClient, resolveLspBinary } = require('./src/lsp-client.js');

const LANGUAGE = 'oskel';
const CONFIG = 'oskel.check';

// A check is a compile, not a run: a file that takes this long is a compiler
// hang, and the editor must not wait on it forever.
const CHECK_TIMEOUT_MS = 30000;

// One running check per document. A save that arrives while a check is in
// flight supersedes it: the older result describes a file the user has already
// changed, so the process is killed and its result discarded.
const inFlight = new Map();

// `document.save()` fires `onDidSaveTextDocument`, which would start a second
// check for the same content and leave the first one's result racing it. The
// guard counts the expected events instead of clearing a flag, because the
// event's ordering relative to `save()` resolving is not documented.
const saveGuard = new SaveGuard();

let collection = null;
let warnedMissingBinary = false;
let lspClient = null;

function config() {
  const settings = vscode.workspace.getConfiguration(CONFIG);
  return {
    enabled: settings.get('enable', true),
    onSave: settings.get('onSave', true),
    binary: (settings.get('path', '') || '').trim(),
  };
}

// Finds the compiler: the configured path first (absolute, or relative to the
// workspace folder), then the `oskel` on `PATH`. `oskel` ships as
// `bin/oskel` + `share/oskel/std`, so a configured path pointing at an
// unpacked archive works too.
function resolveBinary() {
  const { binary } = config();
  if (binary) {
    if (path.isAbsolute(binary)) return binary;
    const folder = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
    if (folder) return path.join(folder.uri.fsPath, binary);
    return binary;
  }
  return process.platform === 'win32' ? 'oskel.exe' : 'oskel';
}

function reportMissingBinary(error) {
  if (warnedMissingBinary) return;
  warnedMissingBinary = true;
  const where = config().binary || 'oskel';
  vscode.window
    .showErrorMessage(
      `Oskel: cannot run '${where}' (${error.code || error.message}). ` +
        'Install Oskel or set "oskel.check.path" to the compiler.',
      'Open settings'
    )
    .then((choice) => {
      if (choice === 'Open settings') {
        vscode.commands.executeCommand('workbench.action.openSettings', 'oskel.check.path');
      }
    });
}

function toVscodeDiagnostics(found) {
  return found.map((item) => {
    // The compiler is 1-based on both axes; `Range` is 0-based. A one-character
    // range is what the caret in the compiler's snippet points at.
    const line = item.line - 1;
    const character = item.column - 1;
    const range = new vscode.Range(line, character, line, character + 1);
    const severity =
      item.severity === 'error'
        ? vscode.DiagnosticSeverity.Error
        : vscode.DiagnosticSeverity.Warning;
    const diagnostic = new vscode.Diagnostic(range, item.message, severity);
    diagnostic.source = 'oskel';
    // The stable identifier, so a quick fix or a suppression can select the
    // diagnostic instead of matching its prose.
    if (item.code) diagnostic.code = item.code;
    return diagnostic;
  });
}

// `onStart` receives the child so the caller can kill it when a newer check
// supersedes this one.
function runCheck(binary, file, onStart) {
  return new Promise((resolve) => {
    const child = execFile(
      binary,
      ['-c', '--json', file],
      { cwd: path.dirname(file), timeout: CHECK_TIMEOUT_MS, windowsHide: true },
      (error, stdout, stderr) => resolve({ error, stdout, stderr })
    );
    onStart(child);
  });
}

async function check(document) {
  if (!document || document.languageId !== LANGUAGE) return;
  if (document.uri.scheme !== 'file') return;

  if (!config().enabled) {
    collection.delete(document.uri);
    return;
  }

  // A check reads the file from disk, so an unsaved buffer would be checked in
  // its previous state. Saving first is the caller's job (the save hook does it
  // by definition); a manual run on a dirty buffer says so instead of lying.
  if (document.isDirty) {
    const choice = await vscode.window.showWarningMessage(
      'Oskel: the file has unsaved changes; the check uses the version on disk.',
      'Save and check'
    );
    if (choice !== 'Save and check') return;
    const uri = document.uri.toString();
    saveGuard.expect(uri);
    try {
      await document.save();
    } catch (error) {
      // No event will follow a save that failed, so the expectation must go or
      // it would swallow the next real save's check.
      saveGuard.cancel(uri);
      throw error;
    }
  }

  const key = document.uri.toString();
  const previous = inFlight.get(key);
  if (previous && previous.kill) previous.kill();

  const token = {};
  inFlight.set(key, token);
  const binary = resolveBinary();
  const { error, stdout, stderr } = await runCheck(binary, document.uri.fsPath, (child) => {
    token.kill = () => child.kill();
  });

  // A newer check for this document started while this one ran; its result is
  // the one the user's buffer corresponds to.
  if (inFlight.get(key) !== token) return;
  inFlight.delete(key);

  if (error && error.code === 'ENOENT') {
    collection.delete(document.uri);
    reportMissingBinary(error);
    return;
  }
  warnedMissingBinary = false;

  const text = `${stdout || ''}${stderr || ''}`;
  // The JSON document is the contract; the stderr parser is the fallback for an
  // engine that predates `--json` or a run that never produced one.
  const found =
    parseCheckJson(stdout || '', document.getText()) || parseDiagnostics(text, document.getText());

  if (found.length === 0 && error) {
    // The binary refused the invocation rather than reporting a source problem
    // (a stale `oskelc -c`, a bad flag), or it was killed for running too long.
    // Silence would read as "no problems".
    const message = error.killed
      ? `oskel did not finish within ${CHECK_TIMEOUT_MS / 1000} seconds.`
      : messageForFailure(text, error.code || 1);
    const diagnostic = new vscode.Diagnostic(
      new vscode.Range(0, 0, 0, 0),
      message,
      vscode.DiagnosticSeverity.Error
    );
    diagnostic.source = 'oskel';
    collection.set(document.uri, [diagnostic]);
    return;
  }

  collection.set(document.uri, toVscodeDiagnostics(found));
}

// `check` is async and its callers are event handlers, which VS Code does not
// await. A rejection would surface only as an unhandled promise in the
// extension host log, so every entry point funnels through here.
function checkSafely(document) {
  return check(document).catch((error) => {
    vscode.window.showErrorMessage(`Oskel: the check failed (${error.message}).`);
  });
}

function checkActiveFile() {
  const editor = vscode.window.activeTextEditor;
  return checkSafely(editor && editor.document);
}

// One preview panel per file. Re-running the preview of an open panel paints the
// new dump into the panel the user already has instead of stacking tabs.
const previewPanels = new Map();

// Runs the program with `--dump`, the convention every UI example follows: the
// program prints its viewport, its background, its display list and its widget
// tree, so the preview paints what the file lays out instead of guessing it.
function runDump(binary, file) {
  return new Promise((resolve, reject) => {
    execFile(
      binary,
      [file, '--dump'],
      {
        cwd: path.dirname(file),
        timeout: CHECK_TIMEOUT_MS,
        maxBuffer: 64 * 1024 * 1024,
        windowsHide: true,
      },
      (error, stdout, stderr) => {
        if (error) {
          if (error.code === 'ENOENT') {
            reject(new Error(`cannot run '${binary}'`));
            return;
          }
          const first = String(stderr || '').trim().split('\n')[0];
          reject(new Error(first || error.message));
          return;
        }
        resolve(stdout);
      }
    );
  });
}

function paintPreview(state) {
  state.panel.webview.html = uiPreview.renderHtml(state.dump, state.selected, {
    nonce: Math.random().toString(36).slice(2),
  });
}

async function previewDocument(document) {
  if (!document || document.languageId !== LANGUAGE) {
    vscode.window.showErrorMessage('Oskel: open an Oskel file to preview its UI.');
    return;
  }
  const file = document.uri.fsPath;
  await document.save();
  let dump;
  try {
    dump = uiPreview.parseDump(await runDump(resolveBinary(), file));
  } catch (error) {
    vscode.window.showErrorMessage(`Oskel: no UI preview: ${error.message}`);
    return;
  }
  const open = previewPanels.get(file);
  if (open) {
    open.dump = dump;
    open.selected = null;
    paintPreview(open);
    open.panel.reveal();
    return;
  }
  const panel = vscode.window.createWebviewPanel(
    'oskel.uiPreview',
    `Oskel UI: ${path.basename(file)}`,
    vscode.ViewColumn.Beside,
    { enableScripts: true, retainContextWhenHidden: true }
  );
  const state = { panel, dump, selected: null };
  previewPanels.set(file, state);
  panel.onDidDispose(() => previewPanels.delete(file));
  // A click answers coordinates in the dump's own space; the page swaps in the
  // new paint instead of reloading, so the scroll position survives a selection.
  panel.webview.onDidReceiveMessage((message) => {
    if (!message) return;
    let node = null;
    if (message.type === 'select') {
      node = uiPreview.hitTest(state.dump.tree, message.x, message.y);
    } else if (message.type === 'selectPath') {
      node = uiPreview.nodeAtPath(state.dump, message.path);
    } else {
      return;
    }
    state.selected = node;
    panel.webview.postMessage({
      type: 'render',
      svg: uiPreview.renderSvg(state.dump, node),
      tree: uiPreview.renderTree(state.dump, node),
      inspector: uiPreview.inspector(node, state.dump.commands),
    });
  });
  paintPreview(state);
}

// One designer per source file. The design lives in the panel, not in the file:
// nothing is written until "Export to Oskel", so a session can be abandoned
// without touching the tree.
const designers = new Map();

const DESIGN_WIDTH = 320;
const DESIGN_HEIGHT = 200;

function designTarget(folder, base) {
  const stem = base ? `${base}-ui` : 'ui';
  let target = path.join(folder, `${stem}.oskl`);
  for (let n = 2; fs.existsSync(target); n++) {
    target = path.join(folder, `${stem}-${n}.oskl`);
  }
  return target;
}

function designWidgetAt(state, pathText) {
  let node = state.root;
  for (const part of String(pathText).split('.').filter((piece) => piece !== '')) {
    const index = Number(part);
    if (!node.children || index >= node.children.length) return null;
    node = node.children[index];
  }
  return node;
}

function designMessage(state, status) {
  const editable = !!(state.selected && uiDesign.hasText(state.selected.kind));
  return {
    type: 'render',
    svg: uiPreview.renderSvg(state.dump, state.dumpNode),
    tree: uiDesign.designTree(state.root, state.selectedPath),
    inspector: uiDesign.inspectorFor(state.selected, state.dumpNode),
    text: editable ? state.selected.text : '',
    textEnabled: editable,
    status: status === undefined ? state.status : status,
  };
}

// Writes the program the design builds, runs it with `--dump` and paints what
// it printed, so the canvas is the same `std.ui` layout the export writes.
async function designRender(state, status) {
  state.status = status || '';
  state.selectedPath = uiDesign.pathOf(state.root, state.selected);
  try {
    const program = path.join(state.dir, 'design.oskl');
    fs.writeFileSync(program, uiDesign.toOskel(state.root, DESIGN_WIDTH, DESIGN_HEIGHT));
    state.dump = uiPreview.parseDump(await runDump(resolveBinary(), program));
    state.dumpNode = uiDesign.nodeFor(state.root, state.selected, state.dump);
  } catch (error) {
    state.status = `layout failed: ${error.message}`;
    // A failed layout still answers a paint: an empty viewport, so the page
    // shows the message instead of the previous picture going stale.
    state.dump = state.dump || {
      width: DESIGN_WIDTH, height: DESIGN_HEIGHT, background: 0xff202020,
      commands: [], tree: null,
    };
    state.dumpNode = null;
  }
  state.panel.webview.postMessage(designMessage(state));
}

async function designDocument(document) {
  if (!document || document.languageId !== LANGUAGE) {
    vscode.window.showErrorMessage('Oskel: open an Oskel file to design its UI.');
    return;
  }
  const file = document.uri.fsPath;
  const open = designers.get(file);
  if (open) {
    open.panel.reveal();
    return;
  }
  const folder = path.dirname(file);
  const base = path.basename(file, path.extname(file));
  const panel = vscode.window.createWebviewPanel(
    'oskel.uiDesign',
    `Oskel UI Design: ${base}`,
    vscode.ViewColumn.Beside,
    { enableScripts: true, retainContextWhenHidden: true }
  );
  const state = {
    panel,
    root: uiDesign.root(),
    selected: null,
    selectedPath: '',
    kind: uiDesign.kinds()[0],
    dump: null,
    dumpNode: null,
    status: '',
    folder,
    base,
    dir: fs.mkdtempSync(path.join(os.tmpdir(), 'oskel-design-')),
  };
  state.selected = state.root;
  designers.set(file, state);
  panel.onDidDispose(() => {
    designers.delete(file);
    fs.rmSync(state.dir, { recursive: true, force: true });
  });
  panel.webview.onDidReceiveMessage(async (message) => {
    if (!message) return;
    switch (message.type) {
      case 'add': {
        try {
          const parent = uiDesign.acceptsChildren(state.selected.kind)
            ? state.selected
            : uiDesign.parentOf(state.root, state.selected) || state.root;
          state.selected = uiDesign.add(parent, message.kind || state.kind);
          await designRender(state);
        } catch (error) {
          state.status = error.message;
          panel.webview.postMessage({ type: 'status', status: state.status });
        }
        break;
      }
      case 'delete': {
        if (state.selected === state.root) {
          state.status = 'the root widget cannot be deleted';
          panel.webview.postMessage({ type: 'status', status: state.status });
          break;
        }
        const parent = uiDesign.parentOf(state.root, state.selected);
        if (parent && uiDesign.maxChildren(parent.kind) === 1) {
          state.status = `${parent.kind} keeps one child; add a widget to replace it`;
          panel.webview.postMessage({ type: 'status', status: state.status });
          break;
        }
        uiDesign.remove(state.root, state.selected);
        state.selected = parent || state.root;
        await designRender(state);
        break;
      }
      case 'move': {
        uiDesign.move(state.root, state.selected, Number(message.delta) || 0);
        await designRender(state);
        break;
      }
      case 'duplicate': {
        const copy = uiDesign.duplicate(state.root, state.selected);
        if (copy) {
          state.selected = copy;
          await designRender(state);
        } else {
          const parent = uiDesign.parentOf(state.root, state.selected);
          state.status = state.selected === state.root
            ? 'the root widget cannot be duplicated'
            : `${parent ? parent.kind : 'that container'} holds one child`;
          panel.webview.postMessage({ type: 'status', status: state.status });
        }
        break;
      }
      case 'setText': {
        if (uiDesign.setText(state.selected, message.text)) {
          await designRender(state);
        }
        break;
      }
      case 'selectPath': {
        const node = designWidgetAt(state, message.path);
        if (node) {
          state.selected = node;
          state.selectedPath = uiDesign.pathOf(state.root, node);
          state.dumpNode = uiDesign.nodeFor(state.root, node, state.dump);
          panel.webview.postMessage(designMessage(state));
        }
        break;
      }
      case 'select': {
        const hit = uiPreview.hitTest(state.dump ? state.dump.tree : null, message.x, message.y);
        const node = uiDesign.widgetAt(state.root, state.dump, hit);
        if (node) {
          state.selected = node;
          state.selectedPath = uiDesign.pathOf(state.root, node);
          state.dumpNode = uiDesign.nodeFor(state.root, node, state.dump);
          // A click on a toggle or a slider is an interaction, not only a
          // selection: the design changes and the canvas repaints.
          if (uiDesign.interact(node, hit, message.x)) {
            await designRender(state);
          } else {
            panel.webview.postMessage(designMessage(state));
          }
        }
        break;
      }
      case 'export': {
        try {
          const target = designTarget(folder, base);
          fs.writeFileSync(target, uiDesign.toOskel(state.root, DESIGN_WIDTH, DESIGN_HEIGHT));
          const opened = await vscode.workspace.openTextDocument(target);
          await vscode.window.showTextDocument(opened);
          panel.webview.postMessage({
            type: 'status',
            status: `exported ${path.basename(target)}`,
          });
        } catch (error) {
          panel.webview.postMessage({ type: 'status', status: `export failed: ${error.message}` });
        }
        break;
      }
      default:
        break;
    }
  });

  await designRender(state, 'laying out...');
  panel.webview.html = uiDesign.renderDesignHtml({
    root: state.root,
    selected: state.selected,
    selectedPath: state.selectedPath,
    kind: state.kind,
    dump: state.dump || { width: DESIGN_WIDTH, height: DESIGN_HEIGHT, background: 0xff202020, commands: [], tree: null },
    dumpNode: state.dumpNode,
    status: state.status,
    nonce: Math.random().toString(36).slice(2),
    width: DESIGN_WIDTH,
    height: DESIGN_HEIGHT,
  });
}

function designUi() {
  const editor = vscode.window.activeTextEditor;
  return designDocument(editor && editor.document).catch((error) => {
    vscode.window.showErrorMessage(`Oskel: the UI designer failed (${error.message}).`);
  });
}

function previewUi() {
  const editor = vscode.window.activeTextEditor;
  return previewDocument(editor && editor.document).catch((error) => {
    vscode.window.showErrorMessage(`Oskel: the UI preview failed (${error.message}).`);
  });
}

function activate(context) {
  collection = vscode.languages.createDiagnosticCollection(LANGUAGE);
  context.subscriptions.push(collection);

  context.subscriptions.push(
    vscode.workspace.onDidSaveTextDocument((document) => {
      if (!config().onSave) return;
      if (saveGuard.consume(document.uri.toString())) return;
      checkSafely(document);
    }),

    // A closed file keeps no diagnostics, or a reopened one would show a stale
    // problem from a run it never had.
    vscode.workspace.onDidCloseTextDocument((document) => {
      collection.delete(document.uri);
      inFlight.delete(document.uri.toString());
    }),

    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration(CONFIG) && !config().enabled) collection.clear();
    }),

    vscode.commands.registerCommand('oskel.checkFile', checkActiveFile),
    vscode.commands.registerCommand('oskel.previewUi', previewUi),
    vscode.commands.registerCommand('oskel.designUi', designUi),
    vscode.commands.registerCommand('oskel.clearDiagnostics', () => collection.clear()),
    vscode.commands.registerCommand('oskel.startLanguageServer', startLanguageServer)
  );
}

async function startLanguageServer() {
  if (lspClient) {
    vscode.window.showInformationMessage('Oskel: the language server is already running.');
    return;
  }
  const folder = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
  const client = new LspClient(vscode, resolveLspBinary(vscode), folder);
  try {
    await client.start();
    lspClient = client;
    vscode.window.showInformationMessage('Oskel: language server started.');
  } catch (error) {
    client.stop();
    vscode.window.showErrorMessage(
      `Oskel: cannot start oskel-lsp (${error.message}). Install Oskel or set "oskel.lsp.path".`
    );
  }
}

function deactivate() {
  for (const token of inFlight.values()) if (token.kill) token.kill();
  inFlight.clear();
  if (collection) collection.dispose();
  if (lspClient) {
    lspClient.stop();
    lspClient = null;
  }
}

module.exports = { activate, deactivate };
