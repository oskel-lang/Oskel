// WASI-backed host for an Oskel WebAssembly module (Node only).
//
// The module still imports the `oskel` namespace, but this adapter implements
// its streams and clocks through the `wasi_snapshot_preview1` functions, so the
// same module runs under a host that already provides a WASI runtime.

import { WASI } from 'node:wasi';
import { createOskelImports, ExitSignal, RuntimeErrorSignal } from './oskel_host.mjs';

const encoder = new TextEncoder();
const decoder = new TextDecoder();

function readU64(view, address) {
  return view.getBigUint64(address, true);
}

const RIGHT_FD_READ = 1n << 1n;
const RIGHT_FD_SEEK = 1n << 2n;
const RIGHT_FD_TELL = 1n << 5n;
const RIGHT_FD_WRITE = 1n << 6n;
const RIGHT_FD_READDIR = 1n << 14n;
const RIGHT_FD_FILESTAT_GET = 1n << 21n;
const OFLAGS_CREAT = 1;
const OFLAGS_DIRECTORY = 2;
const OFLAGS_TRUNC = 8;
const FDFLAGS_APPEND = 1;
const FILETYPE_DIRECTORY = 3;
const FILETYPE_REGULAR = 4;

// The `std.fs` surface over WASI preview1. The module resolves a guest path to
// a preopen and a relative path; `cwd` is virtual, because WASI has no
// `chdir`. Handles are the WASI descriptors.
export function createWasiFs(wasi, getInstance) {
  const api = wasi.wasiImport;
  let cwd = '/';
  let discovered = null;

  const instance = () => {
    const value = getInstance();
    if (!value) throw new Error('the WASI instance is not ready');
    return value;
  };
  const memory = () => instance().exports.memory;
  const alloc = (n) => instance().exports.__oskel_alloc(n) >>> 0;
  const view = () => new DataView(memory().buffer);
  const bytesAt = (ptr, len) => new Uint8Array(memory().buffer, ptr >>> 0, len >>> 0);

  function putString(text) {
    const bytes = encoder.encode(text);
    const ptr = alloc(bytes.length);
    new Uint8Array(memory().buffer, ptr, bytes.length).set(bytes);
    return { ptr, len: bytes.length };
  }

  function preopens() {
    if (discovered !== null) return discovered;
    const list = [];
    const buf = alloc(8);
    const nameBuf = alloc(4096);
    for (let fd = 3; fd < 128; fd += 1) {
      if (api.fd_prestat_get(fd, buf) !== 0) continue;
      const len = view().getUint32(buf + 4, true);
      if (api.fd_prestat_dir_name(fd, nameBuf, len) !== 0) continue;
      const guest = decoder.decode(bytesAt(nameBuf, len));
      list.push({ fd, guest: guest === '/' ? '/' : guest.replace(/\/+$/, '') });
    }
    discovered = list;
    if (list.length > 0) cwd = list[0].guest;
    return list;
  }

  function normalize(target) {
    const absolute = target.startsWith('/') ? target : `${cwd}/${target}`;
    const parts = [];
    for (const part of absolute.split('/')) {
      if (part === '' || part === '.') continue;
      if (part === '..') {
        parts.pop();
        continue;
      }
      parts.push(part);
    }
    return `/${parts.join('/')}`;
  }

  function locate(target) {
    const absolute = normalize(target);
    let best = null;
    for (const entry of preopens()) {
      if (entry.guest === '/' || absolute === entry.guest ||
          absolute.startsWith(`${entry.guest}/`)) {
        if (best === null || entry.guest.length > best.guest.length) best = entry;
      }
    }
    if (best === null) throw new Error(`no preopen covers '${target}'`);
    let rel = best.guest === '/' ? absolute.slice(1) : absolute.slice(best.guest.length + 1);
    if (rel === '') rel = '.';
    return { fd: best.fd, rel, absolute };
  }

  function open(target, mode) {
    const { fd, rel } = locate(target);
    const oflags = mode === 1 ? OFLAGS_CREAT | OFLAGS_TRUNC
      : mode === 2 ? OFLAGS_CREAT : 0;
    const fdflags = mode === 2 ? FDFLAGS_APPEND : 0;
    const rights = mode === 0
      ? RIGHT_FD_READ | RIGHT_FD_SEEK | RIGHT_FD_TELL | RIGHT_FD_FILESTAT_GET
      : RIGHT_FD_WRITE | RIGHT_FD_SEEK | RIGHT_FD_TELL | RIGHT_FD_FILESTAT_GET;
    const path = putString(rel);
    const out = alloc(4);
    const err = api.path_open(fd, 0, path.ptr, path.len, oflags, rights, rights, fdflags, out);
    if (err !== 0) return null;
    return view().getUint32(out, true);
  }

  // `fd_fdstat_get` answers 0 exactly for a descriptor WASI still knows.
  function ready(handle) {
    const out = alloc(24);
    return api.fd_fdstat_get(handle, out) === 0;
  }

  function read(handle, count) {
    const parts = [];
    let total = 0;
    const chunk = alloc(65536);
    const iovec = alloc(8);
    const nread = alloc(4);
    for (;;) {
      const want = count < 0 ? 65536 : Math.min(65536, count - total);
      if (want <= 0) break;
      view().setUint32(iovec, chunk, true);
      view().setUint32(iovec + 4, want, true);
      if (api.fd_read(handle, iovec, 1, nread) !== 0) break;
      const n = view().getUint32(nread, true);
      if (n === 0) break;
      parts.push(Buffer.from(bytesAt(chunk, n)));
      total += n;
    }
    return Buffer.concat(parts);
  }

  function write(handle, bytes) {
    const ptr = bytes.byteOffset >>> 0;
    const len = bytes.byteLength >>> 0;
    const iovec = alloc(8);
    const nwritten = alloc(4);
    view().setUint32(iovec, ptr, true);
    view().setUint32(iovec + 4, len, true);
    if (api.fd_write(handle, iovec, 1, nwritten) !== 0) return null;
    return view().getUint32(nwritten, true);
  }

  function seek(handle, offset, origin) {
    const out = alloc(8);
    if (api.fd_seek(handle, offset, origin, out) !== 0) return null;
    return view().getBigInt64(out, true);
  }

  function close(handle) {
    return api.fd_close(handle) === 0;
  }

  function remove(target) {
    const { fd, rel } = locate(target);
    const path = putString(rel);
    return api.path_unlink_file(fd, path.ptr, path.len) === 0;
  }

  function rename(from, to) {
    const source = locate(from);
    const target = locate(to);
    const fromPath = putString(source.rel);
    const toPath = putString(target.rel);
    return api.path_rename(source.fd, fromPath.ptr, fromPath.len,
                            target.fd, toPath.ptr, toPath.len) === 0;
  }

  function mkdir(target) {
    const { fd, rel } = locate(target);
    const path = putString(rel);
    return api.path_create_directory(fd, path.ptr, path.len) === 0;
  }

  function rmdir(target) {
    const { fd, rel } = locate(target);
    const path = putString(rel);
    return api.path_remove_directory(fd, path.ptr, path.len) === 0;
  }

  function list(target) {
    const { fd, rel } = locate(target);
    const path = putString(rel);
    const out = alloc(4);
    const rights = RIGHT_FD_READDIR | RIGHT_FD_FILESTAT_GET;
    if (api.path_open(fd, 0, path.ptr, path.len, OFLAGS_DIRECTORY,
                      rights, rights, 0, out) !== 0) {
      return null;
    }
    const directory = view().getUint32(out, true);
    const buffer = alloc(4096);
    const used = alloc(4);
    const names = [];
    let cookie = 0n;
    for (;;) {
      // uvwasi compiles `fd_readdir` out on Windows (`UVWASI_FD_READDIR_SUPPORTED`
      // is POSIX-only), so a host that cannot answer must not look like an empty
      // directory: `null` is the "cannot list" answer the module reports.
      if (api.fd_readdir(directory, buffer, 4096, cookie, used) !== 0) {
        api.fd_close(directory);
        return null;
      }
      const size = view().getUint32(used, true);
      if (size === 0) break;
      let at = 0;
      while (at + 24 <= size) {
        const next = view().getBigUint64(buffer + at, true);
        const nameLen = view().getUint32(buffer + at + 16, true);
        const name = decoder.decode(bytesAt(buffer + at + 24, nameLen));
        if (name !== '.' && name !== '..') names.push(name);
        at += 24 + nameLen;
        cookie = next;
      }
    }
    api.fd_close(directory);
    return names;
  }

  function stat(target) {
    const { fd, rel } = locate(target);
    const path = putString(rel);
    const out = alloc(64);
    if (api.path_filestat_get(fd, 0, path.ptr, path.len, out) !== 0) return null;
    const filetype = view().getUint8(out + 16);
    return {
      size: view().getBigUint64(out + 32, true),
      modified: view().getBigUint64(out + 48, true),
      isDir: filetype === FILETYPE_DIRECTORY,
      isFile: filetype === FILETYPE_REGULAR,
    };
  }

  return {
    ready,
    open,
    read,
    write,
    seek,
    close,
    remove,
    rename,
    mkdir,
    rmdir,
    list,
    stat,
    cwd() {
      return cwd;
    },
    chdir(target) {
      const info = stat(target);
      if (info === null || !info.isDir) return false;
      cwd = locate(target).absolute;
      return true;
    },
  };
}

