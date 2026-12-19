import fs from 'node:fs';
import path from 'node:path';
import readline from 'node:readline';
import { spawn } from 'node:child_process';
import {
  BridgeClient,
  LogRing,
  discoveryPath,
  encodeForm,
  isPidAlive,
  readDiscovery,
  resolveExePath,
} from './bridge.mjs';
import { encodePng } from './png.mjs';

const repoRoot = path.resolve(import.meta.dirname, '../..');

const state = {
  exePath: null,
  child: null,
  childExe: null,
  processLogs: new LogRing(2000, 2 * 1024 * 1024),
};

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

function resolveCurrentExe(explicit) {
  if (explicit) {
    state.exePath = resolveExePath(explicit, process.env, repoRoot);
    return state.exePath;
  }
  if (state.exePath) return state.exePath;
  state.exePath = resolveExePath(null, process.env, repoRoot);
  return state.exePath;
}

function tryResolveExe() {
  try {
    return resolveCurrentExe(null);
  } catch {
    return null;
  }
}

function liveDiscovery(exePath) {
  const discovery = readDiscovery(exePath);
  if (!discovery) return null;
  if (!isPidAlive(discovery.pid)) return null;
  return discovery;
}

function endpointError() {
  return new Error('UEViewer automation endpoint not found/running; call app_launch');
}

function clientFor(discovery) {
  return new BridgeClient({ port: discovery.port, token: discovery.token });
}

function requireClient() {
  const exe = tryResolveExe();
  if (!exe) throw endpointError();
  const discovery = liveDiscovery(exe);
  if (!discovery) throw endpointError();
  return { exe, discovery, client: clientFor(discovery) };
}

async function tryState(discovery, timeoutMs = 2000) {
  try {
    return await clientFor(discovery).rpc('state', {}, { timeoutMs });
  } catch {
    return null;
  }
}

function waitForProcessExit(child, timeoutMs) {
  if (!child || child.exitCode !== null || child.signalCode !== null) return Promise.resolve(true);
  return new Promise((resolve) => {
    const timer = setTimeout(() => {
      child.off('exit', onExit);
      resolve(false);
    }, timeoutMs);
    const onExit = () => {
      clearTimeout(timer);
      resolve(true);
    };
    child.once('exit', onExit);
  });
}

function jsonText(value) {
  return JSON.stringify(value);
}

function errorResult(error) {
  const message = error && error.message ? error.message : String(error);
  return {
    content: [{ type: 'text', text: message.startsWith('Error:') ? message : 'Error: ' + message }],
    isError: true,
  };
}

function toolDefs() {
  return [
    {
      name: 'app_launch',
      description: 'Launch UEViewer (umodel_64.exe) with automation enabled, or attach to an existing healthy instance. Never touches the OS mouse or focus.',
      inputSchema: {
        type: 'object',
        properties: {
          exe_path: { type: 'string', description: 'Path to umodel_64.exe (defaults to UMODEL_EXE, repo umodel_64.exe, or dist/umodel_64.exe)' },
          args: { type: 'array', items: { type: 'string' }, description: 'Command-line arguments for a new process' },
          env: { type: 'object', additionalProperties: { type: 'string' }, description: 'Extra environment variables for a new process' },
          working_dir: { type: 'string', description: 'Working directory for a new process' },
          force_new: { type: 'boolean', description: 'Quit a healthy existing instance before launching' },
        },
        additionalProperties: false,
      },
    },
    {
      name: 'app_quit',
      description: 'Ask the running UEViewer app to quit cleanly.',
      inputSchema: { type: 'object', properties: {}, additionalProperties: false },
    },
    {
      name: 'get_state',
      description: 'Return the current UEViewer UI state (mode, dialogs, viewer, logs/error info).',
      inputSchema: { type: 'object', properties: {}, additionalProperties: false },
    },
    {
      name: 'wait_for',
      description: 'Poll get_state until app.mode and/or viewer object presence matches, or timeout.',
      inputSchema: {
        type: 'object',
        properties: {
          mode: { type: 'string', description: 'Expected app.mode value' },
          viewer_object: { type: 'boolean', description: 'Expected Boolean(state.viewer.object_name)' },
          timeout_ms: { type: 'number', description: 'Timeout in milliseconds (default 30000)' },
          interval_ms: { type: 'number', description: 'Polling interval in milliseconds (default 100)' },
        },
        additionalProperties: false,
      },
    },
    {
      name: 'get_logs',
      description: 'Read recent app logs from the in-app ring (works for launched and attached instances), plus spawned child process output.',
      inputSchema: {
        type: 'object',
        properties: {
          tail: { type: 'number', description: 'Number of recent lines (default 200)' },
          clear: { type: 'boolean', description: 'Clear logs after reading' },
        },
        additionalProperties: false,
      },
    },
    {
      name: 'clear_logs',
      description: 'Clear the in-app log ring and local child process log buffer.',
      inputSchema: { type: 'object', properties: {}, additionalProperties: false },
    },
    {
      name: 'screenshot',
      description: 'Capture the native OpenGL window (3D viewport + ImGui) as a PNG image without capturing the desktop or moving the cursor.',
      inputSchema: {
        type: 'object',
        properties: {
          save_path: { type: 'string', description: 'Optional path to also save the PNG' },
        },
        additionalProperties: false,
      },
    },
  ];
}

