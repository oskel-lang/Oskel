// Canvas host for a `std.ui` program built for WebAssembly.
//
// The module must export `oskelFrame(width, height) -> int` and
// `oskelEvent(kind, a, b, c) -> int`. `oskelFrame` prints one `@@frame <json>`
// line (the display list from `ui.commands`) and `oskelEvent` receives one
// integer event. `std.ui.browser.dispatch` maps those codes to the same
// pointer, wheel and keyboard calls the native window loop uses.
//
// The host is dependency-free: it uses Canvas 2D, pointer events, keyboard
// events and a ResizeObserver, all of which a modern browser provides.

import { instantiateOskel, ExitSignal } from './oskel_host.mjs';

const decoder = new TextDecoder();
const FRAME_PREFIX = '@@frame ';
const IME_PREFIX = '@@ime ';
const WEBVIEWS_PREFIX = '@@webviews ';

export const EVENT = Object.freeze({
  POINTER_MOVE: 1,
  POINTER_DOWN: 2,
  POINTER_UP: 3,
  POINTER_LEAVE: 4,
  WHEEL: 5,
  KEY_DOWN: 6,
  TEXT: 7,
  RESIZE: 8,
  CLOSE: 9,
  TEXT_BEGIN: 10,
  TEXT_CHAR: 11,
  TEXT_END: 12,
  COMPOSE_BEGIN: 13,
  COMPOSE_CHAR: 14,
  COMPOSE_END: 15,
});

export const MOD = Object.freeze({
  CTRL: 1,
  SHIFT: 2,
  ALT: 4,
  META: 8,
});

const KEY_CODES = {
  Backspace: 8,
  Tab: 9,
  Enter: 13,
  Escape: 27,
  ' ': 32,
  PageUp: 33,
  PageDown: 34,
  End: 35,
  Home: 36,
  ArrowLeft: 37,
  ArrowUp: 38,
  ArrowRight: 39,
  ArrowDown: 40,
  Delete: 46,
};

function argb(color) {
  const value = color >>> 0;
  const a = ((value >>> 24) & 0xFF) / 255;
  const r = (value >>> 16) & 0xFF;
  const g = (value >>> 8) & 0xFF;
  const b = value & 0xFF;
  return `rgba(${r}, ${g}, ${b}, ${a})`;
}

function styleOf(cmd) {
  const style = cmd.style;
  return style && typeof style === 'object' ? style : {};
}

function roundRect(ctx, x, y, w, h, radius, corners = 15) {
  const r = Math.max(0, Math.min(radius || 0, Math.min(w, h) / 2));
  if (r <= 0) {
    ctx.rect(x, y, w, h);
    return;
  }
  if (corners === 15) {
    if (typeof ctx.roundRect === 'function') {
      ctx.roundRect(x, y, w, h, r);
      return;
    }
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r);
    ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r);
    ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
    return;
  }
  const rad = [
    (corners & 1) ? r : 0,
    (corners & 2) ? r : 0,
    (corners & 4) ? r : 0,
    (corners & 8) ? r : 0,
  ];
  if (typeof ctx.roundRect === 'function') {
    ctx.roundRect(x, y, w, h, rad);
    return;
  }
  ctx.moveTo(x + rad[0], y);
  ctx.lineTo(x + w - rad[1], y);
  if (rad[1] > 0) ctx.arcTo(x + w, y, x + w, y + rad[1], rad[1]);
  ctx.lineTo(x + w, y + h - rad[2]);
  if (rad[2] > 0) ctx.arcTo(x + w, y + h, x + w - rad[2], y + h, rad[2]);
  ctx.lineTo(x + rad[3], y + h);
  if (rad[3] > 0) ctx.arcTo(x, y + h, x, y + h - rad[3], rad[3]);
  ctx.lineTo(x, y + rad[0]);
  if (rad[0] > 0) ctx.arcTo(x, y, x + rad[0], y, rad[0]);
  ctx.closePath();
}

