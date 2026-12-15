'use strict';

// The designer's model and its code generation.
//
// It does not re-implement `std.ui`: the model holds kinds, `toOskel` writes the
// program that builds them, and the canvas paints the `--dump` that program
// prints. The exported file and the picture are therefore the same tree.
//
// Like `ui-preview.js` this module imports no `vscode`, which is what lets
// `node --test` drive it and run the generated program through the compiler.

const preview = require('./ui-preview.js');

const KINDS = [
  'Text', 'Button', 'Checkbox', 'TextField', 'Switch', 'Slider',
  'ProgressBar', 'Link', 'Badge', 'Avatar', 'Divider', 'Spinner',
  'Chip', 'Alert', 'Skeleton', 'EmptyState', 'Spacer',
  'Column', 'Row', 'Card', 'Panel',
];
const CONTAINERS = ['Column', 'Row', 'Card', 'Panel'];
const SINGLE_CHILD = ['Card', 'Panel'];
const TEXT_KINDS = [
  'Text', 'Button', 'Checkbox', 'TextField', 'Switch', 'Link', 'Badge',
  'Avatar', 'Chip', 'Alert', 'EmptyState', 'Card',
];
const STATE_KINDS = ['Checkbox', 'Switch', 'Chip'];
const VALUE_KINDS = ['Slider'];

/** A widget: its kind, the label a leaf shows, its state and its children. */
function widget(kind, text) {
  return {
    kind,
    text: text === undefined ? null : text,
    checked: false,
    value: 50,
    children: [],
  };
}

function kinds() {
  return KINDS.slice();
}

function acceptsChildren(kind) {
  return CONTAINERS.includes(kind);
}

/** Whether `kind` shows a text label the designer can edit. */
function hasText(kind) {
  return TEXT_KINDS.includes(kind);
}

/** The most children `kind` holds; a single-child container takes one. */
function maxChildren(kind) {
  return SINGLE_CHILD.includes(kind) ? 1 : Infinity;
}

/** Whether `kind` carries an on/off state a canvas click toggles. */
function hasState(kind) {
  return STATE_KINDS.includes(kind);
}

/** Whether `kind` carries an integer value a canvas click sets. */
function hasValue(kind) {
  return VALUE_KINDS.includes(kind);
}

/** Replaces the label of a text-bearing widget; a label-less kind is refused. */
function setText(node, text) {
  if (!node || !hasText(node.kind)) return false;
  node.text = text === null || text === undefined ? '' : String(text);
  return true;
}

/** A new design: a column with a label and a button, so the canvas has content. */
function root() {
  const column = widget('Column');
  column.children.push(widget('Text', 'Text'));
  column.children.push(widget('Button', 'Button'));
  return column;
}

function defaultText(kind) {
  switch (kind) {
    case 'Text':
      return 'Text';
    case 'Button':
      return 'Button';
    case 'Checkbox':
      return 'Checkbox';
    case 'TextField':
      return 'Placeholder';
    case 'Switch':
      return 'Switch';
    case 'Link':
      return 'Link';
    case 'Badge':
      return 'Badge';
    case 'Avatar':
      return 'Avatar';
    case 'Chip':
      return 'Chip';
    case 'Alert':
      return 'Something happened';
    case 'EmptyState':
      return 'Nothing here';
    case 'Card':
      return 'Card';
    default:
      return null;
  }
}

/**
 * Appends a widget of `kind` to `parent`. A single-child container takes the
 * new widget in place of its child; a new one starts with a text child so the
 * canvas and the exported program show the same tree.
 */
function add(parent, kind) {
  if (!acceptsChildren(parent.kind)) {
    throw new Error(`${parent.kind} holds no children`);
  }
  if (!KINDS.includes(kind)) {
    throw new Error(`unknown widget '${kind}'`);
  }
  const child = widget(kind, defaultText(kind));
  if (SINGLE_CHILD.includes(kind)) {
    child.children.push(widget('Text', 'Text'));
  }
  if (parent.children.length >= maxChildren(parent.kind)) {
    parent.children[0] = child;
  } else {
    parent.children.push(child);
  }
  return child;
}

/** The parent of `node`, or `null` for the root and for a stranger. */
function parentOf(rootNode, node) {
  for (const child of rootNode.children) {
    if (child === node) return rootNode;
    const found = parentOf(child, node);
    if (found) return found;
  }
  return null;
}

