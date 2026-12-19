import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import zlib from 'node:zlib';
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
const PNG_SIG = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

function toolText(result) {
  if (result.isError) throw new Error('Tool error: ' + result.content.map((c) => c.text).join('\n'));
  return result.content.filter((c) => c.type === 'text').map((c) => c.text).join('\n');
}

function parsePng(png) {
  if (!png.subarray(0, 8).equals(PNG_SIG)) throw new Error('bad PNG signature');
  let offset = 8;
  let width = 0, height = 0;
  const idat = [];
  while (offset + 12 <= png.length) {
    const len = png.readUInt32BE(offset);
    const type = png.toString('ascii', offset + 4, offset + 8);
    const data = png.subarray(offset + 8, offset + 8 + len);
    if (type === 'IHDR') {
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      if (data[8] !== 8 || data[9] !== 6) throw new Error('unexpected PNG format');
    } else if (type === 'IDAT') {
      idat.push(data);
    }
    offset += 12 + len;
  }
  return { width, height, raw: zlib.inflateSync(Buffer.concat(idat)) };
}

const session = new McpSession({ env: { UMODEL_EXE: exe }, cwd: repoRoot });
let tempDir = null;
try {
  await session.start();
  const launch = JSON.parse(toolText(await session.callTool('app_launch', {})));
  if (launch.reused !== false) throw new Error('expected fresh launch: ' + JSON.stringify(launch));
  const state = JSON.parse(toolText(await session.callTool('get_state', {})));
  const w = state.app.width, h = state.app.height;
  if (!(w > 0 && h > 0)) throw new Error('invalid window size');
  const shot = await session.callTool('screenshot', {});
  assertOk(shot, 'screenshot');
  const img = shot.content.find((item) => item.type === 'image');
  if (!img || img.mimeType !== 'image/png') throw new Error('missing image content');
  const png = Buffer.from(img.data, 'base64');
  const parsed = parsePng(png);
  if (parsed.width !== w || parsed.height !== h) {
    throw new Error(`PNG size ${parsed.width}x${parsed.height} != state ${w}x${h}`);
  }
  if (png.length <= 5000) throw new Error('PNG suspiciously small: ' + png.length);
  const raw = parsed.raw;
  if (raw.length !== h * (1 + w * 4)) throw new Error('unexpected inflated length');
  const distinct = new Set();
  for (let i = 0; i < raw.length && distinct.size < 4; i += 97) distinct.add(raw[i]);
  if (distinct.size < 2) throw new Error('image appears uniform');
  const png2 = await session.callTool('screenshot', {});
  assertOk(png2, 'screenshot save');
  const img2 = png2.content.find((item) => item.type === 'image');
  const png2Buf = Buffer.from(img2.data, 'base64');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'umodel-shot-'));
  tempDir = dir;
  const savePath = path.join(dir, 'shot.png');
  const saved = await session.callTool('screenshot', { save_path: savePath });
  assertOk(saved, 'screenshot with save_path');
  if (!fs.existsSync(savePath)) throw new Error('save_path not written');
  if (!fs.readFileSync(savePath).subarray(0, 8).equals(PNG_SIG)) throw new Error('saved file is not PNG');
  console.log(`PASS screenshot ${w}x${h} pngBytes=${png.length} png2Bytes=${png2Buf.length} saved=${savePath}`);
  await session.callTool('app_quit', {});
  console.log('LIVE SCREENSHOT SMOKE PASS');
} catch (error) {
  console.error('LIVE SCREENSHOT SMOKE FAIL:', error && error.stack ? error.stack : error);
  process.exitCode = 1;
  try { await session.callTool('app_quit', {}); } catch {}
} finally {
  await session.close();
  if (tempDir) fs.rmSync(tempDir, { recursive: true, force: true });
}
function assertOk(result, label) {
  if (result.isError) throw new Error(label + ' failed: ' + result.content.map((c) => c.text).join('\n'));
}
