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
  checkAllowed(args, ['exe_path', 'args', 'env', 'working_dir', 'force_new'], 'app_launch');
  if (args.exe_path !== undefined && typeof args.exe_path !== 'string') fail('Field exe_path must be a string');
  if (args.args !== undefined) {
    if (!Array.isArray(args.args) || args.args.some((item) => typeof item !== 'string')) fail('Field args must be an array of strings');
  }
  if (args.env !== undefined) {
    if (!args.env || typeof args.env !== 'object' || Array.isArray(args.env)) fail('Field env must be an object of strings');
    for (const value of Object.values(args.env)) {
      if (typeof value !== 'string') fail('Field env values must be strings');
    }
  }
  if (args.working_dir !== undefined && typeof args.working_dir !== 'string') fail('Field working_dir must be a string');
  if (args.force_new !== undefined && typeof args.force_new !== 'boolean') fail('Field force_new must be a boolean');

  const exe = resolveCurrentExe(args.exe_path || null);
  const discoveryFile = discoveryPath(exe);
  const warnings = [];
  let discovery = liveDiscovery(exe);
  if (discovery) {
    const currentState = await tryState(discovery, 6000);
    if (currentState) {
      if (!args.force_new) {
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
      // force_new: ask the existing healthy instance to quit; if it does not,
      // warn and launch anyway (last-started instance owns discovery).
      let quitSent = false;
      try {
        await clientFor(discovery).rpc('quit', {}, { timeoutMs: 7000 });
        quitSent = true;
      } catch (error) {
        warnings.push(`Failed to quit existing UEViewer instance pid ${discovery.pid} (${error.message}); launching a new instance anyway`);
      }
      if (quitSent) {
        const deadline = Date.now() + 5000;
        while (Date.now() < deadline) {
          if (!fs.existsSync(discoveryFile) || !isPidAlive(discovery.pid)) break;
          await sleep(100);
        }
        if (isPidAlive(discovery.pid)) {
          const still = readDiscovery(exe);
          if (still && still.pid === discovery.pid) {
            warnings.push(`Existing UEViewer instance pid ${discovery.pid} did not exit within 5s; launching a new instance anyway`);
          }
        }
        if (fs.existsSync(discoveryFile) && !isPidAlive((readDiscovery(exe) || {}).pid || 0)) {
          try { fs.unlinkSync(discoveryFile); } catch {}
        }
      }
    } else if (args.force_new) {
      warnings.push(`Existing automation endpoint pid ${discovery.pid} did not respond; launching a new instance without quitting it`);
    } else {
      warnings.push(`Existing automation endpoint pid ${discovery.pid} did not respond; launching a new instance`);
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
  return jsonText({ reused: false, pid: child.pid, exe, args: spawnArgs, warnings });
}
async function handleAppQuit(args) {
  checkAllowed(args, [], 'app_quit');
  const { discovery, client } = requireClient();
  const existingChild = state.child;
  const childWasSpawned = existingChild && existingChild.pid === discovery.pid ? existingChild : null;
  await client.rpc('quit', {}, { timeoutMs: 7000 });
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
  return await client.rpc('state', {}, { timeoutMs: 7000 });
}

async function handleGetState(args) {
  checkAllowed(args, [], 'get_state');
  const result = await readStateResult();
  return jsonText(result);
}

async function handleWaitFor(args) {
  checkAllowed(args, ['mode', 'viewer_object', 'timeout_ms', 'interval_ms'], 'wait_for');
  if (args.mode !== undefined && typeof args.mode !== 'string') fail('Field mode must be a string');
  if (args.viewer_object !== undefined && typeof args.viewer_object !== 'boolean') fail('Field viewer_object must be a boolean');
  const timeoutMs = numberArg(args, 'timeout_ms', { min: 0 }) ?? 30000;
  const intervalMs = Math.max(10, numberArg(args, 'interval_ms', { min: 0 }) ?? 100);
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
  checkAllowed(args, ['tail', 'clear'], 'get_logs');
  if (args.tail !== undefined && (typeof args.tail !== 'number' || !Number.isFinite(args.tail) || args.tail < 1)) fail('Field tail must be a finite number >= 1');
  if (args.clear !== undefined && typeof args.clear !== 'boolean') fail('Field clear must be a boolean');
  const tail = args.tail !== undefined ? Math.max(1, Math.floor(args.tail)) : 200;
  const clear = Boolean(args.clear);
  let appError = null;
  let appLines = null;
  try {
    const { client } = requireClient();
    const params = { tail };
    if (clear) params.clear = '1';
    const result = await client.rpc('logs', params, { timeoutMs: 7000 });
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

async function handleClearLogs(args) {
  checkAllowed(args, [], 'clear_logs');
  let appError = null;
  try {
    const { client } = requireClient();
    await client.rpc('logs', { clear: '1' }, { timeoutMs: 7000 });
  } catch (error) {
    appError = error;
  }
  state.processLogs.clear();
  if (appError && !tryResolveExe()) throw appError;
  return jsonText({ ok: true });
}

async function handleScreenshot(args) {
  checkAllowed(args, ['save_path'], 'screenshot');
  if (args.save_path !== undefined && typeof args.save_path !== 'string') fail('Field save_path must be a string');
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

function fail(message) {
  throw new Error(message);
}

function checkAllowed(args, allowed, toolName) {
  const extra = Object.keys(args).filter((key) => key !== 'action' && !allowed.includes(key));
  if (extra.length) fail(`Unknown field(s) for ${toolName}: ${extra.join(', ')}`);
}

function numberArg(args, key, { required = false, integer = false, min = -Infinity, max = Infinity } = {}) {
  const value = args[key];
  if (value === undefined) {
    if (required) fail(`Missing required number field: ${key}`);
    return undefined;
  }
  if (typeof value !== 'number' || !Number.isFinite(value)) fail(`Field ${key} must be a finite number`);
  if (integer && !Number.isInteger(value)) fail(`Field ${key} must be an integer`);
  if (value < min || value > max) fail(`Field ${key} out of range (${min}..${max})`);
  return value;
}

function stringArg(args, key, { required = false, nonEmpty = false, enumValues = null } = {}) {
  const value = args[key];
  if (value === undefined) {
    if (required) fail(`Missing required string field: ${key}`);
    return undefined;
  }
  if (typeof value !== 'string') fail(`Field ${key} must be a string`);
  if (nonEmpty && value.length === 0) fail(`Field ${key} must not be empty`);
  if (enumValues && !enumValues.includes(value)) fail(`Field ${key} must be one of: ${enumValues.join(', ')}`);
  return value;
}

function boolArg(args, key, { required = false } = {}) {
  const value = args[key];
  if (value === undefined) {
    if (required) fail(`Missing required boolean field: ${key}`);
    return undefined;
  }
  if (typeof value !== 'boolean') fail(`Field ${key} must be a boolean`);
  return value ? '1' : '0';
}

function modsArg(args, key) {
  const value = args[key];
  if (value === undefined) return undefined;
  if (!Array.isArray(value) || value.some((item) => typeof item !== 'string')) {
    fail(`Field ${key} must be an array of strings`);
  }
  return value.join(',');
}

const BUTTONS = ['left', 'right', 'middle'];
const FORMATS = ['psk', 'md5', 'gltf', 'uemodel'];
const TEXTURE_FORMATS = ['tga', 'tga_uncomp', 'png'];
const INSPECTOR_TABS = ['view', 'mesh', 'shading', 'materials', 'stats', 'weapons'];

function stringOrNumberArg(args, key, { required = false } = {}) {
  const value = args[key];
  if (value === undefined) {
    if (required) fail(`Missing required field: ${key}`);
    return undefined;
  }
  if (typeof value === 'number') {
    if (!Number.isFinite(value)) fail(`Field ${key} must be a finite number or string`);
    return String(value);
  }
  if (typeof value === 'string') return value;
  fail(`Field ${key} must be a string or number`);
}

function enumOrIntArg(args, key, names, min, max, { required = false } = {}) {
  const value = args[key];
  if (value === undefined) {
    if (required) fail(`Missing required field: ${key}`);
    return undefined;
  }
  if (typeof value === 'number') {
    if (!Number.isInteger(value) || value < min || value > max) fail(`Field ${key} integer out of range (${min}..${max})`);
    return String(value);
  }
  if (typeof value === 'string') {
    if (!names.includes(value)) fail(`Field ${key} must be one of: ${names.join(', ')}`);
    return value;
  }
  fail(`Field ${key} must be a string or integer`);
}

async function callRpc(op, params, options) {
  const { client } = requireClient();
  return await client.rpc(op, params, options);
}

function fieldSpec(kind, options = {}) {
  return { kind, ...options };
}

function validateFields(args, fields, toolName) {
  const allowed = Object.keys(fields);
  checkAllowed(args, allowed, toolName);
  const params = {};
  for (const [key, spec] of Object.entries(fields)) {
    const opts = { required: Boolean(spec.required), integer: Boolean(spec.integer), min: spec.min, max: spec.max, nonEmpty: Boolean(spec.nonEmpty), enumValues: spec.enumValues };
    let value;
    switch (spec.kind) {
      case 'number': value = numberArg(args, key, opts); break;
      case 'string': value = stringArg(args, key, opts); break;
      case 'bool': value = boolArg(args, key, opts); break;
      case 'mods': value = modsArg(args, key); break;
      case 'stringOrNumber': value = stringOrNumberArg(args, key, opts); break;
      case 'enumOrInt': value = enumOrIntArg(args, key, spec.names, spec.min, spec.max, opts); break;
      default: fail(`Internal error: unknown field kind ${spec.kind}`);
    }
    if (value !== undefined) params[key] = value;
  }
  return params;
}

async function handleMouseMove(args) {
  const params = validateFields(args, {
    x: fieldSpec('number', { required: true }),
    y: fieldSpec('number', { required: true }),
  }, 'mouse_move');
  return jsonText(await callRpc('mouse_move', params));
}

async function handleClick(args) {
  const params = validateFields(args, {
    x: fieldSpec('number', { required: true }),
    y: fieldSpec('number', { required: true }),
    button: fieldSpec('string', { enumValues: BUTTONS }),
    clicks: fieldSpec('number', { integer: true, min: 1, max: 3 }),
    mods: fieldSpec('mods'),
  }, 'click');
  params.button = params.button ?? 'left';
  params.clicks = params.clicks ?? 1;
  return jsonText(await callRpc('click', params));
}

async function handleDrag(args) {
  const params = validateFields(args, {
    x1: fieldSpec('number', { required: true }),
    y1: fieldSpec('number', { required: true }),
    x2: fieldSpec('number', { required: true }),
    y2: fieldSpec('number', { required: true }),
    button: fieldSpec('string', { enumValues: BUTTONS }),
    steps: fieldSpec('number', { integer: true, min: 1, max: 200 }),
    mods: fieldSpec('mods'),
  }, 'drag');
  params.button = params.button ?? 'left';
  params.steps = params.steps ?? 8;
  return jsonText(await callRpc('drag', params));
}

async function handleScroll(args) {
  const params = validateFields(args, {
    x: fieldSpec('number', { required: true }),
    y: fieldSpec('number', { required: true }),
    dy: fieldSpec('number', { required: true }),
    dx: fieldSpec('number'),
  }, 'scroll');
  params.dx = params.dx ?? 0;
  return jsonText(await callRpc('scroll', params));
}

async function handleTypeText(args) {
  const params = validateFields(args, {
    text: fieldSpec('string', { required: true }),
  }, 'type_text');
  return jsonText(await callRpc('type_text', params));
}

async function handleKey(args) {
  const params = validateFields(args, {
    combo: fieldSpec('string', { required: true, nonEmpty: true }),
  }, 'key');
  return jsonText(await callRpc('key', params));
}

async function handleAppKey(args) {
  const params = validateFields(args, {
    combo: fieldSpec('string', { required: true, nonEmpty: true }),
  }, 'app_key');
  return jsonText(await callRpc('app_key', params));
}

const STARTUP_FLAG_FIELDS = ['override', 'skeletal', 'animation', 'static', 'vert', 'texture', 'morph', 'lightmap', 'sound', 'scaleform', 'facefx'];

async function handleStartup(args) {
  const action = stringArg(args, 'action', { required: true, enumValues: ['set', 'confirm', 'cancel', 'select_saved'] });
  if (action === 'select_saved') {
    const params = validateFields(args, {
      path: fieldSpec('string', { nonEmpty: true }),
      index: fieldSpec('number', { integer: true, min: 0 }),
    }, 'startup');
    if (('path' in params) === ('index' in params)) {
      fail('startup select_saved requires exactly one of path or index');
    }
    params.action = action;
    return jsonText(await callRpc('startup', params));
  }
  if (action !== 'set') {
    checkAllowed(args, [], 'startup');
    return jsonText(await callRpc('startup', { action }));
  }
  const fields = {
    path: fieldSpec('string'),
    game_tag: fieldSpec('string', { nonEmpty: true }),
    game_override: fieldSpec('number', { integer: true, min: 0, max: 2147483647 }),
    aes_url: fieldSpec('string'),
    platform: fieldSpec('stringOrNumber'),
    compression: fieldSpec('stringOrNumber'),
  };
  for (const flag of STARTUP_FLAG_FIELDS) fields[flag] = fieldSpec('bool');
  const params = validateFields(args, fields, 'startup');
  params.action = action;
  return jsonText(await callRpc('startup', params));
}

const PACKAGE_BROWSER_FIELDS = {
  open_browser: { append: fieldSpec('bool') },
  open: {},
  append: {},
  export: {},
  cancel: {},
  set_filter: { text: fieldSpec('string', { required: true }) },
  set_folder_filter: { text: fieldSpec('string', { required: true }) },
  select_folder: { path: fieldSpec('string', { required: true }) },
  select_package: { name: fieldSpec('string', { required: true, nonEmpty: true }) },
  add_selection: { name: fieldSpec('string', { required: true, nonEmpty: true }) },
  clear_selection: {},
  select_all: {},
  set_flat_view: { value: fieldSpec('bool', { required: true }) },
  set_include_subfolders: { value: fieldSpec('bool', { required: true }) },
  set_sort: { column: fieldSpec('number', { required: true, integer: true, min: 0, max: 5 }), ascending: fieldSpec('bool', { required: true }) },
  scan: { force: fieldSpec('bool') },
  cancel_scan: {},
};

async function handlePackageBrowser(args) {
  const action = stringArg(args, 'action', { required: true, enumValues: Object.keys(PACKAGE_BROWSER_FIELDS) });
  const fields = PACKAGE_BROWSER_FIELDS[action];
  if (action === 'open_browser') {
    const params = validateFields(args, fields, 'package_browser');
    return jsonText(await callRpc('open_package_browser', params));
  }
  const params = validateFields(args, fields, 'package_browser');
  params.action = action;
  return jsonText(await callRpc('package_browser', params));
}

const VIEWER_ACTIONS = {
  next_model: {},
  prev_model: {},
  camera_set: { yaw: fieldSpec('number'), pitch: fieldSpec('number'), roll: fieldSpec('number'), distance: fieldSpec('number') },
  camera_orbit: { yaw_delta: fieldSpec('number', { required: true }), pitch_delta: fieldSpec('number', { required: true }) },
  camera_zoom: { delta: fieldSpec('number', { required: true }) },
  camera_pan: { dx: fieldSpec('number', { required: true }), dy: fieldSpec('number', { required: true }) },
  camera_focus: {},
  camera_reset: {},
  camera_set_mode: { mode: fieldSpec('enumOrInt', { required: true, names: ['free', 'orbit'], min: 0, max: 1 }) },
  camera_set_fov: { fov: fieldSpec('number', { required: true, min: 10, max: 120 }) },
  light_set: { mode: fieldSpec('enumOrInt', { names: ['unlit', 'studio', 'sunlight', 'headlamp'], min: 0, max: 3 }), intensity: fieldSpec('number', { min: 0, max: 3 }), yaw: fieldSpec('number', { min: 0, max: 360 }), pitch: fieldSpec('number', { min: -85, max: 85 }) },
  light_reset: {},
  set_wireframe: { value: fieldSpec('bool', { required: true }) },
  toggle_wireframe: {},
  toggle_normals: {},
  toggle_vertex_colors: {},
  toggle_material_ids: {},
  toggle_bone_labels: {},
  toggle_sockets: {},
  cycle_skeleton: {},
  set_skeleton: { mode: fieldSpec('enumOrInt', { required: true, names: ['mesh', 'mesh_skel', 'skel'], min: 0, max: 2 }) },
  toggle_influences: {},
  cycle_lod: {},
  set_lod: { index: fieldSpec('number', { required: true, integer: true, min: 0 }) },
  cycle_uv: {},
  set_uv: { index: fieldSpec('number', { required: true, integer: true, min: 0 }) },
  set_mesh_layout: { mode: fieldSpec('enumOrInt', { required: true, names: ['multipart', 'side_by_side'], min: 0, max: 1 }), spacing: fieldSpec('number', { min: 20, max: 500 }) },
  anim_select: { index: fieldSpec('number', { integer: true, min: 0 }), name: fieldSpec('string', { nonEmpty: true }) },
  anim_play: { loop: fieldSpec('bool'), speed: fieldSpec('number', { min: 0.01, max: 10 }) },
  anim_pause: {},
  anim_toggle: {},
  anim_set_frame: { frame: fieldSpec('number', { required: true, min: 0 }) },
  anim_step: { delta: fieldSpec('number', { required: true }) },
  anim_set_speed: { speed: fieldSpec('number', { required: true, min: 0.01, max: 10 }) },
  anim_set_loop: { value: fieldSpec('bool', { required: true }) },
  anim_cycle: { delta: fieldSpec('number', { required: true }) },
  anim_export: { index: fieldSpec('number', { required: true, integer: true, min: 0 }) },
  viewer_ui_set_visible: { value: fieldSpec('bool', { required: true }) },
  inspector_set_visible: { value: fieldSpec('bool', { required: true }) },
  inspector_set_tab: { tab: fieldSpec('enumOrInt', { required: true, names: INSPECTOR_TABS, min: 0, max: 5 }) },
  anim_panel_set_visible: { value: fieldSpec('bool', { required: true }) },
  anim_panel_set_expanded: { value: fieldSpec('bool', { required: true }) },
  anim_filter_set: { text: fieldSpec('string', { required: true }) },
  anim_filter_type_set: { type: fieldSpec('number', { required: true, integer: true, min: 0, max: 2 }) },
  fps_hud_set: { value: fieldSpec('bool', { required: true }) },
  export: { format: fieldSpec('string', { required: true, enumValues: FORMATS }), out_dir: fieldSpec('string') },
};

async function handleViewer(args) {
  const action = stringArg(args, 'action', { required: true, enumValues: Object.keys(VIEWER_ACTIONS) });
  const fields = VIEWER_ACTIONS[action];
  const params = validateFields(args, fields, 'viewer');
  params.action = action;
  if (action === 'camera_set' && Object.keys(params).length === 1) {
    fail('viewer camera_set requires at least one of yaw, pitch, roll, distance');
  }
  if (action === 'light_set' && Object.keys(params).length === 1) {
    fail('viewer light_set requires at least one of mode, intensity, yaw, pitch');
  }
  if (action === 'anim_select' && params.index === undefined && params.name === undefined) {
    fail('viewer anim_select requires index or name');
  }
  const options = action === 'export' ? { timeoutMs: 310000 } : undefined;
  return jsonText(await callRpc('viewer', params, options));
}

const SETTINGS_FIELDS = {
  export_path: fieldSpec('string'),
  dds: fieldSpec('bool'),
  skel_format: fieldSpec('enumOrInt', { names: FORMATS, min: 0, max: 3 }),
  static_format: fieldSpec('enumOrInt', { names: FORMATS, min: 0, max: 3 }),
  texture_format: fieldSpec('enumOrInt', { names: TEXTURE_FORMATS, min: 0, max: 2 }),
  mesh_lods: fieldSpec('bool'),
  uncooked: fieldSpec('bool'),
  groups: fieldSpec('bool'),
  no_overwrite: fieldSpec('bool'),
  materials: fieldSpec('bool'),
  mesh_only: fieldSpec('bool'),
  flat_export: fieldSpec('bool'),
  compress_uemodel: fieldSpec('bool'),
  save_path: fieldSpec('string'),
  keep_structure: fieldSpec('bool'),
};

async function handleSettings(args) {
  const action = stringArg(args, 'action', { required: true, enumValues: ['open', 'set', 'confirm', 'cancel'] });
  if (action === 'open') {
    checkAllowed(args, [], 'settings');
    return jsonText(await callRpc('open_settings', {}));
  }
  if (action === 'set') {
    const params = validateFields(args, SETTINGS_FIELDS, 'settings');
    params.action = action;
    return jsonText(await callRpc('settings', params));
  }
  checkAllowed(args, [], 'settings');
  return jsonText(await callRpc('settings', { action }));
}

function extraToolDefs() {
  const num = (description) => ({ type: 'number', description });
  const str = (description) => ({ type: 'string', description });
  const bool = (description) => ({ type: 'boolean', description });
  return [
    { name: 'mouse_move', description: 'Move the synthetic ImGui pointer (never moves the real OS mouse).', inputSchema: { type: 'object', properties: { x: num('Window logical X'), y: num('Window logical Y') }, required: ['x', 'y'], additionalProperties: false } },
    { name: 'click', description: 'Click an ImGui control using synthetic ImGui events; does not move the real mouse or focus the window.', inputSchema: { type: 'object', properties: { x: num('Logical X'), y: num('Logical Y'), button: { type: 'string', enum: BUTTONS }, clicks: { type: 'integer', minimum: 1, maximum: 3 }, mods: { type: 'array', items: { type: 'string' } } }, required: ['x', 'y'], additionalProperties: false } },
    { name: 'drag', description: 'Drag the synthetic ImGui pointer across frames (no OS mouse capture).', inputSchema: { type: 'object', properties: { x1: num('Start X'), y1: num('Start Y'), x2: num('End X'), y2: num('End Y'), button: { type: 'string', enum: BUTTONS }, steps: { type: 'integer', minimum: 1, maximum: 200 }, mods: { type: 'array', items: { type: 'string' } } }, required: ['x1', 'y1', 'x2', 'y2'], additionalProperties: false } },
    { name: 'scroll', description: 'Send a mouse wheel event at a logical position.', inputSchema: { type: 'object', properties: { x: num('Logical X'), y: num('Logical Y'), dy: num('Wheel delta Y'), dx: num('Wheel delta X') }, required: ['x', 'y', 'dy'], additionalProperties: false } },
    { name: 'type_text', description: 'Type UTF-8 text into the focused ImGui text field.', inputSchema: { type: 'object', properties: { text: str('Text to type') }, required: ['text'], additionalProperties: false } },
    { name: 'key', description: 'Send a synthetic ImGui key/combo such as enter, escape, tab, ctrl+a (does not use OS keyboard input).', inputSchema: { type: 'object', properties: { combo: str('Key combo') }, required: ['combo'], additionalProperties: false } },
    { name: 'app_key', description: 'Invoke an application/viewer shortcut (e.g. w, n, f, r, ctrl+l) through the app key handler without OS input.', inputSchema: { type: 'object', properties: { combo: str('Shortcut combo') }, required: ['combo'], additionalProperties: false } },
    { name: 'startup', description: 'Read/modify the Startup Options dialog (action set|confirm|cancel|select_saved). Returns path, detected/selected game, AES URL and saved_directories. select_saved takes exactly one of path or index.', inputSchema: { type: 'object', properties: { action: { type: 'string', enum: ['set', 'confirm', 'cancel', 'select_saved'] }, path: str('Game installation path (or saved directory path for select_saved)'), index: { type: 'integer', minimum: 0, description: 'Saved directory index for select_saved' }, game_tag: str('Game tag (e.g. sp)'), game_override: { type: 'integer', minimum: 0, maximum: 2147483647 }, aes_url: str('AES key JSON URL or local file'), override: bool('Override auto-detected game'), skeletal: bool('Use skeletal meshes'), animation: bool('Use animations'), static: bool('Use static meshes'), vert: bool('Use vertex meshes'), texture: bool('Use textures'), morph: bool('Use morph targets'), lightmap: bool('Use lightmap textures'), sound: bool('Use sound'), scaleform: bool('Use ScaleForm'), facefx: bool('Use FaceFX'), platform: { type: ['string', 'number'] }, compression: { type: ['string', 'number'] } }, required: ['action'], additionalProperties: false } },
    { name: 'package_browser', description: 'Inspect or drive the Package Browser dialog (open_browser|open|append|export|cancel|set_filter|set_folder_filter|select_folder|select_package|add_selection|clear_selection|select_all|set_flat_view|set_include_subfolders|set_sort|scan|cancel_scan).', inputSchema: { type: 'object', properties: { action: { type: 'string', enum: Object.keys(PACKAGE_BROWSER_FIELDS) }, append: bool('Append mode for open_browser'), text: str('Filter text'), path: str('Folder path'), name: str('Package name or path fragment'), value: bool('Boolean value'), column: { type: 'integer', minimum: 0, maximum: 5 }, ascending: bool('Sort ascending'), force: bool('Force rescan') }, required: ['action'], additionalProperties: false } },
    { name: 'viewer', description: 'Drive the 3D viewer: model navigation, camera, lighting, display toggles, animations, ViewerUI panels and export (action enum).', inputSchema: { type: 'object', properties: { action: { type: 'string', enum: Object.keys(VIEWER_ACTIONS) }, yaw: num('Yaw'), pitch: num('Pitch'), roll: num('Roll'), distance: num('Camera distance'), yaw_delta: num('Yaw delta'), pitch_delta: num('Pitch delta'), delta: num('Delta'), dx: num('Pan X'), dy: num('Pan Y'), mode: { type: ['string', 'number'] }, fov: num('Field of view'), intensity: num('Light intensity'), value: bool('Boolean value'), index: { type: 'integer', minimum: 0 }, name: str('Animation name'), loop: bool('Loop animation'), speed: num('Animation speed'), frame: num('Animation frame'), tab: { type: ['string', 'number'] }, text: str('Animation filter text'), type: { type: 'integer', minimum: 0, maximum: 2 }, format: { type: 'string', enum: FORMATS }, out_dir: str('Export directory'), spacing: num('Model spacing') }, required: ['action'], additionalProperties: false } },
    { name: 'settings', description: 'Drive the Options dialog (open|set|confirm|cancel); supports export/save fields.', inputSchema: { type: 'object', properties: { action: { type: 'string', enum: ['open', 'set', 'confirm', 'cancel'] }, export_path: str('Export directory'), dds: bool('Export DDS textures'), skel_format: { type: ['string', 'number'] }, static_format: { type: ['string', 'number'] }, texture_format: { type: ['string', 'number'] }, mesh_lods: bool('Export all LODs'), uncooked: bool('Save uncooked'), groups: bool('Save groups'), no_overwrite: bool('Do not overwrite files'), materials: bool('Export materials'), mesh_only: bool('Mesh only'), flat_export: bool('Put all exported assets in one folder'), compress_uemodel: bool('Compress UEModel'), save_path: str('Save directory'), keep_structure: bool('Keep directory structure') }, required: ['action'], additionalProperties: false } },
  ];
}

const handlers = {
  app_launch: handleAppLaunch,
  app_quit: handleAppQuit,
  get_state: handleGetState,
  wait_for: handleWaitFor,
  get_logs: handleGetLogs,
  clear_logs: handleClearLogs,
  screenshot: handleScreenshot,
  mouse_move: handleMouseMove,
  click: handleClick,
  drag: handleDrag,
  scroll: handleScroll,
  type_text: handleTypeText,
  key: handleKey,
  app_key: handleAppKey,
  startup: handleStartup,
  package_browser: handlePackageBrowser,
  viewer: handleViewer,
  settings: handleSettings,
};

function toolDefsForList() {
  return [...toolDefs(), ...extraToolDefs()].filter((def) => Object.prototype.hasOwnProperty.call(handlers, def.name));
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
    const rawArgs = params?.arguments === undefined || params?.arguments === null ? {} : params.arguments;
    if (typeof rawArgs !== 'object' || Array.isArray(rawArgs)) {
      sendResult(id, errorResult(new Error('Tool arguments must be an object')));
      return;
    }
    const toolArgs = rawArgs;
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
let dispatch = Promise.resolve();
rl.on('line', (line) => {
  if (!line.trim()) return;
  let msg;
  try {
    msg = JSON.parse(line);
  } catch {
    sendError(null, -32700, 'Parse error');
    return;
  }
  dispatch = dispatch.then(() => handleMessage(msg)).catch((error) => {
    process.stderr.write(`Internal MCP error: ${error && error.stack ? error.stack : error}\n`);
    if (msg && msg.id !== undefined && msg.id !== null) {
      sendError(msg.id, -32603, 'Internal error');
    }
  });
});
rl.on('close', () => {
  // Exit explicitly so a spawned app's stdio pipes cannot keep this server process alive.
  process.exit(0);
});
