import test from 'node:test';
import assert from 'node:assert/strict';
import zlib from 'node:zlib';
import { encodePng } from '../png.mjs';

const PNG_SIG = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);

function readChunks(png) {
  assert.ok(png.subarray(0, 8).equals(PNG_SIG), 'PNG signature');
  const chunks = [];
  let offset = 8;
  while (offset < png.length) {
    const length = png.readUInt32BE(offset);
    const type = png.toString('ascii', offset + 4, offset + 8);
    const data = png.subarray(offset + 8, offset + 8 + length);
    chunks.push({ type, data });
    offset += 12 + length;
  }
  assert.equal(offset, png.length, 'chunks consume entire file');
  return chunks;
}

function inflateIdat(png) {
  const chunks = readChunks(png);
  const idat = Buffer.concat(chunks.filter((c) => c.type === 'IDAT').map((c) => c.data));
  return zlib.inflateSync(idat);
}

test('encodePng writes RGBA header and raw pixels top-down', () => {
  const pixels = Buffer.from([
    1, 2, 3, 4, 5, 6, 7, 8,
    9, 10, 11, 12, 13, 14, 15, 16,
  ]);
  const png = encodePng(2, 2, pixels, { bottomUp: false });
  const chunks = readChunks(png);
  assert.equal(chunks[0].type, 'IHDR');
  assert.equal(chunks[0].data.readUInt32BE(0), 2);
  assert.equal(chunks[0].data.readUInt32BE(4), 2);
  assert.equal(chunks[0].data[8], 8);
  assert.equal(chunks[0].data[9], 6);
  assert.equal(chunks.at(-1).type, 'IEND');
  const raw = inflateIdat(png);
  assert.equal(raw.length, 2 * (1 + 2 * 4));
  assert.equal(raw[0], 0);
  assert.deepEqual([...raw.subarray(1, 9)], [...pixels.subarray(0, 8)]);
  assert.equal(raw[9], 0);
  assert.deepEqual([...raw.subarray(10, 18)], [...pixels.subarray(8, 16)]);
});

test('encodePng flips bottom-up rows when requested', () => {
  const pixels = Buffer.from([
    1, 2, 3, 4, 5, 6, 7, 8,
    9, 10, 11, 12, 13, 14, 15, 16,
  ]);
  const png = encodePng(2, 2, pixels, { bottomUp: true });
  const raw = inflateIdat(png);
  assert.deepEqual([...raw.subarray(1, 9)], [...pixels.subarray(8, 16)]);
  assert.deepEqual([...raw.subarray(10, 18)], [...pixels.subarray(0, 8)]);
  // default is bottomUp: true
  const defaultPng = encodePng(2, 2, pixels);
  assert.deepEqual(inflateIdat(defaultPng), raw);
});

test('encodePng round-trips 3x1 image and rejects bad dimensions', () => {
  const pixels = Buffer.from([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255]);
  const png = encodePng(3, 1, pixels);
  const chunks = readChunks(png);
  assert.equal(chunks[0].data.readUInt32BE(0), 3);
  assert.equal(chunks[0].data.readUInt32BE(4), 1);
  const raw = inflateIdat(png);
  assert.deepEqual([...raw], [0, ...pixels]);
  assert.throws(() => encodePng(2, 2, Buffer.alloc(3)), RangeError);
  assert.throws(() => encodePng(0, 2, Buffer.alloc(0)), RangeError);
  assert.throws(() => encodePng(2, -1, Buffer.alloc(0)), RangeError);
});