function imageRect(x, y, w, h, naturalWidth, naturalHeight, fit) {
  if (naturalWidth <= 0 || naturalHeight <= 0) return [x, y, w, h];
  if (fit === 0) return [x, y, w, h];
  const scale = fit === 2
    ? Math.max(w / naturalWidth, h / naturalHeight)
    : Math.min(w / naturalWidth, h / naturalHeight);
  const dw = naturalWidth * scale;
  const dh = naturalHeight * scale;
  return [x + (w - dw) / 2, y + (h - dh) / 2, dw, dh];
}

export class OskelUiHost {
  constructor(instance, options = {}) {
    this.instance = instance;
    this.canvas = options.canvas;
    this.ctx = this.canvas.getContext('2d');
    this.onError = options.onError ?? ((message) => console.error(message));
    this.width = Math.max(1, options.width ?? this.canvas.clientWidth ?? 760);
    this.height = Math.max(1, options.height ?? this.canvas.clientHeight ?? 540);
    this.frameWidth = this.width;
    this.frameHeight = this.height;
    this.capture = options.capture ?? { text: '' };
    // On-demand by default: every frame allocates in the module's bump arena,
    // so an idle animation loop would grow memory without bound. Pass a
    // positive `fps` to animate a Spinner or a timed Toast.
    this.fps = Math.max(0, options.fps ?? 0);
    this.running = this.fps > 0;
    this.lastFrame = 0;
    this.images = new Map();
    this.clipDepth = 0;
    this.pointerDown = false;
    this.raf = 0;
    this.listeners = [];
    this.onFrame = options.onFrame;
    this.observe = options.observe ?? true;
    this.previous = null;
    this.lastDamage = null;
    this.composing = false;
    this.imeArea = null;
    this.ime = options.imeElement ?? null;
    // One embedded frame per visible `webview` command, layered over the
    // canvas: a canvas cannot paint a page, so the host positions real frames.
    this.webviews = [];
    this.webviewLayer = null;
    this.clipboard = options.clipboard ??
      (typeof navigator !== 'undefined' ? navigator.clipboard : undefined);

    if (typeof this.instance.exports.oskelFrame !== 'function' ||
        typeof this.instance.exports.oskelEvent !== 'function') {
      throw new Error('the module does not export oskelFrame/oskelEvent');
    }
    this.attach();
    this.resize();
    this.frame();
    this.loop = this.loop.bind(this);
    if (this.running) this.raf = requestAnimationFrame(this.loop);
  }

