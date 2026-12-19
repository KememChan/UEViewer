import fs from 'node:fs';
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
async function screenshotHash(session) {
  const s = await session.callTool('screenshot', {});
  if (s.isError) throw new Error('screenshot failed: ' + toolText(s));
  const img = s.content.find((item) => item.type === 'image');
  if (!img) throw new Error('screenshot missing image');
  return img.data;
}
function approx(actual, expected, tol, label) {
  if (Math.abs(actual - expected) > tol) throw new Error(`${label}: expected ~${expected}, got ${actual}`);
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

async function coreFixtureTest() {
  console.log('--- core viewer test (synthetic fixture) ---');
  const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
  try {
    await session.start();
    await openFixtureViewer(session);
    let s = await getState(session);
    if (!s.viewer) throw new Error('viewer state missing');
    if (typeof s.viewer.viewer_kind !== 'string') throw new Error('viewer_kind missing');
    if (!s.viewer.camera || typeof s.viewer.camera.yaw !== 'number') throw new Error('viewer camera state missing');
    toolText(await session.callTool('viewer', { action: 'camera_set', yaw: 123, pitch: 10, distance: 400 }));
    s = await getState(session);
    approx(s.viewer.camera.yaw, 123, 0.01, 'yaw');
    approx(s.viewer.camera.pitch, 10, 0.01, 'pitch');
    approx(s.viewer.camera.distance, 400, 0.5, 'distance');
    toolText(await session.callTool('viewer', { action: 'camera_orbit', yaw_delta: 5, pitch_delta: -2 }));
    toolText(await session.callTool('viewer', { action: 'camera_zoom', delta: 20 }));
    toolText(await session.callTool('viewer', { action: 'camera_pan', dx: 1, dy: 2 }));
    toolText(await session.callTool('viewer', { action: 'camera_set_fov', fov: 70 }));
    s = await getState(session);
    approx(s.viewer.camera.fov, 70, 0.01, 'fov');
    toolText(await session.callTool('viewer', { action: 'camera_set_mode', mode: 'free' }));
    s = await getState(session);
    if (s.viewer.camera.mode !== 0) throw new Error('camera mode free not applied');
    toolText(await session.callTool('viewer', { action: 'camera_reset' }));
    s = await getState(session);
    approx(s.viewer.camera.fov, 80, 0.01, 'reset fov');
    if (!(s.viewer.camera.distance > 0 && s.viewer.camera.distance < 400)) throw new Error('reset distance unexpected: ' + s.viewer.camera.distance);

    toolText(await session.callTool('viewer', { action: 'light_set', mode: 'studio', intensity: 1.5, yaw: 100, pitch: 20 }));
    s = await getState(session);
    if (s.viewer.lighting.mode !== 1) throw new Error('lighting mode not applied');
    approx(s.viewer.lighting.intensity, 1.5, 0.01, 'light intensity');
    toolText(await session.callTool('viewer', { action: 'light_reset' }));
    s = await getState(session);
    if (s.viewer.lighting.mode !== 0) throw new Error('light reset failed');
    approx(s.viewer.lighting.intensity, 1.0, 0.01, 'light reset intensity');

    const beforeUi = await screenshotHash(session);
    toolText(await session.callTool('viewer', { action: 'inspector_set_visible', value: true }));
    toolText(await session.callTool('viewer', { action: 'inspector_set_tab', tab: 'shading' }));
    toolText(await session.callTool('viewer', { action: 'anim_panel_set_expanded', value: true }));
    toolText(await session.callTool('viewer', { action: 'anim_filter_set', text: 'idle' }));
    toolText(await session.callTool('viewer', { action: 'anim_filter_type_set', type: 1 }));
    toolText(await session.callTool('viewer', { action: 'fps_hud_set', value: false }));
    s = await getState(session);
    if (s.viewer.ui.inspector_visible !== true) throw new Error('inspector visible not applied');
    if (s.viewer.ui.inspector_tab !== 2) throw new Error('inspector tab not applied: ' + s.viewer.ui.inspector_tab);
    if (s.viewer.ui.anim_table_expanded !== true) throw new Error('anim table expanded not applied');
    if (s.viewer.ui.anim_filter !== 'idle') throw new Error('anim filter not applied');
    if (s.viewer.ui.anim_filter_type !== 1) throw new Error('anim filter type not applied');
    if (s.viewer.ui.fps_hud_visible !== false) throw new Error('fps hud not applied');
    toolText(await session.callTool('viewer', { action: 'viewer_ui_set_visible', value: false }));
    s = await getState(session);
    if (s.viewer.ui.visible !== false) throw new Error('viewer ui visible not applied');
    const afterUi = await screenshotHash(session);
    if (afterUi === beforeUi) throw new Error('screenshot did not change after UI toggle');
    toolText(await session.callTool('viewer', { action: 'viewer_ui_set_visible', value: true }));

    const badAction = await session.callTool('viewer', { action: 'nope' });
    toolError(badAction);
    const badExport = await session.callTool('viewer', { action: 'export', format: 'gltf' });
    toolError(badExport);
    const badZoom = await session.callTool('viewer', { action: 'camera_zoom' });
    toolError(badZoom);
    // Display toggles require a mesh viewer; with the synthetic fixture dummy viewer they must fail cleanly.
    const badWire = await session.callTool('viewer', { action: 'toggle_wireframe' });
    if (!badWire.isError) {
      // If the fixture unexpectedly opened a mesh viewer, toggle must have produced valid state.
      const st = await getState(session);
      if (typeof st.viewer.wireframe !== 'boolean') throw new Error('toggle_wireframe state missing');
    }
    await session.callTool('app_quit', {});
    console.log('PASS core viewer test');
  } finally {
    try { await session.callTool('app_quit', {}); } catch {}
    await session.close();
  }
}

async function optionalSilverPalaceTest() {
  if (process.env.UMODEL_TEST_SILVER !== '1') {
    console.log('SKIP optional Silver Palace viewer test (set UMODEL_TEST_SILVER=1)');
    return;
  }
  const gamePath = process.env.UMODEL_SILVER_PATH || 'C:\\Users\\Kem\\Epic Games\\SilverPalaceLauncherEpic\\epic\\Game\\Silver Palace Epic\\SilverPalace';
  const keysPath = process.env.UMODEL_SILVER_KEYS || path.join(repoRoot, 'keys.json');
  if (!fs.existsSync(gamePath) || !fs.existsSync(keysPath)) {
    console.log('SKIP optional Silver Palace viewer test (game path or keys file missing)');
    return;
  }
  console.log('--- optional Silver Palace viewer test ---');
  const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
  try {
    await session.start();
    await session.callTool('app_launch', {});
    await waitForMode(session, 'startup', 15000);
    toolText(await session.callTool('startup', { action: 'set', path: gamePath, game_tag: 'sp', override: true }));
    toolText(await session.callTool('startup', { action: 'confirm' }));
    await waitForMode(session, 'package_browser', 180000);
    toolText(await session.callTool('package_browser', { action: 'set_filter', text: 'SK_AshleyDefault_C_Body01' }));
    await new Promise((r) => setTimeout(r, 400));
    const sel = JSON.parse(toolText(await session.callTool('package_browser', { action: 'select_package', name: 'SK_AshleyDefault_C_Body01' })));
    if (!sel.found) {
      console.log('SKIP optional Silver Palace viewer test (test package not found)');
      try { await session.callTool('app_quit', {}); } catch {}
      return;
    }
    toolText(await session.callTool('package_browser', { action: 'open' }));
    await waitForMode(session, 'viewer', 120000);
    let s = await getState(session);
    if (!s.viewer || !s.viewer.object_name) throw new Error('Silver Palace viewer has no object: ' + JSON.stringify(s.viewer && { name: s.viewer.object_name, kind: s.viewer.viewer_kind }));
    console.log('viewer object:', s.viewer.object_name, s.viewer.object_class, s.viewer.viewer_kind);
    const before = await screenshotHash(session);
    toolText(await session.callTool('viewer', { action: 'camera_orbit', yaw_delta: 17, pitch_delta: 5 }));
    toolText(await session.callTool('viewer', { action: 'set_wireframe', value: true }));
    s = await getState(session);
    if (s.viewer.wireframe !== true) throw new Error('Silver Palace wireframe not applied');
    const after = await screenshotHash(session);
    if (after === before) throw new Error('Silver Palace screenshot did not change after camera/wireframe');
    if (s.viewer.animation && s.viewer.animation.count > 0) {
      toolText(await session.callTool('viewer', { action: 'anim_select', index: 0 }));
      toolText(await session.callTool('viewer', { action: 'anim_play', loop: true, speed: 1 }));
      await new Promise((r) => setTimeout(r, 300));
      toolText(await session.callTool('viewer', { action: 'anim_set_frame', frame: 1 }));
      toolText(await session.callTool('viewer', { action: 'anim_step', delta: 1 }));
      toolText(await session.callTool('viewer', { action: 'anim_pause' }));
      toolText(await session.callTool('viewer', { action: 'anim_set_speed', speed: 1.5 }));
      toolText(await session.callTool('viewer', { action: 'anim_set_loop', value: false }));
      toolText(await session.callTool('viewer', { action: 'anim_cycle', delta: 1 }));
      s = await getState(session);
      if (!s.viewer.animation) throw new Error('animation state missing');
    }
    await session.callTool('app_quit', {});
    console.log('PASS optional Silver Palace viewer test');
  } finally {
    try { await session.callTool('app_quit', {}); } catch {}
    await session.close();
  }
}

try {
  await coreFixtureTest();
  await optionalSilverPalaceTest();
  console.log('LIVE VIEWER SMOKE PASS');
} catch (error) {
  console.error('LIVE VIEWER SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
}