async function handleAppLaunch(args) {
  const exe = resolveCurrentExe(args.exe_path || null);
  const discoveryFile = discoveryPath(exe);
  let discovery = liveDiscovery(exe);
  if (discovery) {
    if (!args.force_new) {
      const currentState = await tryState(discovery, 2000);
      if (currentState) {
        const warnings = [];
        if (args.args !== undefined && JSON.stringify(args.args) !== JSON.stringify(discovery.args)) {
          warnings.push(`Existing instance was launched with different args ${JSON.stringify(discovery.args)}; requested ${JSON.stringify(args.args)} were not applied`);
        }
        if (args.env !== undefined) {
          warnings.push('Existing instance env differs/unknown; requested env was not applied');
        }
        if (args.working_dir !== undefined) {
          warnings.push('Existing instance working_dir is unknown; requested working_dir was not applied');
        }
        return jsonText({ reused: true, pid: discovery.pid, exe, args: discovery.args, warnings });
      }
      throw new Error(`Existing UEViewer process pid ${discovery.pid} is alive but its automation endpoint is not responding; quit it or stop it manually`);
    }
    // force_new: quit the existing instance and wait for it to exit.
    try {
      await clientFor(discovery).rpc('quit', {}, { timeoutMs: 5000 });
    } catch (error) {
      throw new Error(`Failed to quit existing UEViewer instance pid ${discovery.pid}: ${error.message}`);
    }
    const deadline = Date.now() + 5000;
    while (Date.now() < deadline) {
      if (!fs.existsSync(discoveryFile) || !isPidAlive(discovery.pid)) break;
      await sleep(100);
    }
    if (fs.existsSync(discoveryFile)) {
      const still = readDiscovery(exe);
      if (still && still.pid === discovery.pid && isPidAlive(discovery.pid)) {
        throw new Error(`Existing UEViewer instance pid ${discovery.pid} did not exit within 5s`);
      }
    }
    if (fs.existsSync(discoveryFile) && !isPidAlive((readDiscovery(exe) || {}).pid || 0)) {
      try { fs.unlinkSync(discoveryFile); } catch {}
    }
  }

  const spawnArgs = Array.isArray(args.args) ? args.args.map(String) : [];
  const workingDir = args.working_dir || repoRoot;
  const env = { ...process.env, ...(args.env || {}), UMODEL_AUTOMATION: '1' };
  const child = spawn(exe, spawnArgs, {
    cwd: workingDir,
    env,
    stdio: ['ignore', 'pipe', 'pipe'],
    windowsHide: true,
  });
  state.child = child;
  state.childExe = exe;
  child.stdout.on('data', (chunk) => state.processLogs.append(chunk.toString()));
  child.stderr.on('data', (chunk) => state.processLogs.append(chunk.toString()));
  let spawnError = null;
  child.on('error', (error) => {
    spawnError = error;
    state.processLogs.append('spawn error: ' + error.message + '\n');
  });

  const deadline = Date.now() + 15000;
  let found = null;
  while (Date.now() < deadline) {
    if (spawnError) {
      throw new Error(`Failed to launch ${exe}: ${spawnError.message}`);
    }
    if (child.exitCode !== null || child.signalCode !== null) {
      const tail = state.processLogs.tail(50).join('\n');
      throw new Error(`UEViewer exited during startup (code=${child.exitCode}, signal=${child.signalCode}). Logs:\n${tail}`);
    }
    const candidate = readDiscovery(exe);
    if (candidate && candidate.pid === child.pid) {
      const checked = await tryState(candidate, 1000);
      if (checked) {
        found = candidate;
        break;
      }
    }
    await sleep(100);
  }
  if (!found) {
    try { child.kill(); } catch {}
    const tail = state.processLogs.tail(50).join('\n');
    throw new Error(`Timed out waiting for UEViewer automation endpoint from pid ${child.pid}. Logs:\n${tail}`);
  }
  return jsonText({ reused: false, pid: child.pid, exe, args: spawnArgs, warnings: [] });
}