/**
 * Removes `node` from the design; the root itself and the only child of a
 * single-child container cannot be removed.
 */
function remove(rootNode, node) {
  const parent = parentOf(rootNode, node);
  if (!parent || SINGLE_CHILD.includes(parent.kind)) return false;
  parent.children.splice(parent.children.indexOf(node), 1);
  return true;
}

/** Moves `node` one place towards the start (-1) or the end (+1). */
function move(rootNode, node, delta) {
  const parent = parentOf(rootNode, node);
  if (!parent) return false;
  const from = parent.children.indexOf(node);
  const to = from + delta;
  if (to < 0 || to >= parent.children.length) return false;
  parent.children.splice(from, 1);
  parent.children.splice(to, 0, node);
  return true;
}

/** Flips the on/off state of a toggle widget. */
function toggle(node) {
  if (!node || !hasState(node.kind)) return false;
  node.checked = !node.checked;
  return true;
}

/** Sets a slider's value, clamped to 0..100; false when it did not move. */
function setValue(node, value) {
  if (!node || !hasValue(node.kind)) return false;
  const next = Math.max(0, Math.min(100, Math.round(Number(value) || 0)));
  if (next === node.value) return false;
  node.value = next;
  return true;
}

/**
 * Applies a canvas click to a stateful widget: a toggle flips and a slider
 * takes the position of `x` in its frame. True when the design changed.
 */
function interact(node, frame, x) {
  if (!node) return false;
  if (hasState(node.kind)) return toggle(node);
  if (hasValue(node.kind) && frame && frame.w > 0) {
    return setValue(node, ((x - frame.x) / frame.w) * 100);
  }
  return false;
}

function cloneWidget(node) {
  const copy = widget(node.kind, node.text);
  copy.checked = node.checked;
  copy.value = node.value;
  copy.children = node.children.map(cloneWidget);
  return copy;
}

/**
 * Inserts a deep copy of `node` right after it. The root and a child of a
 * single-child container have no room for a sibling, so they answer `null`.
 */
function duplicate(rootNode, node) {
  const parent = parentOf(rootNode, node);
  if (!parent || parent.children.length >= maxChildren(parent.kind)) return null;
  const copy = cloneWidget(node);
  parent.children.splice(parent.children.indexOf(node) + 1, 0, copy);
  return copy;
}

function quote(text) {
  return `"${String(text === null || text === undefined ? '' : text)
    .replace(/\\/g, '\\\\')
    .replace(/"/g, '\\"')}"`;
}

/** The state variable each toggle and slider reads and writes. */
function stateNames(rootNode) {
  const names = new Map();
  let next = 0;
  const visit = (node) => {
    if (hasState(node.kind)) names.set(node, `checked${next++}`);
    else if (hasValue(node.kind)) names.set(node, `value${next++}`);
    node.children.forEach(visit);
  };
  visit(rootNode);
  return names;
}

/** The callback a stateful widget gets: store the value; the view effect rebuilds. */
function stateCallback(name, parameter, type) {
  return `(${parameter}: ${type}) => { ${name}.set(${parameter}); }`;
}

function expression(node, indent, names) {
  switch (node.kind) {
    case 'Column':
      return container('ui.Column(theme.spacingMedium, [', node, indent, names);
    case 'Row':
      return container('ui.Row(theme.spacingSmall, [', node, indent, names);
    case 'Text':
      return `ui.Text(${quote(node.text)}, theme.fontBody)`;
    case 'Button':
      return `ui.Button(${quote(node.text)}, () => { })`;
    case 'Checkbox':
      return `ui.Checkbox(${quote(node.text)}, ${names.get(node)}.get(), `
        + `${stateCallback(names.get(node), 'checked', 'bool')})`;
    case 'TextField':
      return `ui.TextField("", ${quote(node.text)}, (value: string) => { })`;
    case 'Switch':
      return `ui.Switch(${quote(node.text)}, ${names.get(node)}.get(), `
        + `${stateCallback(names.get(node), 'checked', 'bool')})`;
    case 'Slider':
      return `ui.Slider(0, 100, ${names.get(node)}.get(), `
        + `${stateCallback(names.get(node), 'value', 'int')})`;
    case 'ProgressBar':
      return 'ui.ProgressBar(50, 100)';
    case 'Link':
      return `ui.Link(${quote(node.text)}, () => { })`;
    case 'Badge':
      return `ui.Badge(${quote(node.text)})`;
    case 'Avatar':
      return `ui.Avatar(${quote(node.text)})`;
    case 'Chip':
      return `ui.Chip(${quote(node.text)}, ${names.get(node)}.get(), `
        + `${stateCallback(names.get(node), 'selected', 'bool')})`;
    case 'Alert':
      return `ui.Alert(${quote(node.text)}, nil)`;
    case 'Skeleton':
      return 'ui.Skeleton(120, 16)';
    case 'EmptyState':
      return `ui.EmptyState(${quote(node.text)}, "Nothing here yet.", nil)`;
    case 'Divider':
      return 'ui.Divider()';
    case 'Spinner':
      return 'ui.Spinner()';
    case 'Card':
      return singleChild(`ui.Card(${quote(node.text)},`, node, indent, names);
    case 'Panel':
      return singleChild('ui.Panel(theme.surface, theme.spacingMedium,', node, indent, names);
    case 'Spacer':
      return 'ui.Spacer(8)';
    default:
      throw new Error(`no program for '${node.kind}'`);
  }
}

