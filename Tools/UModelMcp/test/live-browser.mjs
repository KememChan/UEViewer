import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { McpSession } from './mcp-client.mjs';
import { guardLocalConfig } from './local-config.mjs';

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
async function getState(session) {
  return JSON.parse(toolText(await session.callTool('get_state', {})));
}
async function waitForMode(session, mode, timeoutMs) {
  const t = await session.callTool('wait_for', { mode, timeout_ms: timeoutMs, interval_ms: 100 }, timeoutMs + 10000);
  if (t.isError) throw new Error('wait_for ' + mode + ' failed: ' + toolText(t));
  return JSON.parse(toolText(t));
}
async function screenshotOk(session, label) {
  const s = await session.callTool('screenshot', {});
  if (s.isError) throw new Error(label + ' screenshot failed: ' + toolText(s));
  const img = s.content.find((item) => item.type === 'image');
  if (!img || img.mimeType !== 'image/png') throw new Error(label + ' screenshot missing image');
  const png = Buffer.from(img.data, 'base64');
  if (!png.subarray(0, 8).equals(Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]))) throw new Error(label + ' screenshot bad PNG');
}

async function phaseStartup() {
  console.log('--- phase 1: startup dialog state/actions ---');
  const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
  try {
    await session.start();
    await session.callTool('app_launch', {});
    const s0 = await getState(session);
    if (s0.app.mode !== 'startup' || !s0.startup) throw new Error('expected startup mode/state: ' + JSON.stringify({ mode: s0.app.mode, startup: s0.startup }));
    toolText(await session.callTool('startup', { action: 'set', path: fixtureDir, aes_url: 'http://example.invalid/keys.json', override: true, animation: false }));
    const s1 = await getState(session);
    const st1 = s1.startup;
    if (!st1) throw new Error('startup state missing');
    if (!st1.path.toLowerCase().replace(/\\/g, '/').includes('/tests/fixtures')) throw new Error('startup path not applied: ' + st1.path);
    if (st1.aes_url !== 'http://example.invalid/keys.json') throw new Error('aes_url not applied: ' + st1.aes_url);
    if (st1.override_checked !== true) throw new Error('override not applied');
    if (st1.use_animation !== false) throw new Error('animation false not applied');
    if (!Array.isArray(st1.saved_directories)) throw new Error('saved_directories missing: ' + JSON.stringify(st1));
    if (typeof st1.detected_game_name !== 'string') throw new Error('detected_game_name missing: ' + JSON.stringify(st1));
    if (typeof st1.selected_game_name !== 'string') throw new Error('selected_game_name missing: ' + JSON.stringify(st1));
    toolText(await session.callTool('startup', { action: 'set', animation: true }));
    const s2 = await getState(session);
    if (s2.startup.use_animation !== true) throw new Error('animation true not applied');
    toolText(await session.callTool('startup', { action: 'set', game_override: 16777648 }));
    const s3 = await getState(session);
    if (s3.startup.selected_game !== 16777648) throw new Error('game_override not applied: ' + JSON.stringify(s3.startup));
    if (s3.startup.override_checked !== true) throw new Error('game_override did not enable override');
    const badStartup = await session.callTool('startup', { action: 'set', path: 'C:/should-not-apply', platform: 99 });
    if (!badStartup.isError) throw new Error('expected invalid platform error');
    const s4 = await getState(session);
    if (s4.startup.path !== s3.startup.path) throw new Error('startup mutated despite validation error: ' + s4.startup.path);
    const badCompression = await session.callTool('startup', { action: 'set', path: 'C:/should-not-apply', compression: 3 });
    if (!badCompression.isError) throw new Error('expected invalid compression error');
    const s5 = await getState(session);
    if (s5.startup.path !== s3.startup.path) throw new Error('startup mutated despite compression error: ' + s5.startup.path);
    const badSaved = await session.callTool('startup', { action: 'select_saved', index: 9999 });
    if (!badSaved.isError) throw new Error('expected missing saved directory error');
    // Auto-detect a temporary Wuthering Waves layout without a manual override.
    const tempGame = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-game-detect-'));
    try {
      fs.mkdirSync(path.join(tempGame, 'Client', 'Content', 'Paks'), { recursive: true });
      fs.writeFileSync(path.join(tempGame, 'Client', 'Content', 'Paks', 'pakchunk0-WindowsNoEditor.pak'), 'test');
      toolText(await session.callTool('startup', { action: 'set', path: tempGame }));
      const s6 = (await getState(session)).startup;
      if (s6.detected_game_name !== 'Wuthering Waves') throw new Error('auto-detect failed: ' + JSON.stringify(s6));
      if (s6.selected_game_name !== 'Wuthering Waves') throw new Error('auto-detect did not select game: ' + JSON.stringify(s6));
      if (s6.override_checked !== false) throw new Error('auto-detect should not enable manual override');
    } finally {
      fs.rmSync(tempGame, { recursive: true, force: true });
    }
    await screenshotOk(session, 'startup');
    await session.callTool('app_quit', {});
    console.log('PASS phase 1');
  } finally {
    try { await session.callTool('app_quit', {}); } catch {}
    await session.close();
  }
}