async function handleAppQuit() {
  const { discovery, client } = requireClient();
  const existingChild = state.child;
  const childWasSpawned = existingChild && existingChild.pid === discovery.pid ? existingChild : null;
  await client.rpc('quit', {}, { timeoutMs: 5000 });
  if (childWasSpawned) {
    const exited = await waitForProcessExit(childWasSpawned, 5000);
    if (!exited) {
      try { childWasSpawned.kill(); } catch {}
    }
    if (state.child === childWasSpawned) state.child = null;
  }
  return jsonText({ ok: true });
}

async function readStateResult() {
  const { client } = requireClient();
  return await client.rpc('state', {}, { timeoutMs: 5000 });
}

async function handleGetState() {
  const result = await readStateResult();
  return jsonText(result);
}

async function handleWaitFor(args) {
  const timeoutMs = Number.isFinite(args.timeout_ms) ? Math.max(0, args.timeout_ms) : 30000;
  const intervalMs = Number.isFinite(args.interval_ms) ? Math.max(10, args.interval_ms) : 100;
  const deadline = Date.now() + timeoutMs;
  let lastState = null;
  let lastError = null;
  for (;;) {
    try {
      const current = await readStateResult();
      lastState = current;
      const modeOk = args.mode === undefined || current?.app?.mode === args.mode;
      const objectOk = args.viewer_object === undefined || Boolean(current?.viewer?.object_name) === Boolean(args.viewer_object);
      if (modeOk && objectOk) return jsonText(current);
    } catch (error) {
      lastError = error;
    }
    if (Date.now() >= deadline) {
      const detail = lastError ? lastError.message : JSON.stringify(lastState);
      throw new Error(`Timeout waiting for state (mode=${args.mode ?? '*'}, viewer_object=${args.viewer_object ?? '*'}): ${detail}`);
    }
    await sleep(Math.min(intervalMs, Math.max(1, deadline - Date.now())));
  }
}

async function handleGetLogs(args) {
  const tail = Number.isFinite(args.tail) ? Math.max(1, Math.floor(args.tail)) : 200;
  const clear = Boolean(args.clear);
  let appError = null;
  let appLines = null;
  try {
    const { client } = requireClient();
    const params = { tail };
    if (clear) params.clear = '1';
    const result = await client.rpc('logs', params, { timeoutMs: 5000 });
    appLines = Array.isArray(result?.lines) ? result.lines : [];
    if (clear) state.processLogs.clear();
  } catch (error) {
    appError = error;
  }
  const parts = [];
  if (appLines) {
    parts.push('App logs:' + (appLines.length ? '\n' + appLines.join('\n') : ' (empty)'));
  }
  const childTail = state.processLogs.tail(tail);
  if (childTail.length) {
    parts.push('Process logs:\n' + childTail.join('\n'));
  }
  if (!parts.length) {
    throw appError || new Error('No logs available (endpoint unreachable and no child process logs)');
  }
  return parts.join('\n\n');
}

