// Drives the WebAssembly REPL module (`oskel_repl.js`, built by
// `emcmake cmake -DOSKEL_WEB_REPL=ON`) with the same transcript as the
// terminal engine and compares the two outputs.
//
// The module is the engine itself, so the two must agree line for line; a
// divergence here is the page showing something `oskel` would not. The
// terminal prints a prompt before every line, which the page owns instead, so
// the reference output has its prompts removed before the comparison.
//
// Usage: node tests/run_web_repl.cjs <module-dir> <oskel-exe> [transcript]
// Run it from the repository root: `:load` in the transcript is relative.

'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');

function fail(message) {
  process.stderr.write(`run_web_repl: ${message}\n`);
  process.exitCode = 1;
}

function linesOf(text) {
  return text
    .split('\n')
    .map((line) => line.replace(/\s+$/, ''))
    .filter((line) => line !== '');
}

// The terminal prompt is the one thing the session does not print itself.
function stripPrompts(text) {
  return text.split('oskel> ').join('').split('...> ').join('');
}

async function runModule(moduleDir, transcript) {
  // A dynamic `import()` resolves a relative specifier against the script, not
  // the working directory, so `build-web` would be read as a package name.
  const dir = path.resolve(moduleDir);
  const factory = (await import(pathToFileURL(path.join(dir, 'oskel_repl.js')).href)).default;
  const out = [];
  const err = [];
  const module = await factory({
    noInitialRun: true,
    // The `.wasm`/`.data` sit beside the module; Node's loader resolves a
    // package file against the working directory unless it is told.
    locateFile: (file) => path.join(dir, file),
    print: (line) => out.push(line),
    printErr: (line) => err.push(line),
  });
  const start = module.cwrap('oskel_repl_start', null, []);
  const feed = module.cwrap('oskel_repl_feed', 'number', ['string']);
  const continuation = module.cwrap('oskel_repl_continuation', 'number', []);

  start();
  let opened = false;
  let exited = false;
  for (const line of transcript) {
    const status = feed(line);
    if (status === 1) {
      opened = true;
      if (continuation() !== 1) {
        fail(`the session reports an open entry but no continuation for '${line}'`);
        break;
      }
    } else if (continuation() !== 0) {
      fail(`'${line}' closed the entry but the session still expects more`);
      break;
    }
    if (status === 2) {
      exited = true;
      break;
    }
  }

  if (!opened) fail('no entry stayed open; the transcript no longer covers multi-line input');
  if (!exited) fail("the transcript's `:quit` did not end the session");
  return { out, err };
}

async function main() {
  const [moduleDir, oskel, transcriptPath] = process.argv.slice(2);
  if (!moduleDir || !oskel) {
    process.stderr.write('usage: run_web_repl.cjs <module-dir> <oskel-exe> [transcript]\n');
    process.exitCode = 64;
    return;
  }
  const transcriptFile = transcriptPath ?? 'tests/repl/session.input';
  const transcript = fs
    .readFileSync(transcriptFile, 'utf8')
    .split('\n')
    .filter((line, index, all) => !(index === all.length - 1 && line === ''));

  const native = spawnSync(oskel, [], {
    input: fs.readFileSync(transcriptFile),
    encoding: 'utf8',
  });
  if (native.error) {
    fail(`cannot run '${oskel}': ${native.error.message}`);
    return;
  }
  if (native.status !== 0) {
    fail(`'${oskel}' exited ${native.status} on the transcript`);
  }

  const reference = {
    out: linesOf(stripPrompts(native.stdout)),
    err: linesOf(native.stderr),
  };
  const web = await runModule(moduleDir, transcript);
  const actual = { out: linesOf(web.out.join('\n')), err: linesOf(web.err.join('\n')) };

  for (const stream of ['out', 'err']) {
    const want = reference[stream];
    const got = actual[stream];
    if (want.length !== got.length || want.some((line, index) => line !== got[index])) {
      fail(
        `${stream === 'out' ? 'stdout' : 'stderr'} differs\n` +
          `  oskel: ${JSON.stringify(want)}\n` +
          `  wasm:  ${JSON.stringify(got)}`,
      );
    }
  }
}

main().catch((error) => fail(error.stack ?? String(error)));