export async function instantiateWasiOskel(bytes, options = {}) {
  const wasi = new WASI({
    version: 'preview1',
    args: options.args ?? [],
    env: options.env ?? {},
    preopens: options.preopens ?? {},
  });
  let instance = null;
  let iovec = 0;

  const write = (fd, data, ptr) => {
    if (ptr === undefined) {
      ptr = instance.exports.__oskel_alloc(data.length);
      new Uint8Array(instance.exports.memory.buffer, ptr, data.length).set(data);
    }
    if (!iovec) iovec = instance.exports.__oskel_alloc(16);
    const view = new DataView(instance.exports.memory.buffer);
    view.setUint32(iovec, ptr, true);
    view.setUint32(iovec + 4, data.length, true);
    const written = iovec + 8;
    const errno = wasi.wasiImport.fd_write(fd, iovec, 1, written);
    if (errno !== 0) throw new Error(`WASI fd_write failed with errno ${errno}`);
  };

  const clock = (clockId) => {
    const out = instance.exports.__oskel_alloc(8);
    const errno = wasi.wasiImport.clock_time_get(clockId, 1n, out);
    if (errno !== 0) throw new Error(`WASI clock_time_get failed with errno ${errno}`);
    return readU64(new DataView(instance.exports.memory.buffer), out);
  };

  // `input()` reads one line from WASI's stdin, one byte at a time, so a
  // pipe that stays open does not block until end of input. `null` means EOF.
  const readLine = options.readLine ?? ((prompt) => {
    if (prompt) write(1, encoder.encode(prompt));
    const buffer = instance.exports.__oskel_alloc(1);
    const iovec = instance.exports.__oskel_alloc(16);
    const nread = instance.exports.__oskel_alloc(4);
    const bytes = [];
    let sawAny = false;
    for (;;) {
      let view = new DataView(instance.exports.memory.buffer);
      view.setUint32(iovec, buffer, true);
      view.setUint32(iovec + 4, 1, true);
      const errno = wasi.wasiImport.fd_read(0, iovec, 1, nread);
      if (errno !== 0) throw new Error(`WASI fd_read failed with errno ${errno}`);
      view = new DataView(instance.exports.memory.buffer);
      const count = view.getUint32(nread, true);
      if (count === 0) {
        if (!sawAny) return null;
        break;
      }
      sawAny = true;
      const value = new Uint8Array(instance.exports.memory.buffer, buffer, 1)[0];
      if (value === 10) break;
      bytes.push(value);
    }
    let line = decoder.decode(Uint8Array.from(bytes));
    if (line.endsWith('\r')) line = line.slice(0, -1);
    return line;
  });

  const host = createOskelImports({
    write,
    args: options.args ?? [],
    readLine,
    fs: createWasiFs(wasi, () => instance),
    exit(code) {
      throw new ExitSignal(code);
    },
    time() {
      return clock(0) / 1_000_000_000n;
    },
    clock() {
      return Number(clock(1)) / 1e9;
    },
    // WASI has no physical-memory query; the VM reports 0 when the platform
    // cannot see the machine, so the adapter does the same.
    memSize() {
      return 0n;
    },
    // `random_get` is WASI's CSPRNG: it fills linear memory directly, so the
    // adapter hands the module's own pointer straight through and answers
    // whether the call succeeded.
    randomBytes(target) {
      return wasi.wasiImport.random_get(target.byteOffset >>> 0, target.length >>> 0) === 0;
    },
  });

  const { instance: wasmInstance } = await WebAssembly.instantiate(bytes, {
    oskel: host.imports.oskel,
    wasi_snapshot_preview1: wasi.wasiImport,
  });
  instance = wasmInstance;
  host.setInstance(instance);
  return { instance, wasi };
}

export async function runWasiOskel(bytes, options = {}) {
  const { instance, wasi } = await instantiateWasiOskel(bytes, options);
  try {
    return wasi.start(instance);
  } catch (error) {
    if (error instanceof ExitSignal) return error.code;
    if (error instanceof RuntimeErrorSignal) return 70;
    throw error;
  }
}