  attach() {
    const listen = (target, type, handler, options) => {
      target.addEventListener(type, handler, options);
      this.listeners.push(() => target.removeEventListener(type, handler, options));
    };
    const point = (event) => {
      const rect = this.canvas.getBoundingClientRect();
      const x = Math.round((event.clientX - rect.left) * (this.frameWidth / rect.width));
      const y = Math.round((event.clientY - rect.top) * (this.frameHeight / rect.height));
      return [x, y];
    };
    const keydown = (event) => {
      if (event.isComposing || this.composing) return;
      const primary = event.ctrlKey || event.metaKey;
      if (primary && event.key.toLowerCase() === 'v') {
        event.preventDefault();
        this.paste();
        return;
      }
      if (primary && (event.key.toLowerCase() === 'z' ||
                      event.key.toLowerCase() === 'y')) {
        event.preventDefault();
      }
      const mods = (primary ? MOD.CTRL : 0) |
                   (event.shiftKey ? MOD.SHIFT : 0) |
                   (event.altKey ? MOD.ALT : 0) |
                   (event.metaKey ? MOD.META : 0);
      const points = Array.from(event.key);
      if (points.length === 1 && event.key !== ' ' &&
          !primary && !event.altKey) {
        event.preventDefault();
        this.sendEvent(EVENT.TEXT, points[0].codePointAt(0), mods);
        return;
      }
      const code = KEY_CODES[event.key] ??
        (points.length === 1 ? points[0].toUpperCase().codePointAt(0) : 0);
      if (!code) return;
      if (code === 9 || code === 32 || code === 8 || code === 13 ||
          code === 27 || (code >= 33 && code <= 40) || code === 46) {
        event.preventDefault();
      }
      this.sendEvent(EVENT.KEY_DOWN, code, mods);
    };
    const compositionStart = () => {
      this.composing = true;
      this.sendComposition('');
    };
    const compositionUpdate = (event) => {
      this.composing = true;
      this.sendComposition(event.data ?? '');
    };
    const compositionEnd = (event) => {
      this.composing = false;
      const text = event.data ?? '';
      if (text !== '') {
        this.sendText(text);
      } else {
        this.sendEvent(EVENT.COMPOSE_END);
      }
    };
    const focus = () => this.canvas.classList.add('focused');
    const blur = (event) => {
      if (this.ime && event.relatedTarget === this.ime) return;
      this.canvas.classList.remove('focused');
      if (this.composing) {
        this.composing = false;
        this.sendEvent(EVENT.COMPOSE_END);
      }
      this.sendEvent(EVENT.POINTER_LEAVE);
    };

    listen(this.canvas, 'pointerdown', (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      if (this.composing) {
        this.composing = false;
        this.sendEvent(EVENT.COMPOSE_END);
      }
      if (this.ime) {
        this.ime.focus({ preventScroll: true });
      } else {
        this.canvas.focus();
      }
      this.canvas.setPointerCapture?.(event.pointerId);
      this.pointerDown = true;
      const [x, y] = point(event);
      this.sendEvent(EVENT.POINTER_DOWN, x, y, event.shiftKey ? MOD.SHIFT : 0);
    });
    listen(this.canvas, 'pointermove', (event) => {
      const [x, y] = point(event);
      this.sendEvent(EVENT.POINTER_MOVE, x, y);
    });
    listen(this.canvas, 'pointerup', (event) => {
      if (event.button !== 0) return;
      event.preventDefault();
      this.pointerDown = false;
      this.canvas.releasePointerCapture?.(event.pointerId);
      const [x, y] = point(event);
      this.sendEvent(EVENT.POINTER_UP, x, y);
    });
    listen(this.canvas, 'pointercancel', () => {
      this.pointerDown = false;
      this.sendEvent(EVENT.POINTER_LEAVE);
    });
    listen(this.canvas, 'pointerleave', () => {
      if (!this.pointerDown) this.sendEvent(EVENT.POINTER_LEAVE);
    });
    listen(this.canvas, 'wheel', (event) => {
      event.preventDefault();
      const [x, y] = point(event);
      const scale = event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? this.frameHeight : 1;
      this.sendEvent(EVENT.WHEEL, x, y, Math.round(-event.deltaY * scale));
    }, { passive: false });
    listen(this.canvas, 'keydown', keydown);
    listen(this.canvas, 'focus', focus);
    listen(this.canvas, 'blur', blur);
    listen(this.canvas, 'compositionstart', compositionStart);
    listen(this.canvas, 'compositionupdate', compositionUpdate);
    listen(this.canvas, 'compositionend', compositionEnd);
    if (this.ime) {
      listen(this.ime, 'keydown', keydown);
      listen(this.ime, 'focus', focus);
      listen(this.ime, 'blur', blur);
      listen(this.ime, 'compositionstart', compositionStart);
      listen(this.ime, 'compositionupdate', compositionUpdate);
      listen(this.ime, 'compositionend', compositionEnd);
    }
    if (this.observe && typeof ResizeObserver === 'function') {
      this.resizeObserver = new ResizeObserver(() => this.resize());
      this.resizeObserver.observe(this.canvas);
    }
    this.canvas.tabIndex = this.canvas.tabIndex >= 0 ? this.canvas.tabIndex : 0;
  }

  sendEvent(kind, a = 0, b = 0, c = 0) {
    this.capture.text = '';
    try {
      this.instance.exports.oskelEvent(kind, a, b, c);
    } catch (error) {
      this.onError(error && error.stack ? error.stack : String(error));
    }
    this.drainClipboard();
    this.scheduleRender();
  }