function container(head, node, indent, names) {
  if (node.children.length === 0) return `${head}])`;
  const inner = `${indent}  `;
  const rows = node.children.map((child) => `${inner}${expression(child, inner, names)},\n`);
  return `${head}\n${rows.join('')}${indent}])`;
}

function singleChild(head, node, indent, names) {
  const inner = `${indent}  `;
  const child = node.children.length === 0
    ? 'ui.Spacer(0)'
    : expression(node.children[0], inner, names);
  return `${head}\n${inner}${child})`;
}

/**
 * The program that builds `rootNode` and prints the same `--dump` a hand-written
 * example does, so the designer can paint what it generated.
 */
function toOskel(rootNode, width, height) {
  const names = stateNames(rootNode);
  const state = [];
  for (const [node, name] of names) {
    state.push(`let ${name} = ui.signal(${hasState(node.kind)
      ? (node.checked ? 'true' : 'false')
      : node.value});`);
  }
  const view = names.size === 0 ? '' : `_ = ui.effect(() => {
  root.children = content().children;
  ui.layout(root, WIDTH, HEIGHT);
});

`;
  const layout = names.size === 0 ? 'ui.layout(root, WIDTH, HEIGHT);\n' : '';
  return `// Generated by the Oskel UI designer. Edit it like any program.
import std.json as json;
import std.ui as ui;

const WIDTH = ${width};
const HEIGHT = ${height};

let theme = ui.darkTheme();
var root = nil;
${state.length === 0 ? '' : state.join('\n') + '\n'}
fn content(): any {
  return ${expression(rootNode, '  ', names)};
}

root = content();
${view}${layout}
let argv = args();
if (len(argv) > 0 && argv[0] == "--dump") {
  print(json.stringify({
    "width": WIDTH,
    "height": HEIGHT,
    "background": theme.background,
    "commands": ui.commands(root),
    "tree": ui.describe(root),
  }));
}
`;
}

/** The child indices from the root to `node`, or `null`. */
function pathOf(rootNode, node) {
  const walk = (current, prefix) => {
    if (current === node) return prefix;
    for (let i = 0; i < current.children.length; i++) {
      const found = walk(current.children[i], prefix === '' ? String(i) : `${prefix}.${i}`);
      if (found !== null) return found;
    }
    return null;
  };
  return walk(rootNode, '');
}

/**
 * The dumped children that correspond to `model`'s children. A card wraps its
 * content in a column of its own, so its child is one level deeper than the
 * model's.
 */
function dumpedChildren(dumpNode, model) {
  if (!dumpNode) return [];
  if (model && model.kind === 'Card') {
    const inner = dumpNode.children && dumpNode.children[0];
    return inner && inner.children ? inner.children : [];
  }
  return dumpNode.children || [];
}

function contains(dumpNode, target) {
  if (dumpNode === target) return true;
  return (dumpNode.children || []).some((child) => contains(child, target));
}

/** The dumped node at the same place as `node`, or `null`. */
function nodeFor(rootNode, node, dump) {
  if (!dump || !dump.tree) return null;
  const walk = (model, dumped) => {
    if (model === node) return dumped;
    const kids = dumpedChildren(dumped, model);
    for (let i = 0; i < model.children.length && i < kids.length; i++) {
      const found = walk(model.children[i], kids[i]);
      if (found) return found;
    }
    return null;
  };
  return walk(rootNode, dump.tree);
}

