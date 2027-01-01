// node test/art.test.js - mods' pictures: one drawn from made-up art, and mods
// made badly, which mustn't hang it, fill the memory or stop the others
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const { Art, pictureOf } = require('../lib/art');

const dir = fs.mkdtempSync(path.join(process.env.TEMP || os.tmpdir(), 'zt1-art-'));
let ran = 0;
const check = async (what, fn) => { await fn(); ran++; console.log(`ok  ${what}`); };
const end = (n, size, at) => { const e = Buffer.alloc(22); e.write('PK\x05\x06', 0, 'latin1'); e.writeUInt16LE(n, 8); e.writeUInt16LE(n, 10); e.writeUInt32LE(size, 12); e.writeUInt32LE(at, 16); return e; };
function zip(files) {
  const bodies = [], list = []; let at = 0;
  for (const [name, data, raw] of files) {
    const b = raw || zlib.deflateRawSync(data), h = Buffer.alloc(30), d = Buffer.alloc(46);
    h.write('PK\x03\x04', 0, 'latin1'); h.writeUInt16LE(8, 8); h.writeUInt16LE(name.length, 26);
    d.writeUInt32LE(0x02014b50, 0); d.writeUInt16LE(8, 10); d.writeUInt32LE(b.length, 20); d.writeUInt32LE(data.length, 24); d.writeUInt16LE(name.length, 28); d.writeUInt32LE(at, 42);
    bodies.push(h, Buffer.from(name), b); list.push(d, Buffer.from(name)); at += 30 + name.length + b.length;
  }
  const l = Buffer.concat(list);
  return Buffer.concat([...bodies, l, end(files.length, l.length, at)]);
}
// (an 8 x 8 square of colour 1)
const lines = Buffer.concat(Array.from({ length: 8 }, () => Buffer.from([1, 0, 8, 1, 1, 1, 1, 1, 1, 1, 1])));
const art = (() => { const name = Buffer.from('p.pal\0'), head = Buffer.alloc(8), f = Buffer.alloc(14); head.writeUInt32LE(name.length, 4); f.writeUInt32LE(10 + lines.length, 0); f.writeUInt16LE(8, 4); f.writeUInt16LE(8, 6); return Buffer.concat([head, name, Buffer.alloc(4), f, lines]); })();
const good = [['p.pal', Buffer.from([2, 0, 0, 0, 0, 0, 0, 255, 200, 90, 30, 255])], ['animals/x/icx/N', art]];
const mod = (name, files) => { const d = path.join(dir, name); fs.mkdirSync(d, { recursive: true }); for (const [f, b] of Object.entries(files)) fs.writeFileSync(path.join(d, f), b); return d; };
const isPng = (b) => assert.strictEqual(Buffer.from(b || []).toString('latin1', 1, 4), 'PNG');
const quick = (ms, fn) => { const t = Date.now(), r = fn(); assert.ok(Date.now() - t < ms, `${Date.now() - t} ms`); return r; };
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
(async () => {
  const fine = mod('fine', { 'a.ztd': zip(good) });
  await check('a picture from its own files', () => isPng(pictureOf(fine, '')));
  await check('a damaged file is passed over', () => isPng(pictureOf(mod('torn', { 'a.ztd': zip([['aaa.ai', Buffer.alloc(9), Buffer.alloc(6, 255)], ...good]) }), '')));
  await check('a settings file of blank lines is quick', () => isPng(quick(1500, () => pictureOf(mod('blank', { 'a.ztd': zip([['x.ai', Buffer.alloc(4 << 20, 10)], ['y.ai', Buffer.alloc(4 << 20, 32)], ...good]) }), ''))));
  await check('archives that lie about their size take no memory', () => {
    const d = mod('liar', Object.fromEntries(Array.from({ length: 20 }, (_, i) => [`${i}.ztd`, end(1, 64 << 20, 0)])));
    const was = process.memoryUsage().external; assert.strictEqual(pictureOf(d, ''), null); assert.ok(process.memoryUsage().external - was < 20e6);
  });
  await check('a name as long as you like is refused', () => { const d = mod('long', { 'a.ztd': Buffer.concat([Buffer.alloc(4 << 20), end(1, 4 << 20, 0)]) }); for (const preview of ['\0'.repeat(4000), 'a'.repeat(60000)]) quick(300, () => assert.strictEqual(pictureOf(d, '', { preview }), null)); });
  const keep = path.join(dir, 'kept');
  await check('asked again just as the reader rests, it still answers', async () => {
    const a = new Art(keep, 10000, 30);
    for (const gap of [28, 29, 30, 31, 32, 33, 36]) { isPng(await a.of(fine, '', {})); fs.rmSync(keep, { recursive: true }); await wait(gap); }
    isPng(await a.of(fine, '', {}));
  });
  await check('a mod that takes too long is given up, and the next one drawn', async () => {
    const a = new Art(path.join(dir, 'kept2'), 1, 30), slow = a.of(fine, '', {}), next = a.of(mod('fine2', { 'a.ztd': zip(good) }), '', {});
    a.limit = 10000; assert.strictEqual(await slow, null); isPng(await next);
  });
  await check('old pictures are let go', async () => {
    const d = path.join(dir, 'kept3'); fs.mkdirSync(d); for (let i = 0; i < 230; i++) fs.writeFileSync(path.join(d, `${String(i).padStart(24, '0')}.png`), 'x');
    await new Art(d, 10000, 30).of(fine, '', {}); assert.strictEqual(fs.readdirSync(d).length, 200);
  });
  console.log(`${ran} checks, all ok`);
})().catch((e) => { console.error('FAILED', e); process.exitCode = 1; }).finally(async () => { await wait(200); fs.rmSync(dir, { recursive: true, force: true }); });
