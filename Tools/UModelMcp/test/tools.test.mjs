import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { McpSession } from './mcp-client.mjs';
import { decodeForm, discoveryPath } from '../bridge.mjs';

function toolText(result) {
  return result.content.filter((item) => item.type === 'text').map((item) => item.text).join('\n');
}

async function startEchoApp() {
  const calls = [];
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-mcp-tools-'));
  const exe = path.join(dir, 'umodel_64.exe');
  fs.writeFileSync(exe, '');
  const token = 'tools-token';
  const discoveryFile = discoveryPath(exe);
  const server = http.createServer((req, res) => {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', (chunk) => { body += chunk; });
    req.on('end', () => {
      const params = decodeForm(body);
      calls.push(params);
      res.writeHead(200, { 'content-type': 'application/json' });
      res.end(JSON.stringify({ ok: true, result: { op: params.op, params } }));
    });
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  fs.writeFileSync(discoveryFile, JSON.stringify({ pid: process.pid, port: server.address().port, token, exe, args: [], started: Date.now() }));
  return { dir, exe, calls, server };
}

async function echoResult(session, name, args) {
  const before = callsLength(session);
  const result = await session.callTool(name, args);
  return { result, text: result.isError ? toolText(result) : toolText(result) };
}

let currentFake = null;
function callsLength() { return currentFake.calls.length; }

test('MCP tools list exposes input and semantic tool families', async () => {
  const fake = await startEchoApp();
  currentFake = fake;
  const session = new McpSession({ env: { UMODEL_EXE: fake.exe }, cwd: fake.dir });
  try {
    await session.start();
    const tools = await session.request('tools/list', {});
    const names = tools.tools.map((t) => t.name).sort();
    assert.deepEqual(names, [
      'app_key', 'app_launch', 'app_quit', 'clear_logs', 'click', 'drag', 'get_logs', 'get_state',
      'key', 'mouse_move', 'package_browser', 'screenshot', 'scroll', 'settings', 'startup',
      'type_text', 'viewer', 'wait_for',
    ]);

    // generic input forwarding
    let r = await session.callTool('click', { x: 10, y: 20, button: 'right', clicks: 2, mods: ['ctrl', 'shift'] });
    assert.equal(r.isError, undefined);
    let echoed = JSON.parse(toolText(r));
    assert.deepEqual(echoed.params, {
      op: 'click', x: '10', y: '20', button: 'right', clicks: '2', mods: 'ctrl,shift',
    });

    r = await session.callTool('mouse_move', { x: 11, y: 22 });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'mouse_move', x: '11', y: '22' });

    r = await session.callTool('drag', { x1: 1, y1: 2, x2: 3, y2: 4, button: 'middle', steps: 5, mods: ['alt'] });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'drag', x1: '1', y1: '2', x2: '3', y2: '4', button: 'middle', steps: '5', mods: 'alt',
    });

    r = await session.callTool('scroll', { x: 5, y: 6, dy: -2 });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'scroll', x: '5', y: '6', dy: '-2', dx: '0' });

    r = await session.callTool('type_text', { text: 'hello world' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'type_text', text: 'hello world' });

    r = await session.callTool('key', { combo: 'ctrl+a' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'key', combo: 'ctrl+a' });

    r = await session.callTool('app_key', { combo: 'f' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'app_key', combo: 'f' });

    // semantic families forwarding
    r = await session.callTool('startup', { action: 'set', path: 'C:/Game', game_tag: 'sp', override: true, skeletal: true, animation: false });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'startup', action: 'set', path: 'C:/Game', game_tag: 'sp', override: '1', skeletal: '1', animation: '0',
    });

    r = await session.callTool('startup', { action: 'set', game_override: 12345, platform: 2, compression: 4 });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'startup', action: 'set', game_override: '12345', platform: '2', compression: '4',
    });

    r = await session.callTool('startup', { action: 'confirm' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'startup', action: 'confirm' });

    r = await session.callTool('startup', { action: 'select_saved', path: 'C:/Saved/Game' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'startup', action: 'select_saved', path: 'C:/Saved/Game' });

    r = await session.callTool('startup', { action: 'select_saved', index: 1 });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'startup', action: 'select_saved', index: '1' });

    r = await session.callTool('package_browser', { action: 'open_browser', append: true });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'open_package_browser', append: '1' });

    r = await session.callTool('package_browser', { action: 'set_filter', text: 'foo bar' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'package_browser', action: 'set_filter', text: 'foo bar' });

    r = await session.callTool('package_browser', { action: 'set_sort', column: 5, ascending: false });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'package_browser', action: 'set_sort', column: '5', ascending: '0',
    });

    r = await session.callTool('viewer', { action: 'camera_set', yaw: 90, pitch: 15, distance: 300 });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'viewer', action: 'camera_set', yaw: '90', pitch: '15', distance: '300',
    });

    r = await session.callTool('viewer', { action: 'anim_select', name: 'Idle' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'viewer', action: 'anim_select', name: 'Idle' });

    r = await session.callTool('viewer', { action: 'export', format: 'gltf', out_dir: 'C:/tmp/out' });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'viewer', action: 'export', format: 'gltf', out_dir: 'C:/tmp/out',
    });

    r = await session.callTool('viewer', { action: 'set_wireframe', value: true });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'viewer', action: 'set_wireframe', value: '1' });

    r = await session.callTool('settings', { action: 'open' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'open_settings' });

    r = await session.callTool('settings', { action: 'set', export_path: 'C:/out', skel_format: 'gltf', mesh_only: true });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'settings', action: 'set', export_path: 'C:/out', skel_format: 'gltf', mesh_only: '1',
    });

    r = await session.callTool('settings', { action: 'set', flat_export: false });
    assert.deepEqual(JSON.parse(toolText(r)).params, {
      op: 'settings', action: 'set', flat_export: '0',
    });

    r = await session.callTool('settings', { action: 'cancel' });
    assert.deepEqual(JSON.parse(toolText(r)).params, { op: 'settings', action: 'cancel' });

    // validation errors do not contact the RPC endpoint
    const before = fake.calls.length;
    for (const [name, args] of [
      ['click', { x: 1 }],
      ['click', { x: 1, y: 2, button: 'sideways' }],
      ['drag', { x1: 1, y1: 2, x2: 3 }],
      ['mouse_move', { x: '1', y: 2 }],
      ['type_text', {}],
      ['viewer', { action: 'nope' }],
      ['viewer', { action: 'camera_zoom' }],
      ['viewer', { action: 'camera_reset', bogus: true }],
      ['viewer', { action: 'anim_select' }],
      ['viewer', { action: 'export' }],
      ['package_browser', { action: 'unknown' }],
      ['package_browser', { action: 'set_filter' }],
      ['package_browser', { action: 'set_sort', column: 9, ascending: true }],
      ['package_browser', { action: 'open', extra: 1 }],
      ['startup', { action: 'confirm', path: 'x' }],
      ['startup', { action: 'set', bogus: true }],
      ['startup', { action: 'set', game_override: -1 }],
      ['startup', { action: 'set', game_override: '123' }],
      ['startup', { action: 'select_saved' }],
      ['startup', { action: 'select_saved', path: 'C:/Game', index: 0 }],
      ['startup', { action: 'select_saved', index: -1 }],
      ['startup', { action: 'set', index: 0 }],
      ['settings', { action: 'set', bogus: 1 }],
      ['settings', { action: 'confirm', bogus: 1 }],
      ['app_launch', { args: '-foo' }],
      ['app_launch', { force_new: 'yes' }],
      ['app_launch', { env: { A: 1 } }],
      ['get_logs', { tail: '10' }],
      ['wait_for', { mode: 5 }],
      ['wait_for', { viewer_object: 'yes' }],
      ['screenshot', { save_path: 5 }],
      ['get_state', { extra: 1 }],
      ['clear_logs', { extra: 1 }],
    ]) {
      const res = await session.callTool(name, args);
      assert.equal(res.isError, true, `${name} ${JSON.stringify(args)} should be an error`);
      assert.match(toolText(res), /Error:/);
    }
    assert.equal(fake.calls.length, before, 'validation errors must not call RPC');
  } finally {
    await session.close();
    try { fake.server.close(); } catch {}
    fs.rmSync(fake.dir, { recursive: true, force: true });
  }
});
