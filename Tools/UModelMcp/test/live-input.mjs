import fs from 'node:fs';
import path from 'node:path';
import { McpSession } from './mcp-client.mjs';
import { guardLocalConfig } from './local-config.mjs';

const repoRoot = path.resolve(import.meta.dirname, '..', '..', '..');
guardLocalConfig(repoRoot);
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
async function state(session) {
  return JSON.parse(toolText(await session.callTool('get_state', {})));
}

const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
try {
  await session.start();
  await session.callTool('app_launch', {});
  const s0 = await state(session);
  if (!(s0.imgui.display_width > 0 && s0.imgui.display_height > 0)) throw new Error('imgui display size missing: ' + JSON.stringify(s0.imgui));
  if (typeof s0.imgui.click_count !== 'number') throw new Error('imgui.click_count missing: ' + JSON.stringify(s0.imgui));
  if (s0.imgui.pointer_active !== false) throw new Error('pointer_active should start false: ' + JSON.stringify(s0.imgui));

  toolText(await session.callTool('mouse_move', { x: 200, y: 200 }));
  const s1 = await state(session);
  if (Math.abs(s1.imgui.mouse_x - 200) > 1 || Math.abs(s1.imgui.mouse_y - 200) > 1) {
    throw new Error('mouse_move not reflected: ' + JSON.stringify(s1.imgui));
  }
  if (s1.imgui.pointer_active !== true) throw new Error('pointer_active should be true after mouse_move: ' + JSON.stringify(s1.imgui));

  const clicksBefore = s1.imgui.click_count;
  toolText(await session.callTool('click', { x: 200, y: 200, button: 'left' }));
  const s2 = await state(session);
  if (s2.imgui.click_count < clicksBefore + 1) throw new Error(`click_count did not increase: before=${clicksBefore} after=${s2.imgui.click_count}`);

  toolText(await session.callTool('drag', { x1: 100, y1: 100, x2: 140, y2: 130, steps: 3 }));
  toolText(await session.callTool('scroll', { x: 200, y: 200, dy: -1 }));
  toolText(await session.callTool('type_text', { text: 'abc' }));
  toolText(await session.callTool('key', { combo: 'tab' }));
  toolText(await session.callTool('app_key', { combo: 'h' }));
  const s3 = await state(session);
  if (s3.app.mode !== 'startup') throw new Error('app mode changed unexpectedly: ' + s3.app.mode);
  console.log(`PASS input mouse=${s2.imgui.mouse_x},${s2.imgui.mouse_y} clicks=${clicksBefore}->${s2.imgui.click_count}`);
  await session.callTool('app_quit', {});
  console.log('LIVE INPUT SMOKE PASS');
} catch (error) {
  console.error('LIVE INPUT SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
  try { await session.callTool('app_quit', {}); } catch {}
} finally {
  await session.close();
}