  sendText(text) {
    if (!text) return;
    this.sendEvent(EVENT.TEXT_BEGIN);
    for (const ch of text) this.sendEvent(EVENT.TEXT_CHAR, ch.codePointAt(0));
    this.sendEvent(EVENT.TEXT_END);
  }

  sendComposition(text) {
    const points = Array.from(text);
    this.sendEvent(EVENT.COMPOSE_BEGIN);
    for (const ch of points) {
      this.sendEvent(EVENT.COMPOSE_CHAR, ch.codePointAt(0), 0, points.length);
    }
  }

  async paste() {
    if (!this.clipboard || typeof this.clipboard.readText !== 'function') return;
    try {
      const text = await this.clipboard.readText();
      if (text) this.sendText(text);
    } catch (error) {
      if (this.onClipboardError) this.onClipboardError(error);
    }
  }

  writeClipboard(text) {
    if (!this.clipboard || typeof this.clipboard.writeText !== 'function') return;
    Promise.resolve(this.clipboard.writeText(text)).catch((error) => {
      if (this.onClipboardError) this.onClipboardError(error);
    });
  }

  drainClipboard() {
    const prefix = '@@clipboard ';
    for (const line of this.capture.text.split('\n')) {
      if (!line.startsWith(prefix)) continue;
      try {
        this.writeClipboard(JSON.parse(line.slice(prefix.length)));
      } catch (error) {
        if (this.onClipboardError) this.onClipboardError(error);
      }
    }
  }

  resize() {
    const width = Math.max(1, Math.round(this.canvas.clientWidth || this.width));
    const height = Math.max(1, Math.round(this.canvas.clientHeight || this.height));
    if (width === this.width && height === this.height) return;
    this.width = width;
    this.height = height;
    this.previous = null;
    try {
      this.instance.exports.oskelEvent(EVENT.RESIZE, width, height, 0);
    } catch (error) {
      this.onError(error && error.stack ? error.stack : String(error));
    }
    this.scheduleRender();
  }

  scheduleRender() {
    if (this.fps > 0) {
      this.lastFrame = 0;
      return;
    }
    if (this.raf) return;
    this.raf = requestAnimationFrame(() => {
      this.raf = 0;
      this.render();
    });
  }

  render() {
    try {
      this.frame();
    } catch (error) {
      this.onError(error && error.stack ? error.stack : String(error));
    }
  }

  commandBounds(cmd) {
    if (cmd.kind === 'text') {
      return [cmd.x, cmd.y - (cmd.size || 0), cmd.w || 0, cmd.h || 0];
    }
    if (cmd.kind === 'line') {
      const width = Math.max(1, cmd.size || 1);
      const left = Math.min(cmd.x, cmd.w) - width;
      const top = Math.min(cmd.y, cmd.h) - width;
      return [left, top, Math.abs(cmd.w - cmd.x) + width * 2,
              Math.abs(cmd.h - cmd.y) + width * 2];
    }
    const style = styleOf(cmd);
    const blur = Number(style.shadowBlur || 0);
    const color = Number(style.shadowColor || 0);
    if (blur > 0 && color !== 0) {
      const pad = blur * 2;
      const dy = Math.abs(Number(style.shadowDy || 0));
      return [(cmd.x || 0) - pad, (cmd.y || 0) - pad,
              (cmd.w || 0) + pad * 2, (cmd.h || 0) + pad * 2 + dy];
    }
    return [cmd.x || 0, cmd.y || 0, cmd.w || 0, cmd.h || 0];
  }

