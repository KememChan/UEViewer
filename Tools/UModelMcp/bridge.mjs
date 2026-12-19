import fs from 'node:fs';
import path from 'node:path';

function encodeValue(value) {
  if (typeof value === 'boolean') return value ? '1' : '0';
  return String(value);
}

export function encodeForm(params) {
  const parts = [];
  for (const [key, value] of Object.entries(params || {})) {
    if (value === undefined || value === null) continue;
    parts.push(encodeURIComponent(key) + '=' + encodeURIComponent(encodeValue(value)));
  }
  return parts.join('&');
}

function decodePart(part) {
  try {
    return decodeURIComponent(part.replace(/\+/g, ' '));
  } catch {
    return part;
  }
}

// Duplicate keys use the last value (consistent with URLSearchParams/Object.fromEntries).
export function decodeForm(text) {
  const out = {};
  if (!text) return out;
  for (const piece of String(text).split('&')) {
    if (!piece) continue;
    const eq = piece.indexOf('=');
    const key = decodePart(eq >= 0 ? piece.slice(0, eq) : piece);
    const value = decodePart(eq >= 0 ? piece.slice(eq + 1) : '');
    out[key] = value;
  }
  return out;
}

export function discoveryPath(exePath) {
  return path.join(path.dirname(exePath), 'umodel-automation.json');
}

export function readDiscovery(exePath) {
  try {
    const parsed = JSON.parse(fs.readFileSync(discoveryPath(exePath), 'utf8'));
    if (!parsed || typeof parsed !== 'object') return null;
    if (!Number.isInteger(parsed.pid) || parsed.pid <= 0) return null;
    if (!Number.isInteger(parsed.port) || parsed.port < 1 || parsed.port > 65535) return null;
    if (typeof parsed.token !== 'string' || parsed.token.length === 0) return null;
    return {
      pid: parsed.pid,
      port: parsed.port,
      token: parsed.token,
      exe: typeof parsed.exe === 'string' ? parsed.exe : exePath,
      args: Array.isArray(parsed.args) ? parsed.args.map(String) : [],
      started: typeof parsed.started === 'number' ? parsed.started : 0,
    };
  } catch {
    return null;
  }
}

export function isPidAlive(pid) {
  if (!Number.isInteger(pid) || pid <= 0) return false;
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return error && error.code === 'EPERM';
  }
}

export function resolveExePath(explicit, env = process.env, repoRoot = process.cwd()) {
  const candidates = [
    explicit,
    env && env.UMODEL_EXE,
    path.join(repoRoot, 'umodel_64.exe'),
    path.join(repoRoot, 'dist', 'umodel_64.exe'),
  ];
  for (const candidate of candidates) {
    if (!candidate) continue;
    try {
      if (fs.statSync(candidate).isFile()) return candidate;
    } catch {
      // try next candidate
    }
  }
  throw new Error('UMODEL_EXE not found (checked explicit path, UMODEL_EXE, umodel_64.exe, dist/umodel_64.exe)');
}

export class LogRing {
  constructor(maxLines = 2000, maxBytes = 2 * 1024 * 1024) {
    this.maxLines = maxLines;
    this.maxBytes = maxBytes;
    this.lines = [];
    this.partial = '';
  }

  append(chunk) {
    if (chunk === undefined || chunk === null) return;
    const text = String(chunk);
    if (!text) return;
    let buffer = this.partial + text;
    const parts = buffer.split(/\r?\n/);
    this.partial = parts.pop() ?? '';
    for (const line of parts) this.lines.push(line);
    this._trim();
  }

  _allLines() {
    return this.partial ? [...this.lines, this.partial] : this.lines.slice();
  }

  _trim() {
    while (this.lines.length > this.maxLines) this.lines.shift();
    while (true) {
      const all = this._allLines();
      if (all.length > this.maxLines) {
        if (this.lines.length) this.lines.shift();
        else break;
        continue;
      }
      const total = all.reduce((sum, line) => sum + Buffer.byteLength(line, 'utf8') + 1, 0);
      if (total <= this.maxBytes) break;
      if (this.lines.length > 1 || (this.lines.length === 1 && !this.partial)) this.lines.shift();
      else if (this.partial) {
        const overflow = total - this.maxBytes;
        this.partial = this.partial.slice(Math.min(overflow, Math.max(0, this.partial.length - 1)));
      } else {
        break;
      }
    }
  }

  tail(count = 200) {
    const all = this._allLines();
    if (!Number.isFinite(count) || count <= 0) return [];
    return all.slice(-Math.floor(count));
  }

  text() {
    return this._allLines().join('\n');
  }

  clear() {
    this.lines = [];
    this.partial = '';
  }
}

export class BridgeClient {
  constructor({ port, token, host = '127.0.0.1', timeoutMs = 20000 }) {
    this.port = port;
    this.token = token;
    this.host = host;
    this.timeoutMs = timeoutMs;
  }

  async rpc(op, params = {}, { timeoutMs } = {}) {
    const body = encodeForm({ op, ...params });
    let response;
    try {
      response = await fetch(`http://${this.host}:${this.port}/rpc`, {
        method: 'POST',
        headers: {
          'Content-Type': 'application/x-www-form-urlencoded',
          'X-Umodel-Token': this.token,
          'Connection': 'close',
        },
        body,
        signal: AbortSignal.timeout(timeoutMs ?? this.timeoutMs),
      });
    } catch (error) {
      throw new Error(`RPC ${op} failed: ${error && error.message ? error.message : error}`);
    }
    let payload;
    const text = await response.text();
    try {
      payload = JSON.parse(text);
    } catch {
      throw new Error(`RPC ${op} failed HTTP ${response.status}: invalid JSON: ${JSON.stringify(text.slice(0, 200))}`);
    }
    if (!response.ok) {
      throw new Error(`RPC ${op} failed HTTP ${response.status}: ${payload && payload.error ? payload.error : text}`);
    }
    if (!payload || payload.ok !== true) {
      throw new Error(`RPC ${op} failed: ${payload && payload.error ? payload.error : 'unknown error'}`);
    }
    return payload.result;
  }

  async screenshot() {
    const result = await this.rpc('screenshot', {}, { timeoutMs: Math.max(this.timeoutMs, 20000) });
    if (!result || !Number.isInteger(result.width) || !Number.isInteger(result.height) || typeof result.pixels_base64 !== 'string') {
      throw new Error('screenshot response missing width/height/pixels_base64');
    }
    const rgba = Buffer.from(result.pixels_base64, 'base64');
    if (rgba.length !== result.width * result.height * 4) {
      throw new Error(`screenshot pixel size mismatch: got ${rgba.length}, expected ${result.width * result.height * 4}`);
    }
    return { width: result.width, height: result.height, rgba };
  }
}