async function phaseBrowser() {
  console.log('--- phase 2: package browser state/actions ---');
  const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
  try {
    await session.start();
    await session.callTool('app_launch', {});
    await waitForMode(session, 'startup', 15000);
    toolText(await session.callTool('startup', { action: 'set', path: fixtureDir, game_tag: 'ue4.27', override: true }));
    toolText(await session.callTool('startup', { action: 'confirm' }));
    await waitForMode(session, 'package_browser', 60000);
    let s = await getState(session);
    if (!s.package_browser) throw new Error('package_browser state missing');
    if (!(s.package_browser.all_count >= 0)) throw new Error('bad all_count');
    toolText(await session.callTool('package_browser', { action: 'set_filter', text: 'test' }));
    toolText(await session.callTool('package_browser', { action: 'set_folder_filter', text: '' }));
    const folder = JSON.parse(toolText(await session.callTool('package_browser', { action: 'select_folder', path: '' })));
    toolText(await session.callTool('package_browser', { action: 'set_flat_view', value: true }));
    toolText(await session.callTool('package_browser', { action: 'set_include_subfolders', value: true }));
    toolText(await session.callTool('package_browser', { action: 'set_sort', column: 5, ascending: true }));
    toolText(await session.callTool('package_browser', { action: 'select_all' }));
    toolText(await session.callTool('package_browser', { action: 'clear_selection' }));
    const sel = JSON.parse(toolText(await session.callTool('package_browser', { action: 'select_package', name: 'test' })));
    if (typeof sel.found !== 'boolean') throw new Error('select_package result missing found: ' + JSON.stringify(sel));
    const add = JSON.parse(toolText(await session.callTool('package_browser', { action: 'add_selection', name: 'test' })));
    if (typeof add.found !== 'boolean') throw new Error('add_selection result missing found');
    s = await getState(session);
    if (s.package_browser.filter !== 'test') throw new Error('filter not applied: ' + JSON.stringify(s.package_browser));
    if (s.package_browser.flat_view !== true) throw new Error('flat view not applied');
    await screenshotOk(session, 'package_browser');
    toolText(await session.callTool('package_browser', { action: 'cancel' }));
    // With no package selected the app exits after cancelling the browser.
    await new Promise((resolve) => setTimeout(resolve, 700));
    try { await session.callTool('app_quit', {}); } catch {}
    console.log('PASS phase 2');
  } finally {
    try { await session.callTool('app_quit', {}); } catch {}
    await session.close();
  }
}

try {
  await phaseStartup();
  await phaseBrowser();
  console.log('LIVE BROWSER SMOKE PASS');
} catch (error) {
  console.error('LIVE BROWSER SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
}