  damage(previous, current, width, height) {
    if (!previous) return [0, 0, width, height];
    let minX = width;
    let minY = height;
    let maxX = 0;
    let maxY = 0;
    let changed = false;
    const count = Math.max(previous.length, current.length);
    for (let i = 0; i < count; i += 1) {
      const before = previous[i];
      const after = current[i];
      const different = !before || !after ||
        before.kind !== after.kind || before.x !== after.x ||
        before.y !== after.y || before.w !== after.w ||
        before.h !== after.h || before.color !== after.color ||
        before.text !== after.text || before.size !== after.size ||
        before.radius !== after.radius ||
        before.family !== after.family ||
        before.fontFile !== after.fontFile ||
        JSON.stringify(before.style ?? null) !==
          JSON.stringify(after.style ?? null);
      if (!different) continue;
      for (const cmd of [before, after]) {
        if (!cmd) continue;
        const bounds = this.commandBounds(cmd);
        if (bounds[0] < minX) minX = bounds[0];
        if (bounds[1] < minY) minY = bounds[1];
        if (bounds[0] + bounds[2] > maxX) maxX = bounds[0] + bounds[2];
        if (bounds[1] + bounds[3] > maxY) maxY = bounds[1] + bounds[3];
      }
      changed = true;
    }
    if (!changed) return [];
    const x = Math.max(0, minX - 1);
    const y = Math.max(0, minY - 1);
    const right = Math.min(width, maxX + 1);
    const bottom = Math.min(height, maxY + 1);
    if (right <= x || bottom <= y) return [];
    return [x, y, right - x, bottom - y];
  }

  positionIme(commands) {
    if (!this.ime || !this.ime.style) return;
    const rect = this.canvas.getBoundingClientRect();
    let x = 0;
    let y = 0;
    if (this.imeArea) {
      const [areaX, areaY, , areaH, caret] = this.imeArea;
      x = areaX + caret;
      y = areaY + areaH;
    } else {
      const focus = commands.find((cmd) => cmd.kind === 'focus');
      if (focus) {
        x = focus.x;
        y = focus.y + focus.h;
      }
    }
    this.ime.style.left = `${rect.left + x}px`;
    this.ime.style.top = `${rect.top + y}px`;
  }

  frame() {
    this.capture.text = '';
    this.instance.exports.oskelFrame(this.width, this.height);
    const lines = this.capture.text.split('\n');
    let line = '';
    let webviews = [];
    this.imeArea = null;
    for (const candidate of lines) {
      if (candidate.startsWith(IME_PREFIX)) {
        try {
          const area = JSON.parse(candidate.slice(IME_PREFIX.length));
          if (Array.isArray(area) && area.length === 5) this.imeArea = area;
        } catch {
          // A malformed hint only loses the caret placement, never the frame.
        }
      }
      if (candidate.startsWith(WEBVIEWS_PREFIX)) {
        try {
          const list = JSON.parse(candidate.slice(WEBVIEWS_PREFIX.length));
          if (Array.isArray(list)) webviews = list;
        } catch {
          // A malformed list only loses the embedded views, never the frame.
        }
      }
      if (candidate.startsWith(FRAME_PREFIX)) {
        line = candidate.slice(FRAME_PREFIX.length);
      }
    }
    if (!line) {
      throw new Error('oskelFrame did not print an @@frame line');
    }
    const commands = JSON.parse(line);
    let damage = this.damage(this.previous, commands, this.width, this.height);
    const dpr = window.devicePixelRatio || 1;
    if (this.canvas.width !== Math.max(1, Math.round(this.width * dpr)) ||
        this.canvas.height !== Math.max(1, Math.round(this.height * dpr))) {
      damage = [0, 0, this.width, this.height];
    }
    this.lastDamage = damage;
    this.frameWidth = this.width;
    this.frameHeight = this.height;
    this.positionIme(commands);
    if (damage.length > 0) {
      this.draw(commands, this.width, this.height, damage);
    }
    this.syncWebviews(webviews);
    this.previous = commands;
    if (this.onFrame) this.onFrame(commands);
    return commands;
  }