/** The design widget a dumped node belongs to, or `null`. */
function widgetAt(rootNode, dump, node) {
  if (!node || !dump || !dump.tree) return null;
  const walk = (model, dumped) => {
    if (dumped === node) return model;
    // A card's own column is not part of the model; the click belongs to the
    // card, not to a widget the designer cannot select.
    if (model.kind === 'Card' && (dumped.children || [])[0] === node) return model;
    const kids = dumpedChildren(dumped, model);
    for (let i = 0; i < kids.length; i++) {
      if (i >= model.children.length) {
        // A widget with internal children the model does not show (an empty
        // state) answers itself for a click inside it.
        if (contains(kids[i], node)) return model;
        continue;
      }
      const found = walk(model.children[i], kids[i]);
      if (found) return found;
    }
    return null;
  };
  return walk(rootNode, dump.tree);
}

/** The design tree as rows, marking the selected path. */
function designTree(rootNode, selectedPath) {
  const rows = [];
  const walk = (node, path, depth) => {
    const mark = path === selectedPath ? ' sel' : '';
    const label = node.text === null ? node.kind : `${node.kind}  "${node.text}"`;
    rows.push(`<div class="row${mark}" data-path="${path}" style="padding-left:${6 + depth * 14}px">${preview.escapeXml(label)}</div>`);
    node.children.forEach((child, index) => {
      walk(child, path === '' ? String(index) : `${path}.${index}`, depth + 1);
    });
  };
  walk(rootNode, '', 0);
  return rows.join('');
}

/** The property sheet of a design widget, with the frame the dump gave it. */
function inspectorFor(node, dumpNode) {
  if (!node) return 'Select a widget.';
  const lines = [node.kind];
  if (node.text !== null) lines.push(`label  "${node.text}"`);
  if (hasState(node.kind)) lines.push(`checked  ${node.checked}`);
  if (hasValue(node.kind)) lines.push(`value  ${node.value}`);
  if (node.children.length > 0) lines.push(`children  ${node.children.length}`);
  if (dumpNode) {
    lines.push(`frame  ${dumpNode.x}, ${dumpNode.y}  ${dumpNode.w} x ${dumpNode.h}`);
  } else {
    lines.push('frame  (not laid out)');
  }
  return lines.join('\n');
}

