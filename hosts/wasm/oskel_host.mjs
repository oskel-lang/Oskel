// Portable host for an Oskel WebAssembly module.
//
// The module imports the `oskel` namespace:
//
//   write(fd, ptr, len) -> i32   exit(code)   fail(ptr, len)
//   time() -> i64                clock() -> f64   memSize() -> i64
//   sleep(ms)                    waitReady(handle) -> i32
//   randomBytes(ptr, len) -> i32  1 when the buffer was filled from the CSPRNG
//   input(promptPtr, promptLen) -> i32
//   argc() -> i32                arg(index) -> i32
//   pcall(args, argc, closure, result, message, cap) -> i32
//   pow(f64, f64) -> f64         sin/cos/tan/log/exp(f64) -> f64
//   fsOpen/fsRead/fsWrite/fsSeek/fsClose/fsRemove/fsRename/fsMkdir/fsRmdir/
//   fsList/fsListName/fsStat/fsCwd/fsChdir  -- the `std.fs` surface
//
// `write` receives bytes, not a pointer, so a host never has to know the
// linear-memory layout. The Node CLI, the browser demo and the WASI adapter
// all build on this module. The `fs*` imports delegate to `options.fs`; a host
// without one (a browser) raises a runtime error when a program asks for a
// file, so the same module still instantiates.

const encoder = new TextEncoder();
const decoder = new TextDecoder();

export class ExitSignal extends Error {
  constructor(code) {
    super(`exit ${code}`);
    this.code = code >>> 0;
  }
}

export class RuntimeErrorSignal extends Error {
  constructor(message) {
    super(message);
    this.name = 'RuntimeErrorSignal';
  }
}

function defaultWrite(fd, bytes) {
  const text = decoder.decode(bytes);
  if (fd === 2) console.error(text);
  else console.log(text);
}

// A WASM module runs `_start` synchronously, so the timer cannot await a
// promise. Node blocks the thread in `Atomics.wait`; a browser main thread
// refuses that call, so it falls back to a clock loop. Either way the Oskel
// scheduler runs one step per wake-up instead of spinning on `clock()`.
function defaultSleep(ms) {
  if (!(ms > 0)) return;
  if (typeof SharedArrayBuffer === 'function' && typeof Atomics !== 'undefined' &&
      typeof Atomics.wait === 'function') {
    try {
      Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms);
      return;
    } catch (error) {
      // A browser main thread rejects `Atomics.wait`; use the loop below.
    }
  }
  const end = Date.now() + ms;
  while (Date.now() < end) {
    // Synchronous fallback for hosts that cannot block.
  }
}

// The platform CSPRNG: `crypto.getRandomValues` (browsers, Node >= 19,
// workers) is the portable one. `Math.random` is deliberately not a fallback --
// a program that asked for `randomBytes` asked for bytes an attacker cannot
// predict. A host with neither answers 0 and the module raises.
function defaultRandomBytes(target) {
  const webcrypto = globalThis.crypto;
  if (webcrypto && typeof webcrypto.getRandomValues === 'function') {
    // `getRandomValues` refuses more than 64 KiB at a time; the module caps a
    // call far below that, and this loop keeps the contract if the cap grows.
    for (let offset = 0; offset < target.length; offset += 65536) {
      webcrypto.getRandomValues(target.subarray(offset, Math.min(offset + 65536, target.length)));
    }
    return true;
  }
  try {
    // Node's own entry point, for a runtime whose `globalThis.crypto` is the
    // webcrypto module rather than the global.
    const nodeCrypto = globalThis.process?.getBuiltinModule?.('node:crypto') ??
      globalThis.process?.binding?.('crypto');
    if (nodeCrypto && typeof nodeCrypto.randomFillSync === 'function') {
      nodeCrypto.randomFillSync(target);
      return true;
    }
  } catch (error) {
    return false;
  }
  return false;
}

