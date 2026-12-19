import { spawn } from 'node:child_process';
import path from 'node:path';
import readline from 'node:readline';

const repoRoot = path.resolve(import.meta.dirname, '..', '..', '..');
const serverPath = path.resolve(import.meta.dirname, '..', 'server.mjs');

export class McpSession {
  constructor({ env = {}, cwd = repoRoot } = {}) {
    this.env = env;
    this.cwd = cwd;
    this.child = null;
    this.nextId = 1;
    this.pending = new Map();
    this.unmatched = [];
    this.stdoutLines = [];
    this.stderr = '';
    this.waiters = [];
  }

  async start() {
    this.child = spawn(process.execPath, [serverPath], {
      cwd: this.cwd,
      env: { ...process.env, ...this.env },
      stdio: ['pipe', 'pipe', 'pipe'],
      windowsHide: true,
    });
    const rl = readline.createInterface({ input: this.child.stdout });
    rl.on('line', (line) => {
      this.stdoutLines.push(line);
      if (!line.trim()) return;
      let msg;
      try {
        msg = JSON.parse(line);
      } catch (error) {
        this.unmatched.push({ parseError: String(error), line });
        return;
      }
      if (msg && msg.id !== undefined && msg.id !== null && this.pending.has(msg.id)) {
        const { resolve, reject } = this.pending.get(msg.id);
        this.pending.delete(msg.id);
        if (msg.error) {
          reject(Object.assign(new Error(msg.error.message || 'RPC error'), { rpcError: msg.error }));
        } else {
          resolve(msg.result);
        }
      } else {
        this.unmatched.push(msg);
      }
      this._notifyWaiters();
    });
    this.child.stderr.on('data', (chunk) => { this.stderr += chunk.toString(); });
    this.exitInfo = new Promise((resolve) => {
      this.child.on('exit', (code, signal) => {
        for (const { reject } of this.pending.values()) {
          reject(new Error(`MCP server exited code=${code} signal=${signal}; stderr=${this.stderr.slice(-1000)}`));
        }
        this.pending.clear();
        this._notifyWaiters();
        resolve({ code, signal });
      });
    });
    this.child.on('error', (error) => {
      this.stderr += 'spawn error: ' + error.message;
    });
    await this.request('initialize', {
      protocolVersion: '2024-11-05',
      capabilities: {},
      clientInfo: { name: 'test-client', version: '0.1.0' },
    });
    await this.notify('notifications/initialized', {});
  }

  _notifyWaiters() {
    const waiters = this.waiters;
    this.waiters = [];
    for (const waiter of waiters) waiter();
  }

  async request(method, params = {}, timeoutMs = 15000) {
    if (!this.child) throw new Error('McpSession not started');
    const id = this.nextId++;
    const message = { jsonrpc: '2.0', id, method, params };
    return await new Promise((resolve, reject) => {
      const timeout = setTimeout(() => {
        if (this.pending.has(id)) {
          this.pending.delete(id);
          reject(new Error(`MCP request timed out: ${method}; stderr=${this.stderr.slice(-1000)}`));
        }
      }, timeoutMs);
      timeout.unref?.();
      this.pending.set(id, {
        resolve: (value) => { clearTimeout(timeout); resolve(value); },
        reject: (error) => { clearTimeout(timeout); reject(error); },
      });
      this.child.stdin.write(JSON.stringify(message) + '\n');
    });
  }

  async notify(method, params = {}) {
    if (!this.child) throw new Error('McpSession not started');
    this.child.stdin.write(JSON.stringify({ jsonrpc: '2.0', method, params }) + '\n');
  }

  sendRaw(line) {
    if (!this.child) throw new Error('McpSession not started');
    this.child.stdin.write(line + '\n');
  }

  async waitForMessage(predicate, timeoutMs = 3000) {
    const start = Date.now();
    while (true) {
      const index = this.unmatched.findIndex(predicate);
      if (index >= 0) return this.unmatched.splice(index, 1)[0];
      if (Date.now() - start > timeoutMs) {
        throw new Error('timed out waiting for MCP message; unmatched=' + JSON.stringify(this.unmatched) + ' stderr=' + this.stderr.slice(-500));
      }
      await new Promise((resolve) => {
        this.waiters.push(resolve);
        setTimeout(resolve, 50);
      });
    }
  }

  async callTool(name, args = {}, timeoutMs = 15000) {
    return await this.request('tools/call', { name, arguments: args }, timeoutMs);
  }

  async close() {
    if (!this.child) return;
    const child = this.child;
    this.child = null;
    try { child.stdin.end(); } catch {}
    await Promise.race([this.exitInfo, new Promise((resolve) => setTimeout(resolve, 1500))]);
    if (child.exitCode === null && child.signalCode === null) {
      try { child.kill(); } catch {}
    }
  }
}
