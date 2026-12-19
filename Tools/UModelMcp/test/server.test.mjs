import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { McpSession } from './mcp-client.mjs';
import { decodeForm, discoveryPath } from '../bridge.mjs';

const PNG_SIG = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

function toolText(result) {
  return result.content.filter((item) => item.type === 'text').map((item) => item.text).join('\n');
}

async function startFakeApp() {
  const calls = [];
  let lastLogClear = false;
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-mcp-server-'));
  const exe = path.join(dir, 'umodel_64.exe');
  fs.writeFileSync(exe, '');
  const token = 'test-token-123';
  const discoveryFile = discoveryPath(exe);
  const server = http.createServer((req, res) => {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', (chunk) => { body += chunk; });
    req.on('end', () => {
      const params = decodeForm(body);
      calls.push({ op: params.op, params, token: req.headers['x-umodel-token'] });
      if (params.op === 'quit') {
        res.writeHead(200, { 'content-type': 'application/json' });
        res.end(JSON.stringify({ ok: true, result: { exiting: true } }));
        setImmediate(() => {
          try { fs.unlinkSync(discoveryFile); } catch {}
          server.close();
        });
        return;
      }
      res.writeHead(200, { 'content-type': 'application/json' });
      if (params.op === 'state') {
        res.end(JSON.stringify({ ok: true, result: { app: { mode: 'startup', pid: 1234 }, viewer: null } }));
      } else if (params.op === 'logs') {
        if (params.clear === '1') lastLogClear = true;
        res.end(JSON.stringify({ ok: true, result: { lines: ['fake log line 1', 'fake log line 2'], next_id: 2, cleared: params.clear === '1' } }));
      } else if (params.op === 'screenshot') {
        const rgba = Buffer.from([
          1, 2, 3, 4, 5, 6, 7, 8,
          9, 10, 11, 12, 13, 14, 15, 16,
        ]);
        res.end(JSON.stringify({ ok: true, result: { width: 2, height: 2, format: 'rgba', pixels_base64: rgba.toString('base64') } }));
      } else {
        res.end(JSON.stringify({ ok: false, error: 'unexpected op ' + params.op }));
      }
    });
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;
  const discovery = {
    pid: process.pid,
    port,
    token,
    exe,
    args: [],
    started: Date.now(),
  };
  fs.writeFileSync(discoveryFile, JSON.stringify(discovery));
  return { dir, exe, token, discoveryFile, server, calls, getLastLogClear: () => lastLogClear };
}

test('MCP server exits promptly when stdin closes', async () => {
  const session = new McpSession({ cwd: os.tmpdir() });
  await session.start();
  const child = session.child;
  try {
    child.stdin.end();
    const result = await Promise.race([
      session.exitInfo,
      new Promise((resolve) => setTimeout(() => resolve('timeout'), 1500)),
    ]);
    assert.notEqual(result, 'timeout', 'server should exit when stdin closes');
    assert.equal(result.code, 0);
  } finally {
    if (child.exitCode === null && child.signalCode === null) {
      try { child.kill(); } catch {}
    }
  }
});

test('MCP server core tools, discovery launch reuse, errors and stdout hygiene', async () => {
  const fake = await startFakeApp();
  const tempOut = path.join(fake.dir, 'screenshots', 'shot.png');
  const session = new McpSession({ env: { UMODEL_EXE: fake.exe }, cwd: fake.dir });
  try {
    await session.start();
    const tools = await session.request('tools/list', {});
    const names = tools.tools.map((t) => t.name);
    for (const baseName of ['app_launch', 'app_quit', 'clear_logs', 'get_logs', 'get_state', 'screenshot', 'wait_for']) {
      assert.ok(names.includes(baseName), 'tools/list includes ' + baseName);
    }

    const state = await session.callTool('get_state', {});
    assert.equal(state.isError, undefined);
    assert.match(toolText(state), /"mode":"startup"/);

    const launch = await session.callTool('app_launch', {});
    assert.match(toolText(launch), /"reused":true/);
    const warned = await session.callTool('app_launch', { args: ['-foo'] });
    assert.match(toolText(warned), /"warnings":\[".+\]/);

    const logs = await session.callTool('get_logs', { tail: 10 });
    assert.match(toolText(logs), /fake log line 1/);
    assert.match(toolText(logs), /fake log line 2/);
    const cleared = await session.callTool('clear_logs', {});
    assert.match(toolText(cleared), /"ok":true/);
    assert.equal(fake.getLastLogClear(), true);

    const shot = await session.callTool('screenshot', {});
    assert.equal(shot.isError, undefined);
    const image = shot.content.find((item) => item.type === 'image');
    assert.ok(image, 'screenshot returns image content');
    assert.equal(image.mimeType, 'image/png');
    const png = Buffer.from(image.data, 'base64');
    assert.ok(png.subarray(0, 8).equals(PNG_SIG));
    assert.equal(png.readUInt32BE(16), 2);
    assert.equal(png.readUInt32BE(20), 2);

    const saved = await session.callTool('screenshot', { save_path: tempOut });
    assert.equal(saved.isError, undefined);
    assert.ok(fs.existsSync(tempOut));
    assert.ok(fs.readFileSync(tempOut).subarray(0, 8).equals(PNG_SIG));

    const waitOk = await session.callTool('wait_for', { mode: 'startup', timeout_ms: 1000 });
    assert.equal(waitOk.isError, undefined);
    assert.match(toolText(waitOk), /"mode":"startup"/);
    const waitTimeout = await session.callTool('wait_for', { mode: 'viewer', timeout_ms: 200 });
    assert.equal(waitTimeout.isError, true);
    assert.match(toolText(waitTimeout), /timeout|timed out/i);

    const unknown = await session.callTool('nope', {});
    assert.equal(unknown.isError, true);

    session.sendRaw('{not json');
    const parseError = await session.waitForMessage((m) => m && m.error && m.error.code === -32700);
    assert.equal(parseError.error.code, -32700);
    const ping = await session.request('ping', {});
    assert.deepEqual(ping, {});

    const badMethod = await session.request('does/not/exist', {}).catch((e) => e);
    assert.ok(badMethod.rpcError && badMethod.rpcError.code === -32601);

    const quit = await session.callTool('app_quit', {});
    assert.match(toolText(quit), /"ok":true/);
    assert.ok(fake.calls.some((c) => c.op === 'quit'));
    assert.ok(fake.calls.every((c) => c.token === fake.token));
    for (const line of session.stdoutLines) {
      if (line.trim()) assert.doesNotThrow(() => JSON.parse(line), 'stdout line is JSON: ' + line);
    }
  } finally {
    await session.close();
    try { fake.server.close(); } catch {}
    fs.rmSync(fake.dir, { recursive: true, force: true });
  }
});