  // One clipped `<iframe>` per visible `webview` command, layered over the
  // canvas.
  //
  // The module already applied the clip stack and the viewport (`ui.webviews`),
  // so this maps frame coordinates to CSS pixels and diffs against the frames
  // it holds: a frame whose source or mode changed reloads, a frame past the
  // end of the list is removed, and the layer follows the canvas box. A page
  // floats above the canvas by construction, so an overlay the display list
  // paints cannot cover it; a program that must cover one hides the widget
  // (`withVisible(false)`), which drops it from the list.
  //
  // Each entry carries two rectangles: the visible one (`x`/`y`/`w`/`h`) and
  // the widget's own box (`cx`/`cy`/`cw`/`ch`). The page is laid out in the
  // second and cropped by the first -- a scroll must not resize the document,
  // so the frame keeps its box and the clipping wrapper cuts it, exactly as
  // the canvas clips every other command.
  syncWebviews(list) {
    if (!this.canvas.parentElement) return;
    const layer = this.webviewLayer ?? this.createWebviewLayer();
    const canvasRect = this.canvas.getBoundingClientRect();
    const parentRect = layer.parentElement.getBoundingClientRect();
    layer.style.left = `${canvasRect.left - parentRect.left}px`;
    layer.style.top = `${canvasRect.top - parentRect.top}px`;
    layer.style.width = `${canvasRect.width}px`;
    layer.style.height = `${canvasRect.height}px`;
    const scaleX = this.frameWidth > 0 ? canvasRect.width / this.frameWidth : 1;
    const scaleY = this.frameHeight > 0 ? canvasRect.height / this.frameHeight : 1;
    for (let i = 0; i < list.length; i += 1) {
      const entry = list[i];
      const view = this.webviews[i] ?? this.createWebviewFrame(layer);
      this.webviews[i] = view;
      const visible = [entry.x, entry.y, entry.w, entry.h].map(n => Number(n) || 0);
      const content = [entry.cx ?? entry.x, entry.cy ?? entry.y,
        entry.cw ?? entry.w, entry.ch ?? entry.h].map(n => Number(n) || 0);
      view.clip.style.left = `${visible[0] * scaleX}px`;
      view.clip.style.top = `${visible[1] * scaleY}px`;
      view.clip.style.width = `${visible[2] * scaleX}px`;
      view.clip.style.height = `${visible[3] * scaleY}px`;
      view.frame.style.left = `${(content[0] - visible[0]) * scaleX}px`;
      view.frame.style.top = `${(content[1] - visible[1]) * scaleY}px`;
      view.frame.style.width = `${content[2] * scaleX}px`;
      view.frame.style.height = `${content[3] * scaleY}px`;
      this.applyWebview(view, entry);
    }
    while (this.webviews.length > list.length) {
      const stale = this.webviews.pop();
      stale.clip.remove();
    }
  }

  createWebviewLayer() {
    const layer = document.createElement('div');
    layer.className = 'oskel-webviews';
    layer.style.position = 'absolute';
    layer.style.overflow = 'hidden';
    layer.style.pointerEvents = 'none';
    const parent = this.canvas.parentElement;
    if (getComputedStyle(parent).position === 'static') {
      parent.style.position = 'relative';
    }
    parent.appendChild(layer);
    this.webviewLayer = layer;
    return layer;
  }

  createWebviewFrame(layer) {
    // The wrapper is the visible rectangle and owns the clipping, the rounding
    // and the pointer: the page inside it may be larger than what is on
    // screen, and a click anywhere in the hole belongs to the page.
    const clip = document.createElement('div');
    clip.style.position = 'absolute';
    clip.style.overflow = 'hidden';
    clip.style.pointerEvents = 'auto';
    const frame = document.createElement('iframe');
    frame.style.position = 'absolute';
    frame.style.border = '0';
    frame.setAttribute('title', 'embedded view');
    clip.appendChild(frame);
    layer.appendChild(clip);
    return { clip, frame };
  }

  applyWebview(view, entry) {
    const frame = view.frame;
    const style = entry.style ?? {};
    const mode = entry.size ?? 0;
    const source = entry.text ?? '';
    if (frame.dataset.source !== source || frame.dataset.mode !== String(mode)) {
      if (mode === 2) {
        frame.removeAttribute('src');
        frame.srcdoc = source;
      } else {
        frame.removeAttribute('srcdoc');
        frame.src = source;
      }
      frame.dataset.source = source;
      frame.dataset.mode = String(mode);
    }
    if (style.sandbox === false) {
      frame.removeAttribute('sandbox');
    } else {
      const sandbox = style.scripts === true ? 'allow-scripts' : '';
      if (frame.getAttribute('sandbox') !== sandbox) {
        frame.setAttribute('sandbox', sandbox);
      }
    }
    const zoom = Number(style.zoom ?? 1);
    frame.style.zoom = Number.isFinite(zoom) && zoom > 0 ? String(zoom) : '1';
    const radius = Number(entry.radius ?? 0);
    view.clip.style.borderRadius = Number.isFinite(radius) && radius > 0
      ? `${radius}px`
      : '';
    view.clip.style.background = style.transparent === true ? 'transparent' : '';
  }

