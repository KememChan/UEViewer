import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { McpSession } from './mcp-client.mjs';
import { guardLocalConfig } from './local-config.mjs';
import { isPidAlive } from '../bridge.mjs';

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
const discoveryFile = path.join(path.dirname(exe), 'umodel-automation.json');
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function toolText(result) {
  if (result.isError) throw new Error('Tool error: ' + result.content.map((c) => c.text).join('\n'));
  return result.content.filter((c) => c.type === 'text').map((c) => c.text).join('\n');
}

async function waitFor(predicate, timeoutMs, label) {
  const deadline = Date.now() + timeoutMs;
  while (Date.now() < deadline) {
    let ok = false;
    try { ok = await predicate(); } catch {}
    if (ok) return true;
    await sleep(100);
  }
  throw new Error('Timed out waiting for ' + label);
}

function readDiscoveryRaw() {
  try { return JSON.parse(fs.readFileSync(discoveryFile, 'utf8')); } catch { return null; }
}

async function cleanupApp(session) {
  if (session) {
    try { await session.callTool('app_quit', {}); } catch {}
  }
  await sleep(300);
  const d = readDiscoveryRaw();
  if (d && !isPidAlive(d.pid)) {
    try { fs.unlinkSync(discoveryFile); } catch {}
  }
}

async function scenarioLaunchAttachLogsQuit() {
  console.log('--- scenario 1: MCP launch/state/logs/quit ---');
  const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
  let rawChild = null;
  try {
    await session.start();
    // Clean up any leftover dead discovery file from earlier runs.
    const existing = readDiscoveryRaw();
    if (existing && !isPidAlive(existing.pid)) {
      try { fs.unlinkSync(discoveryFile); } catch {}
    }
    const launch = JSON.parse(toolText(await session.callTool('app_launch', {})));
    assertEqual(launch.reused, false, 'fresh launch reused');
    if (!Number.isInteger(launch.pid) || launch.pid <= 0) throw new Error('invalid pid');
    const state = JSON.parse(toolText(await session.callTool('get_state', {})));
    assertEqual(state.app.mode, 'startup', 'mode startup');
    if (!(state.app.width > 0 && state.app.height > 0)) throw new Error('window size missing: ' + JSON.stringify(state.app));
    const logs = toolText(await session.callTool('get_logs', { tail: 50 }));
    if (!logs.trim()) throw new Error('logs empty');
    const quit = JSON.parse(toolText(await session.callTool('app_quit', {})));
    assertEqual(quit.ok, true, 'quit ok');
    await waitFor(() => !isPidAlive(launch.pid), 8000, 'launched app exit');
    await waitFor(() => !fs.existsSync(discoveryFile) || readDiscoveryRaw()?.pid !== launch.pid, 5000, 'discovery cleanup');
    console.log('PASS scenario 1');
  } finally {
    await cleanupApp(session);
    await session.close();
  }
}

async function scenarioAttachedLogsReuseForceNew() {
  console.log('--- scenario 2: attached manual instance logs/reuse warning/force_new ---');
  let rawChild = null;
  let session = null;
  try {
    try { fs.unlinkSync(discoveryFile); } catch {}
    rawChild = spawn(exe, [], {
      cwd: repoRoot,
      env: { ...process.env, UMODEL_AUTOMATION: '1' },
      stdio: 'ignore',
      windowsHide: false,
    });
    const rawPid = rawChild.pid;
    await waitFor(() => {
      const d = readDiscoveryRaw();
      return d && d.pid === rawPid && isPidAlive(rawPid);
    }, 15000, 'manual app discovery');
    session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
    await session.start();
    const reuse = JSON.parse(toolText(await session.callTool('app_launch', {})));
    assertEqual(reuse.reused, true, 'reuse manual instance');
    assertEqual(reuse.pid, rawPid, 'reuse pid matches');
    const warn = JSON.parse(toolText(await session.callTool('app_launch', { args: ['-ignored-test-arg'] })));
    assertEqual(warn.reused, true, 'warn reuse');
    if (!Array.isArray(warn.warnings) || warn.warnings.length === 0) throw new Error('expected reuse warning');
    const logs = toolText(await session.callTool('get_logs', { tail: 100 }));
    if (!logs.trim()) throw new Error('attached logs empty');
    const forced = JSON.parse(toolText(await session.callTool('app_launch', { force_new: true, args: [] })));
    assertEqual(forced.reused, false, 'force_new launches new');
    if (forced.pid === rawPid) throw new Error('force_new pid did not change');
    await waitFor(() => !isPidAlive(rawPid), 8000, 'old manual app exit');
    await waitFor(() => readDiscoveryRaw()?.pid === forced.pid, 5000, 'new discovery pid');
    const state = JSON.parse(toolText(await session.callTool('get_state', {})));
    assertEqual(state.app.pid, forced.pid, 'state pid new');
    await session.callTool('app_quit', {});
    await waitFor(() => !isPidAlive(forced.pid), 8000, 'forced app exit');
    console.log('PASS scenario 2');
  } finally {
    await cleanupApp(session);
    if (session) await session.close();
    if (rawChild && rawChild.exitCode === null && rawChild.signalCode === null) {
      try { rawChild.kill(); } catch {}
    }
  }
}

async function scenarioStaleDiscovery() {
  console.log('--- scenario 3: stale discovery ignored and replaced ---');
  let session = null;
  try {
    let deadPid = 999999;
    while (isPidAlive(deadPid)) deadPid++;
    fs.writeFileSync(discoveryFile, JSON.stringify({ pid: deadPid, port: 1, token: 'stale', exe, args: [], started: 0 }));
    session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
    await session.start();
    const badState = await session.callTool('get_state', {});
    assertEqual(badState.isError, true, 'get_state with stale discovery errors');
    const launch = JSON.parse(toolText(await session.callTool('app_launch', {})));
    assertEqual(launch.reused, false, 'launch replaces stale discovery');
    const state = JSON.parse(toolText(await session.callTool('get_state', {})));
    assertEqual(state.app.pid, launch.pid, 'fresh state pid');
    await session.callTool('app_quit', {});
    await waitFor(() => !isPidAlive(launch.pid), 8000, 'stale scenario app exit');
    console.log('PASS scenario 3');
  } finally {
    await cleanupApp(session);
    if (session) await session.close();
  }
}

function assertEqual(actual, expected, label) {
  if (actual !== expected) throw new Error(`${label}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`);
}

try {
  await scenarioLaunchAttachLogsQuit();
  await scenarioAttachedLogsReuseForceNew();
  await scenarioStaleDiscovery();
  console.log('LIVE STATE SMOKE PASS');
} catch (error) {
  console.error('LIVE STATE SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
}
