import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { McpSession } from './mcp-client.mjs';
import { guardLocalConfig } from './local-config.mjs';
import { isPidAlive } from '../bridge.mjs';

const repoRoot = path.resolve(import.meta.dirname, '..', '..', '..');
guardLocalConfig(repoRoot);
const fixtureDir = path.join(repoRoot, 'Tests', 'fixtures');
function findExe() {
  if (process.env.UMODEL_EXE) return process.env.UMODEL_EXE;
  const root = path.join(repoRoot, 'umodel_64.exe');
  if (fs.existsSync(root)) return root;
  const dist = path.join(repoRoot, 'dist', 'umodel_64.exe');
  if (fs.existsSync(dist)) return dist;
  throw new Error('umodel_64.exe not found (set UMODEL_EXE)');
}
const exe = findExe();
function toolText(result) {
  if (result.isError) throw new Error('Tool error: ' + result.content.map((c) => c.text).join('\n'));
  return result.content.filter((c) => c.type === 'text').map((c) => c.text).join('\n');
}
function toolError(result) {
  if (!result.isError) throw new Error('Expected error but succeeded: ' + toolText(result));
  return result.content.filter((c) => c.type === 'text').map((c) => c.text).join('\n');
}
async function getState(session) {
  return JSON.parse(toolText(await session.callTool('get_state', {})));
}
async function waitForMode(session, mode, timeoutMs) {
  const t = await session.callTool('wait_for', { mode, timeout_ms: timeoutMs, interval_ms: 100 }, timeoutMs + 10000);
  if (t.isError) throw new Error('wait_for ' + mode + ' failed: ' + toolText(t));
  return JSON.parse(toolText(t));
}
async function openFixtureViewer(session) {
  await session.callTool('app_launch', {});
  await waitForMode(session, 'startup', 15000);
  toolText(await session.callTool('startup', { action: 'set', path: fixtureDir, game_tag: 'ue4.27', override: true }));
  toolText(await session.callTool('startup', { action: 'confirm' }));
  await waitForMode(session, 'package_browser', 60000);
  const sel = JSON.parse(toolText(await session.callTool('package_browser', { action: 'select_package', name: 'ue4_valid.uasset' })));
  if (!sel.found) throw new Error('ue4_valid.uasset not found in fixture browser');
  toolText(await session.callTool('package_browser', { action: 'open' }));
  await waitForMode(session, 'viewer', 30000);
}

const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
let pid = 0;
try {
  await session.start();
  await openFixtureViewer(session);
  let s = await getState(session);
  if (s.progress !== null) throw new Error('unexpected progress state: ' + JSON.stringify(s.progress));
  if (typeof s.modals.scan !== 'boolean') throw new Error('modals.scan missing');

  toolText(await session.callTool('settings', { action: 'open' }));
  await waitForMode(session, 'settings', 30000);
  s = await getState(session);
  if (!s.settings || s.settings.kind !== 'full') throw new Error('settings state missing/kind: ' + JSON.stringify(s.settings));
  const tempDir = path.join(os.tmpdir(), 'umodel-settings-' + process.pid);
  toolText(await session.callTool('settings', { action: 'set', export_path: tempDir, skel_format: 'gltf', texture_format: 'png', mesh_only: true, flat_export: false }));
  s = await getState(session);
  const st = s.settings;
  if (!st) throw new Error('settings state missing');
  if (!st.export.path.toLowerCase().replace(/\\/g, '/').includes('umodel-settings-' + process.pid)) throw new Error('export path not applied: ' + st.export.path);
  if (st.export.skeletal_mesh_format !== 2) throw new Error('skel_format gltf not applied: ' + st.export.skeletal_mesh_format);
  if (st.export.texture_format !== 2) throw new Error('texture_format png not applied: ' + st.export.texture_format);
  if (st.export.mesh_only !== true) throw new Error('mesh_only not applied');
  if (st.export.flat_export !== false) throw new Error('flat_export not applied');
  const bad = await session.callTool('settings', { action: 'set', export_path: 'C:/should-not-be-applied', skel_format: 'bogus' });
  toolError(bad);
  s = await getState(session);
  if (!s.settings.export.path.toLowerCase().replace(/\\/g, '/').includes('umodel-settings-' + process.pid)) {
    throw new Error('settings mutated despite validation error: ' + s.settings.export.path);
  }
  const shot = await session.callTool('screenshot', {});
  if (shot.isError) throw new Error('settings screenshot failed: ' + toolText(shot));
  if (!shot.content.find((c) => c.type === 'image' && c.mimeType === 'image/png')) throw new Error('settings screenshot missing image');

  toolText(await session.callTool('settings', { action: 'confirm' }));
  await waitForMode(session, 'viewer', 30000);
  s = await getState(session);
  if (s.settings !== null) throw new Error('settings state not cleared after confirm');

  toolText(await session.callTool('settings', { action: 'open' }));
  await waitForMode(session, 'settings', 30000);
  s = await getState(session);
  if (!s.settings.export.path.toLowerCase().replace(/\\/g, '/').includes('umodel-settings-' + process.pid)) throw new Error('confirmed settings not persisted: ' + s.settings.export.path);
  if (s.settings.export.mesh_only !== true) throw new Error('confirmed mesh_only not persisted');
  if (s.settings.export.flat_export !== false) throw new Error('confirmed flat_export not persisted');
  toolText(await session.callTool('settings', { action: 'set', export_path: 'C:/tmp/should-be-cancelled' }));
  toolText(await session.callTool('settings', { action: 'cancel' }));
  await waitForMode(session, 'viewer', 30000);
  toolText(await session.callTool('settings', { action: 'open' }));
  await waitForMode(session, 'settings', 30000);
  s = await getState(session);
  if (!s.settings.export.path.toLowerCase().replace(/\\/g, '/').includes('umodel-settings-' + process.pid)) throw new Error('cancelled change leaked into settings: ' + s.settings.export.path);

  // Quit while the settings modal is active: must exit cleanly.
  const appPid = s.app.pid;
  toolText(await session.callTool('app_quit', {}));
  await new Promise((r) => setTimeout(r, 1200));
  if (isPidAlive(appPid)) throw new Error('app still alive after modal app_quit');
  console.log('PASS settings/progress/modal smoke');
  console.log('LIVE SETTINGS SMOKE PASS');
} catch (error) {
  console.error('LIVE SETTINGS SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
  try { await session.callTool('app_quit', {}); } catch {}
} finally {
  await session.close();
}
