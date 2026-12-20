import { spawn } from 'node:child_process';
import { createReadStream } from 'node:fs';
import { mkdtemp, rm } from 'node:fs/promises';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [, , entry, browser] = process.argv;
const files = new Map([
  ['/diagram_tests.mjs', [entry, 'text/javascript']],
  ['/diagram_tests.data', [entry.replace(/\.mjs$/, '.data'), 'application/octet-stream']],
  ['/diagram_tests.wasm', [entry.replace(/\.mjs$/, '.wasm'), 'application/wasm']],
]);

// The Web text measurer and bitmap renderer both require a real Canvas.
let completed;
const finished = new Promise(resolve => { completed = resolve; });
const server = createServer((request, response) => {
  if (request.url === '/') {
    response.writeHead(200, { 'Content-Type': 'text/html' });
    response.end(`<!doctype html><meta charset="utf-8"><pre id="log"></pre><img src="/wait" hidden>
      <script type="module">
        import createTests from '/diagram_tests.mjs';
        const log = document.querySelector('#log');
        const print = line => log.textContent += line + '\\n';
        try {
          const app = await createTests({ noInitialRun: true, print, printErr: print, huxeruiStorageKey: 'diagram_tests' });
          let status = app._main();
          const deadline = performance.now() + 15000;
          while (!status) {
            const result = app._pollEncoding();
            if (result >= 0) {
              status = result;
              break;
            }
            if (performance.now() > deadline) throw new Error('Encoding timed out');
            await new Promise(resolve => setTimeout(resolve, 0));
          }
          log.dataset.exit = status;
        } catch (error) { print(error.stack || error); }
        finally { await fetch('/done', { method: 'POST' }); }
      </script>`);
    return;
  }
  if (request.url === '/wait') {
    finished.then(() => response.writeHead(204).end());
    return;
  }
  if (request.url === '/done') {
    completed();
    response.writeHead(204).end();
    return;
  }
  const file = files.get(request.url);
  if (!file) {
    response.writeHead(404).end();
    return;
  }
  response.writeHead(200, { 'Content-Type': file[1] });
  createReadStream(file[0]).on('error', () => response.destroy()).pipe(response);
});

const profile = await mkdtemp(join(tmpdir(), 'diagram-tests-'));
try {
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const child = spawn(browser, [
    '--headless', '--no-first-run', '--user-data-dir=' + profile,
    '--dump-dom', 'http://127.0.0.1:' + server.address().port,
  ], { windowsHide: true, timeout: 45000 });
  let html = '', errors = '';
  child.stdout.on('data', data => html += data);
  child.stderr.on('data', data => errors += data);
  const code = await new Promise((resolve, reject) => {
    child.once('error', reject);
    child.once('close', resolve);
  });
  const log = html.match(/<pre id="log"[^>]*>([\s\S]*?)<\/pre>/);
  console.log(log?.[1] || errors || html);
  if (code !== 0 || !log?.[0].includes('data-exit="0"')) process.exitCode = 1;
} finally {
  server.close();
  await rm(profile, { recursive: true, force: true, maxRetries: 5 });
}