export function createOskelImports(options = {}) {
  const write = options.write ?? defaultWrite;
  const exit = options.exit ?? ((code) => { throw new ExitSignal(code); });
  const time = options.time ?? (() => BigInt(Math.floor(Date.now() / 1000)));
  const clock = options.clock ?? (() => performance.now() / 1000);
  const sleep = options.sleep ?? defaultSleep;
  const onSleep = options.onSleep;
  const memSize = options.memSize ?? (() => 0);
  // `randomBytes()` is the only import that must never be reproducible, so the
  // default is the platform CSPRNG and never `Math.random`. A host without one
  // answers 0, which the module turns into a runtime error instead of handing
  // a program predictable bytes.
  const fillRandom = options.randomBytes ?? defaultRandomBytes;
  const math = options.math ?? Math;
  const args = options.args ?? [];
  const readLine = options.readLine ?? ((prompt) => {
    if (typeof globalThis.prompt === 'function') return globalThis.prompt(prompt);
    return null;
  });
  const onRuntimeError = options.onRuntimeError ??
    ((message) => write(2, encoder.encode(`runtime error: ${message}\n`)));

  let instance = null;
  let pcallDepth = 0;

  // The host allocates the string block through the module's scratch allocator,
  // so the runtime can use the returned pointer as a `str` payload directly.
  function storeBytes(bytes) {
    const ptr = instance.exports.__oskel_alloc(8 + bytes.length) >>> 0;
    const view = new DataView(instance.exports.memory.buffer);
    view.setBigUint64(ptr, BigInt(bytes.length), true);
    new Uint8Array(instance.exports.memory.buffer, ptr + 8, bytes.length).set(bytes);
    return ptr;
  }

  function storeString(text) {
    return storeBytes(encoder.encode(String(text)));
  }

  const fsHost = options.fs ?? null;
  let lastList = [];

  function needFs() {
    if (fsHost === null) {
      throw new RuntimeErrorSignal('the host does not provide a file system');
    }
    return fsHost;
  }

  function decodeRange(ptr, len) {
    return decoder.decode(new Uint8Array(instance.exports.memory.buffer, ptr >>> 0, len >>> 0));
  }

  const imports = {
    oskel: {
      write(fd, ptr, len) {
        const bytes = new Uint8Array(instance.exports.memory.buffer, ptr >>> 0, len >>> 0);
        write(fd >>> 0, bytes, ptr >>> 0, len >>> 0);
        return len >>> 0;
      },
      exit(code) {
        exit(code >>> 0);
      },
      time() {
        return BigInt(time());
      },
      clock() {
        return Number(clock());
      },
      sleep(ms) {
        const value = Number(ms);
        if (onSleep) onSleep(value);
        sleep(value);
      },
      // One handle at a time, answered by the host's file system: 1 when it is
      // ready (a regular file always is), 0 when it is not, -1 when the host
      // has no file system or does not know the handle. The module turns -1
      // into the VM's "wait() needs a file system".
      waitReady(handle) {
        if (fsHost === null || typeof fsHost.ready !== 'function') return -1;
        const answer = fsHost.ready(Number(handle));
        if (answer === null || answer === undefined) return -1;
        return answer ? 1 : 0;
      },
      fsOpen(ptr, len, mode) {
        const handle = needFs().open(decodeRange(ptr, len), mode >>> 0);
        return handle === null || handle === undefined ? -1 : handle;
      },
      fsRead(handle, count) {
        const bytes = needFs().read(handle >>> 0, Number(count));
        return storeBytes(bytes === null || bytes === undefined ? new Uint8Array(0) : bytes);
      },
      fsWrite(handle, ptr, len) {
        const bytes = new Uint8Array(instance.exports.memory.buffer, ptr >>> 0, len >>> 0);
        const written = needFs().write(handle >>> 0, bytes);
        return written === null || written === undefined ? -1 : written;
      },
      fsSeek(handle, offset, origin) {
        const position = needFs().seek(handle >>> 0, offset, origin >>> 0);
        return position === null || position === undefined ? -1n : BigInt(position);
      },
      fsClose(handle) {
        return needFs().close(handle >>> 0) ? 0 : -1;
      },
      fsRemove(ptr, len) {
        return needFs().remove(decodeRange(ptr, len)) ? 0 : -1;
      },
      fsRename(fromPtr, fromLen, toPtr, toLen) {
        return needFs().rename(decodeRange(fromPtr, fromLen), decodeRange(toPtr, toLen)) ? 0 : -1;
      },
      fsMkdir(ptr, len) {
        return needFs().mkdir(decodeRange(ptr, len)) ? 0 : -1;
      },
      fsRmdir(ptr, len) {
        return needFs().rmdir(decodeRange(ptr, len)) ? 0 : -1;
      },
      fsList(ptr, len) {
        const names = needFs().list(decodeRange(ptr, len));
        if (names === null || names === undefined) return -1;
        lastList = names;
        return names.length;
      },
      fsListName(index) {
        const name = lastList[index >>> 0];
        return name === undefined ? storeString('') : storeString(name);
      },
      fsStat(ptr, len, out) {
        const info = needFs().stat(decodeRange(ptr, len));
        if (info === null || info === undefined) return -1;
        const address = out >>> 0;
        const view = new DataView(instance.exports.memory.buffer);
        view.setBigInt64(address, BigInt(info.size), true);
        view.setBigInt64(address + 8, BigInt(info.modified), true);
        view.setBigInt64(address + 16, info.isFile ? 1n : 0n, true);
        view.setBigInt64(address + 24, info.isDir ? 1n : 0n, true);
        return 0;
      },
      fsCwd() {
        const cwd = needFs().cwd();
        return cwd === null || cwd === undefined ? 0 : storeString(cwd);
      },
      fsChdir(ptr, len) {
        return needFs().chdir(decodeRange(ptr, len)) ? 0 : -1;
      },
      memSize() {
        return BigInt(memSize());
      },
      randomBytes(ptr, len) {
        const count = len >>> 0;
        if (count === 0) return 1;
        const view = new Uint8Array(instance.exports.memory.buffer, ptr >>> 0, count);
        return fillRandom(view) ? 1 : 0;
      },
      input(promptPtr, promptLen) {
        const prompt = promptLen
          ? decoder.decode(new Uint8Array(instance.exports.memory.buffer,
                                          promptPtr >>> 0, promptLen >>> 0))
          : '';
        const line = readLine(prompt);
        return line === null || line === undefined ? 0 : storeString(line);
      },
      argc() {
        return args.length;
      },
      arg(index) {
        const value = args[index >>> 0];
        return value === undefined ? 0 : storeString(value);
      },
      fail(ptr, len) {
        const bytes = new Uint8Array(instance.exports.memory.buffer, ptr >>> 0, len >>> 0);
        const message = decoder.decode(bytes);
        if (pcallDepth === 0) onRuntimeError(message);
        throw new RuntimeErrorSignal(message);
      },
      pcall(argsPtr, argc, closurePtr, resultPtr, messagePtr, messageCap) {
        pcallDepth += 1;
        try {
          const result = instance.exports.__oskel_invoke(argsPtr, argc, closurePtr);
          const view = new DataView(instance.exports.memory.buffer);
          view.setBigUint64(resultPtr, BigInt.asUintN(64, result[0]), true);
          view.setBigUint64(resultPtr + 8, BigInt.asUintN(64, result[1]), true);
          return 0;
        } catch (error) {
          if (!(error instanceof RuntimeErrorSignal)) throw error;
          const bytes = encoder.encode(error.message);
          const capacity = Math.max(0, (messageCap >>> 0) - 8);
          const length = Math.min(bytes.length, capacity);
          const view = new DataView(instance.exports.memory.buffer);
          view.setBigUint64(messagePtr, BigInt(length), true);
          new Uint8Array(instance.exports.memory.buffer, messagePtr + 8, length)
            .set(bytes.subarray(0, length));
          return 1;
        } finally {
          pcallDepth -= 1;
        }
      },
      pow(base, exponent) {
        return math.pow(base, exponent);
      },
      sin(value) {
        return math.sin(value);
      },
      cos(value) {
        return math.cos(value);
      },
      tan(value) {
        return math.tan(value);
      },
      log(value) {
        return math.log(value);
      },
      exp(value) {
        return math.exp(value);
      },
    },
  };

  return {
    imports,
    setInstance(value) {
      instance = value;
    },
  };
}

export async function instantiateOskel(bytes, options = {}) {
  const host = createOskelImports(options);
  const { instance } = await WebAssembly.instantiate(bytes, host.imports);
  host.setInstance(instance);
  return instance;
}

export async function runOskel(bytes, options = {}) {
  const instance = await instantiateOskel(bytes, options);
  try {
    instance.exports._start();
    return 0;
  } catch (error) {
    if (error instanceof ExitSignal) return error.code;
    if (error instanceof RuntimeErrorSignal) return 70;
    throw error;
  }
}
