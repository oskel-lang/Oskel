// Node file system for the portable WebAssembly host.
//
// `hosts/wasm/oskel_host.mjs` keeps the module's `oskel.fs*` imports free of
// `node:fs`, so the browser demo can instantiate the same module (a browser
// has no file system; the imports raise). This module is the Node half: it
// maps the host surface onto `node:fs` and tracks the file position itself,
// because Node exposes positional reads and writes rather than `lseek`.

import fs from 'node:fs';
import path from 'node:path';

const CHUNK = 64 * 1024;

function readSome(fd, position, want) {
  const buffer = Buffer.allocUnsafe(Math.max(1, want));
  const count = fs.readSync(fd, buffer, 0, want, position);
  return buffer.subarray(0, count);
}

export function createNodeFs(options = {}) {
  const fsp = options.fs ?? fs;
  const handles = new Map();
  let next = 3;

  const entry = (handle) => {
    const value = handles.get(handle);
    if (value === undefined) throw new Error('closed file handle');
    return value;
  };

  return {
    // A regular file is always ready, and a handle this host never handed out
    // is not one: the answer `$wait` reports as "needs a file system".
    ready(handle) {
      return handles.has(Number(handle));
    },
    open(target, mode) {
      const flag = mode === 1 ? 'w' : mode === 2 ? 'a' : 'r';
      try {
        const fd = fsp.openSync(target, flag);
        const handle = next++;
        handles.set(handle, { fd, position: 0, append: mode === 2 });
        return handle;
      } catch {
        return null;
      }
    },

    read(handle, count) {
      const file = entry(handle);
      if (count === 0) return new Uint8Array(0);
      const parts = [];
      let total = 0;
      for (;;) {
        const want = count < 0 ? CHUNK : Math.min(CHUNK, count - total);
        if (want <= 0) break;
        let chunk;
        try {
          chunk = readSome(file.fd, file.position, want);
        } catch {
          break;
        }
        if (chunk.length === 0) break;
        file.position += chunk.length;
        parts.push(chunk);
        total += chunk.length;
        if (count > 0 && total >= count) break;
      }
      return Buffer.concat(parts);
    },

    write(handle, bytes) {
      const file = entry(handle);
      const buffer = Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength);
      let written = 0;
      try {
        if (file.append) {
          written = fsp.writeSync(file.fd, buffer, 0, buffer.length, null);
          file.position += written;
        } else {
          while (written < buffer.length) {
            const n = fsp.writeSync(file.fd, buffer, written, buffer.length - written,
                                   file.position);
            if (n <= 0) break;
            written += n;
            file.position += n;
          }
        }
      } catch {
        return written > 0 ? written : null;
      }
      return written;
    },

    seek(handle, offset, origin) {
      const file = entry(handle);
      let base;
      if (origin === 0) base = 0;
      else if (origin === 1) base = file.position;
      else {
        try {
          base = fsp.fstatSync(file.fd).size;
        } catch {
          return null;
        }
      }
      const position = base + Number(offset);
      if (position < 0) return null;
      file.position = position;
      return position;
    },

    close(handle) {
      const file = handles.get(handle);
      if (file === undefined) return false;
      handles.delete(handle);
      try {
        fsp.closeSync(file.fd);
        return true;
      } catch {
        return false;
      }
    },

    remove(target) {
      try {
        fsp.unlinkSync(target);
        return true;
      } catch {
        return false;
      }
    },

    rename(from, to) {
      try {
        fsp.renameSync(from, to);
        return true;
      } catch {
        return false;
      }
    },

    mkdir(target) {
      try {
        fsp.mkdirSync(target);
        return true;
      } catch {
        return false;
      }
    },

    rmdir(target) {
      try {
        fsp.rmdirSync(target);
        return true;
      } catch {
        return false;
      }
    },

    list(target) {
      try {
        return fsp.readdirSync(target);
      } catch {
        return null;
      }
    },

    stat(target) {
      try {
        const info = fsp.statSync(target);
        return {
          size: info.size,
          modified: Math.floor(info.mtimeMs / 1000),
          isFile: info.isFile(),
          isDir: info.isDirectory(),
        };
      } catch {
        return null;
      }
    },

    cwd() {
      return process.cwd();
    },

    chdir(target) {
      try {
        process.chdir(path.resolve(target));
        return true;
      } catch {
        return false;
      }
    },
  };
}