async function handleClearLogs() {
  let appError = null;
  try {
    const { client } = requireClient();
    await client.rpc('logs', { clear: '1' }, { timeoutMs: 5000 });
  } catch (error) {
    appError = error;
  }
  state.processLogs.clear();
  if (appError && !tryResolveExe()) throw appError;
  return jsonText({ ok: true });
}

async function handleScreenshot(args) {
  const { client } = requireClient();
  const { width, height, rgba } = await client.screenshot();
  const png = encodePng(width, height, rgba, { bottomUp: true });
  let savedPath = null;
  if (args.save_path) {
    savedPath = path.resolve(String(args.save_path));
    fs.mkdirSync(path.dirname(savedPath), { recursive: true });
    fs.writeFileSync(savedPath, png);
  }
  const text = `Screenshot ${width}x${height}` + (savedPath ? ` saved to ${savedPath}` : '');
  return {
    content: [
      { type: 'text', text },
      { type: 'image', mimeType: 'image/png', data: png.toString('base64') },
    ],
  };
}

const handlers = {
  app_launch: handleAppLaunch,
  app_quit: handleAppQuit,
  get_state: handleGetState,
  wait_for: handleWaitFor,
  get_logs: handleGetLogs,
  clear_logs: handleClearLogs,
  screenshot: handleScreenshot,
};

function toolDefsForList() {
  return toolDefs().filter((def) => Object.prototype.hasOwnProperty.call(handlers, def.name));
}

function writeMessage(message) {
  process.stdout.write(JSON.stringify(message) + '\n');
}

function sendResult(id, result) {
  writeMessage({ jsonrpc: '2.0', id, result });
}

function sendError(id, code, message) {
  writeMessage({ jsonrpc: '2.0', id, error: { code, message } });
}

async function handleMessage(msg) {
  if (!msg || typeof msg !== 'object' || typeof msg.method !== 'string') {
    if (msg && msg.id !== undefined) sendError(msg.id, -32600, 'Invalid Request');
    return;
  }
  const { id, method, params } = msg;
  const isNotification = id === undefined || id === null;
  if (isNotification) {
    if (method === 'notifications/initialized' || method.startsWith('notifications/')) return;
    return;
  }
  if (method === 'initialize') {
    const protocolVersion = typeof params?.protocolVersion === 'string' ? params.protocolVersion : '2024-11-05';
    sendResult(id, {
      protocolVersion,
      capabilities: { tools: {} },
      serverInfo: { name: 'ueviewer-mcp', version: '0.1.0' },
    });
    return;
  }
  if (method === 'ping') {
    sendResult(id, {});
    return;
  }
  if (method === 'tools/list') {
    sendResult(id, { tools: toolDefsForList() });
    return;
  }
  if (method === 'tools/call') {
    const name = params?.name;
    const toolArgs = params?.arguments && typeof params.arguments === 'object' ? params.arguments : {};
    const handler = Object.prototype.hasOwnProperty.call(handlers, name) ? handlers[name] : null;
    if (!handler) {
      sendResult(id, errorResult(new Error(`Unknown tool: ${name}`)));
      return;
    }
    try {
      const result = await handler(toolArgs);
      sendResult(id, typeof result === 'string' ? { content: [{ type: 'text', text: result }] } : result);
    } catch (error) {
      sendResult(id, errorResult(error));
    }
    return;
  }
  sendError(id, -32601, `Method not found: ${method}`);
}

const rl = readline.createInterface({ input: process.stdin, crlfDelay: Infinity });
rl.on('line', (line) => {
  if (!line.trim()) return;
  let msg;
  try {
    msg = JSON.parse(line);
  } catch {
    sendError(null, -32700, 'Parse error');
    return;
  }
  handleMessage(msg).catch((error) => {
    process.stderr.write(`Internal MCP error: ${error && error.stack ? error.stack : error}\n`);
    if (msg && msg.id !== undefined && msg.id !== null) {
      sendError(msg.id, -32603, 'Internal error');
    }
  });
});
rl.on('close', () => {
  // Let the process exit naturally once stdin is closed; any spawned child remains independent.
  process.exitCode = 0;
});
