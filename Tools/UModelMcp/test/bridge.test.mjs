import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {
  encodeForm,
  decodeForm,
  discoveryPath,
  readDiscovery,
  isPidAlive,
  resolveExePath,
  LogRing,
  BridgeClient,
} from '../bridge.mjs';

test('encodeForm encodes flat params and omits nullish', () => {
  const encoded = encodeForm({ op: 'click', x: 10, mods: 'ctrl,shift', empty: undefined, none: null, flag: true, off: false });
  assert.equal(encoded, 'op=click&x=10&mods=ctrl%2Cshift&flag=1&off=0');
  const decoded = decodeForm(encoded);
  assert.deepEqual(decoded, { op: 'click', x: '10', mods: 'ctrl,shift', flag: '1', off: '0' });
  assert.equal(decodeForm('a=hello+world&file=C%3A%2Ftmp%2F%C3%A9').file, 'C:/tmp/é');
  assert.equal(decodeForm('a=1&a=2').a, '2');
  assert.deepEqual(decodeForm(encodeForm({ text: 'hello world' })), { text: 'hello world' });
});

test('discoveryPath/readDiscovery validate file next to exe', (t) => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-bridge-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  const exe = path.join(dir, 'umodel_64.exe');
  fs.writeFileSync(exe, '');
  assert.equal(discoveryPath(exe), path.join(dir, 'umodel-automation.json'));
  assert.equal(readDiscovery(exe), null);
  const discoveryFile = discoveryPath(exe);
  fs.writeFileSync(discoveryFile, '{not json');
  assert.equal(readDiscovery(exe), null);
  fs.writeFileSync(discoveryFile, JSON.stringify({ pid: 10, port: 0, token: 'abc' }));
  assert.equal(readDiscovery(exe), null);
  fs.writeFileSync(discoveryFile, JSON.stringify({ pid: 10, port: 5000, token: '' }));
  assert.equal(readDiscovery(exe), null);
  const valid = { pid: 10, port: 5000, token: 'abc', exe, args: ['-x'], started: 123 };
  fs.writeFileSync(discoveryFile, JSON.stringify(valid));
  assert.deepEqual(readDiscovery(exe), valid);
});

test('resolveExePath prefers explicit, env, root, dist', (t) => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-root-'));
  t.after(() => fs.rmSync(root, { recursive: true, force: true }));
  fs.mkdirSync(path.join(root, 'dist'));
  const rootExe = path.join(root, 'umodel_64.exe');
  const distExe = path.join(root, 'dist', 'umodel_64.exe');
  // none exist yet
  assert.throws(() => resolveExePath(null, {}, root), /UMODEL_EXE not found/);
  fs.writeFileSync(distExe, '');
  assert.equal(resolveExePath(null, {}, root), distExe);
  fs.writeFileSync(rootExe, '');
  assert.equal(resolveExePath(null, {}, root), rootExe);
  const envExe = path.join(root, 'env.exe');
  fs.writeFileSync(envExe, '');
  assert.equal(resolveExePath(null, { UMODEL_EXE: envExe }, root), envExe);
  const explicit = path.join(root, 'explicit.exe');
  fs.writeFileSync(explicit, '');
  assert.equal(resolveExePath(explicit, { UMODEL_EXE: envExe }, root), explicit);
});

test('isPidAlive detects current and bogus pid', () => {
  assert.equal(isPidAlive(process.pid), true);
  assert.equal(isPidAlive(999999), false);
});

test('LogRing splits chunks, bounds lines and bytes, clears', () => {
  const ring = new LogRing(3, 1024);
  ring.append('one\ntw');
  ring.append('o\nthree\n');
  assert.equal(ring.text(), 'one\ntwo\nthree');
  assert.deepEqual(ring.tail(2), ['two', 'three']);
  ring.append('four');
  assert.deepEqual(ring.tail(10), ['two', 'three', 'four']);
  ring.append('x'.repeat(2000));
  const all = ring.tail(10);
  assert.ok(all.length <= 3);
  assert.ok(all.join('\n').length <= 1024);
  ring.clear();
  assert.equal(ring.text(), '');
  assert.deepEqual(ring.tail(5), []);
  const defaults = new LogRing();
  for (let i = 0; i < 2100; i++) defaults.append('line ' + i + '\n');
  assert.equal(defaults.tail(5).length, 5);
  assert.equal(defaults.tail(5).at(-1), 'line 2099');
});

test('BridgeClient sends token/form and returns result or throws', async () => {
  const calls = [];
  let mode = 'ok';
  const server = http.createServer((req, res) => {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', (chunk) => { body += chunk; });
    req.on('end', () => {
      calls.push({ method: req.method, url: req.url, token: req.headers['x-umodel-token'], body: decodeForm(body) });
      if (mode === 'bad-status') {
        res.writeHead(500, { 'content-type': 'application/json' });
        res.end(JSON.stringify({ ok: false, error: 'boom' }));
        return;
      }
      if (mode === 'fail') {
        res.writeHead(200, { 'content-type': 'application/json' });
        res.end(JSON.stringify({ ok: false, error: 'bad things' }));
        return;
      }
      if (mode === 'shot') {
        res.writeHead(200, { 'content-type': 'application/json' });
        res.end(JSON.stringify({ ok: true, result: { width: 1, height: 1, pixels_base64: Buffer.from([1, 2, 3, 4]).toString('base64') } }));
        return;
      }
      res.writeHead(200, { 'content-type': 'application/json' });
      res.end(JSON.stringify({ ok: true, result: { value: 42 } }));
    });
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;
  try {
    const client = new BridgeClient({ port, token: 'secret' });
    assert.deepEqual(await client.rpc('click', { x: 1, y: 2 }), { value: 42 });
    assert.equal(calls[0].method, 'POST');
    assert.equal(calls[0].url, '/rpc');
    assert.equal(calls[0].token, 'secret');
    assert.deepEqual(calls[0].body, { op: 'click', x: '1', y: '2' });
    mode = 'fail';
    await assert.rejects(() => client.rpc('state', {}), /bad things/);
    mode = 'bad-status';
    await assert.rejects(() => client.rpc('state', {}), /500/);
    mode = 'shot';
    const shot = await client.screenshot();
    assert.equal(shot.width, 1);
    assert.equal(shot.height, 1);
    assert.deepEqual([...shot.rgba], [1, 2, 3, 4]);
  } finally {
    server.close();
  }
});