  draw(commands, width, height, damage) {
    const dpr = window.devicePixelRatio || 1;
    const pixelWidth = Math.max(1, Math.round(width * dpr));
    const pixelHeight = Math.max(1, Math.round(height * dpr));
    if (this.canvas.width !== pixelWidth || this.canvas.height !== pixelHeight) {
      this.canvas.width = pixelWidth;
      this.canvas.height = pixelHeight;
      this.previous = null;
      damage = [0, 0, width, height];
      this.lastDamage = damage;
    }
    const ctx = this.ctx;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const [dx, dy, dw, dh] = damage;
    ctx.clearRect(dx, dy, dw, dh);
    ctx.save();
    ctx.beginPath();
    ctx.rect(dx, dy, dw, dh);
    ctx.clip();
    ctx.textBaseline = 'alphabetic';
    this.clipDepth = 0;
    for (const cmd of commands) {
      const kind = cmd.kind;
      if (kind === 'clip') {
        const style = styleOf(cmd);
        ctx.save();
        ctx.beginPath();
        roundRect(ctx, cmd.x, cmd.y, cmd.w, cmd.h, cmd.radius,
                  Number(style.corners ?? 15));
        ctx.clip();
        this.clipDepth += 1;
        continue;
      }
      if (kind === 'clipEnd') {
        if (this.clipDepth > 0) {
          ctx.restore();
          this.clipDepth -= 1;
        }
        continue;
      }
      if (kind === 'rect') {
        const style = styleOf(cmd);
        const corners = Number(style.corners ?? 15);
        const shadowColor = Number(style.shadowColor || 0);
        const blur = Number(style.shadowBlur || 0);
        if (blur > 0 && shadowColor !== 0) {
          ctx.save();
          ctx.shadowColor = argb(shadowColor);
          ctx.shadowBlur = blur;
          ctx.shadowOffsetX = 0;
          ctx.shadowOffsetY = Number(style.shadowDy || 0);
          ctx.fillStyle = argb(shadowColor);
          ctx.beginPath();
          roundRect(ctx, cmd.x, cmd.y, cmd.w, cmd.h, cmd.radius, corners);
          ctx.fill();
          ctx.restore();
        }
        const gradientTo = style.gradientTo;
        if (gradientTo !== undefined && gradientTo !== null) {
          const vertical = Number(style.gradientDir || 0) === 0;
          const gradient = vertical
            ? ctx.createLinearGradient(cmd.x, cmd.y, cmd.x, cmd.y + cmd.h)
            : ctx.createLinearGradient(cmd.x, cmd.y, cmd.x + cmd.w, cmd.y);
          gradient.addColorStop(0, argb(cmd.color));
          gradient.addColorStop(1, argb(gradientTo));
          ctx.fillStyle = gradient;
        } else {
          ctx.fillStyle = argb(cmd.color);
        }
        ctx.beginPath();
        roundRect(ctx, cmd.x, cmd.y, cmd.w, cmd.h, cmd.radius, corners);
        ctx.fill();
        continue;
      }
      if (kind === 'line') {
        ctx.strokeStyle = argb(cmd.color);
        ctx.lineWidth = Math.max(1, cmd.size || 1);
        ctx.lineCap = 'round';
        ctx.lineJoin = 'round';
        ctx.beginPath();
        ctx.moveTo(cmd.x, cmd.y);
        ctx.lineTo(cmd.w, cmd.h);
        ctx.stroke();
        continue;
      }
      if (kind === 'focus') {
        const style = styleOf(cmd);
        ctx.strokeStyle = argb(cmd.color);
        ctx.lineWidth = Math.max(1, cmd.size || 1);
        ctx.beginPath();
        roundRect(ctx, cmd.x + 0.5, cmd.y + 0.5, cmd.w - 1, cmd.h - 1,
                  cmd.radius, Number(style.corners ?? 15));
        ctx.stroke();
        continue;
      }
      if (kind === 'text') {
        const style = styleOf(cmd);
        const size = Math.max(1, cmd.size || 14);
        const weight = Number(style.weight || 400);
        const spacing = Number(style.letterSpacing || 0);
        const align = Number(style.align || 0);
        const family = cmd.family
          ? String(cmd.family)
          : 'system-ui, -apple-system, "Segoe UI", sans-serif';
        ctx.font = `${weight} ${size}px ${family}`;
        ctx.fillStyle = argb(cmd.color);
        const text = cmd.text ?? '';
        let x = cmd.x;
        if (align) {
          const advance = ctx.measureText(text).width;
          x = align === 1
            ? cmd.x + (cmd.w - advance) / 2
            : cmd.x + cmd.w - advance;
          if (x < cmd.x) x = cmd.x;
        }
        if (spacing) {
          for (const ch of text) {
            ctx.fillText(ch, x, cmd.y);
            x += ctx.measureText(ch).width + spacing;
          }
        } else {
          ctx.fillText(text, x, cmd.y);
        }
        continue;
      }
      if (kind === 'image') {
        this.drawImage(cmd);
      }
    }
    while (this.clipDepth > 0) {
      ctx.restore();
      this.clipDepth -= 1;
    }
    ctx.restore();
  }