/** The designer page: palette, toolbar, canvas, tree and inspector. */
function renderDesignHtml(state) {
  const nonce = state.nonce || '';
  const svg = preview.renderSvg(state.dump, state.dumpNode);
  const tree = designTree(state.root, state.selectedPath);
  const sheet = preview.escapeXml(inspectorFor(state.selected, state.dumpNode));
  const palette = KINDS.map((kind) => {
    const mark = kind === state.kind ? ' sel' : '';
    return `<button class="chip${mark}" data-kind="${kind}">${kind}</button>`;
  }).join('');
  const editable = !!(state.selected && hasText(state.selected.kind));
  const labelValue = editable ? preview.escapeXml(state.selected.text || '') : '';
  return `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'nonce-${nonce}';">
<style>
  body { margin: 0; font: 12px system-ui, sans-serif; background: #1e1e1e; color: #ddd; display: flex; flex-direction: column; height: 100vh; }
  #toolbar { display: flex; gap: 6px; align-items: center; padding: 6px 8px; border-bottom: 1px solid #333; flex-wrap: wrap; }
  .chip { background: #2d2d2d; color: #ddd; border: 1px solid #444; border-radius: 10px; padding: 2px 10px; cursor: pointer; }
  .chip.sel { background: #094771; border-color: #2d7ff9; }
  button.action { background: #2d2d2d; color: #ddd; border: 1px solid #444; border-radius: 3px; padding: 3px 10px; cursor: pointer; }
  #label { background: #1e1e1e; color: #ddd; border: 1px solid #444; border-radius: 3px; padding: 3px 6px; width: 140px; }
  #label:disabled { opacity: .5; }
  #status { margin-left: auto; color: #9cdcfe; }
  #main { flex: 1; display: flex; min-height: 0; }
  #svgwrap { flex: 1; overflow: auto; padding: 8px; }
  #svg { background: #111; max-width: 100%; height: auto; }
  #side { width: 280px; border-left: 1px solid #333; display: flex; flex-direction: column; min-height: 0; }
  #tree { flex: 1; overflow: auto; padding: 4px 0; }
  .row { padding: 2px 6px; cursor: pointer; white-space: nowrap; }
  .row:hover { background: #2a2d2e; }
  .row.sel { background: #094771; }
  #inspector { margin: 0; padding: 8px; border-top: 1px solid #333; white-space: pre; font: 12px monospace; color: #ccc; }
</style>
</head>
<body>
<div id="toolbar"><span id="palette">${palette}</span>
  <label>Label <input id="label" value="${labelValue}"${editable ? '' : ' disabled'}></label>
  <button class="action" id="add">Add</button>
  <button class="action" id="delete">Delete</button>
  <button class="action" id="up">Up</button>
  <button class="action" id="down">Down</button>
  <button class="action" id="duplicate">Duplicate</button>
  <button class="action" id="export">Export to Oskel</button>
  <span id="status">${preview.escapeXml(state.status || '')}</span>
</div>
<div id="main">
  <div id="svgwrap"><svg id="svg" xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${state.width} ${state.height}" width="${state.width}" height="${state.height}">${svg}</svg></div>
  <div id="side"><div id="tree">${tree}</div><pre id="inspector">${sheet}</pre></div>
</div>
<script nonce="${nonce}">
  const vscode = acquireVsCodeApi();
  const WIDTH = ${state.width};
  const HEIGHT = ${state.height};
  let kind = ${JSON.stringify(state.kind || KINDS[0])};
  const post = (message) => vscode.postMessage(message);
  document.getElementById('palette').addEventListener('click', (event) => {
    const chip = event.target.closest('[data-kind]');
    if (!chip) return;
    kind = chip.dataset.kind;
    for (const other of document.querySelectorAll('[data-kind]')) {
      other.classList.toggle('sel', other === chip);
    }
  });
  const labelInput = document.getElementById('label');
  const applyLabel = () => post({ type: 'setText', text: labelInput.value });
  labelInput.addEventListener('change', applyLabel);
  labelInput.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') {
      event.preventDefault();
      applyLabel();
    }
  });
  document.getElementById('add').addEventListener('click', () => post({ type: 'add', kind }));
  document.getElementById('delete').addEventListener('click', () => post({ type: 'delete' }));
  document.getElementById('up').addEventListener('click', () => post({ type: 'move', delta: -1 }));
  document.getElementById('down').addEventListener('click', () => post({ type: 'move', delta: 1 }));
  document.getElementById('duplicate').addEventListener('click', () => post({ type: 'duplicate' }));
  document.getElementById('export').addEventListener('click', () => post({ type: 'export' }));
  document.getElementById('tree').addEventListener('click', (event) => {
    const row = event.target.closest('[data-path]');
    if (row) post({ type: 'selectPath', path: row.dataset.path });
  });
  document.getElementById('svgwrap').addEventListener('click', (event) => {
    const svg = document.getElementById('svg');
    if (!svg || !svg.contains(event.target)) return;
    const box = svg.getBoundingClientRect();
    if (box.width === 0 || box.height === 0) return;
    post({
      type: 'select',
      x: Math.round((event.clientX - box.left) * WIDTH / box.width),
      y: Math.round((event.clientY - box.top) * HEIGHT / box.height),
    });
  });
  window.addEventListener('message', (event) => {
    const message = event.data;
    if (!message) return;
    if (message.type === 'render') {
      document.getElementById('svg').innerHTML = message.svg;
      document.getElementById('tree').innerHTML = message.tree;
      document.getElementById('inspector').textContent = message.inspector;
      labelInput.disabled = !message.textEnabled;
      labelInput.value = message.textEnabled ? (message.text || '') : '';
      if (message.status !== undefined) document.getElementById('status').textContent = message.status;
    } else if (message.type === 'status') {
      document.getElementById('status').textContent = message.status;
    }
  });
</script>
</body>
</html>`;
}

module.exports = {
  kinds,
  acceptsChildren,
  maxChildren,
  hasText,
  hasState,
  hasValue,
  setText,
  toggle,
  setValue,
  interact,
  root,
  add,
  parentOf,
  remove,
  move,
  duplicate,
  toOskel,
  pathOf,
  nodeFor,
  widgetAt,
  designTree,
  inspectorFor,
  renderDesignHtml,
};