  drawImage(cmd) {
    const source = cmd.text;
    if (!source) return;
    let image = this.images.get(source);
    if (!image) {
      image = new Image();
      image.decoding = 'async';
      image.onload = () => {
        this.previous = null;
        this.scheduleRender();
      };
      image.onerror = () => {};
      image.src = source;
      this.images.set(source, image);
    }
    if (!image.complete || image.naturalWidth <= 0) return;
    const [x, y, w, h] = imageRect(cmd.x, cmd.y, cmd.w, cmd.h,
                                 image.naturalWidth, image.naturalHeight, cmd.size);
    const ctx = this.ctx;
    if (cmd.size === 2) {
      ctx.save();
      ctx.beginPath();
      ctx.rect(cmd.x, cmd.y, cmd.w, cmd.h);
      ctx.clip();
      ctx.drawImage(image, x, y, w, h);
      ctx.restore();
    } else {
      ctx.drawImage(image, x, y, w, h);
    }
  }

  loop(now) {
    if (!this.running) return;
    if (!this.lastFrame || now - this.lastFrame >= 1000 / this.fps) {
      this.lastFrame = now;
      try {
        this.frame();
      } catch (error) {
        this.onError(error && error.stack ? error.stack : String(error));
      }
    }
    this.raf = requestAnimationFrame(this.loop);
  }

  stop() {
    this.running = false;
    cancelAnimationFrame(this.raf);
    for (const remove of this.listeners) remove();
    this.listeners = [];
    this.resizeObserver?.disconnect();
    if (this.webviewLayer) {
      this.webviewLayer.remove();
      this.webviewLayer = null;
    }
    this.webviews = [];
  }
}

export async function startOskelUi(bytes, options = {}) {
  if (!options.canvas) throw new Error('startOskelUi needs a canvas');
  const capture = { text: '' };
  const instance = await instantiateOskel(bytes, {
    write(fd, data) {
      if (fd === 2) {
        (options.onError ?? ((message) => console.error(message)))(decoder.decode(data));
      } else {
        capture.text += decoder.decode(data);
      }
    },
  });
  try {
    instance.exports._start();
  } catch (error) {
    if (!(error instanceof ExitSignal) || error.code !== 0) throw error;
  }
  return new OskelUiHost(instance, { ...options, capture });
}
