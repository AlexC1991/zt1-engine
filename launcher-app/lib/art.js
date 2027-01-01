// A picture for a mod that has none of its own: the animal or building it
// brings or changes, drawn from its files over the player's own Zoo Tycoon's,
// so a recoloured lion shows in its new colours. Read in a worker, a few files
// at a time (the game's archives are a gigabyte); nothing of the game is kept
// but the small picture, in the launcher's own folder on this PC.
//
// (zip, palette and frame layouts as the engine reads them: src/ZtdFile.cpp,
// PalletManager::loadPallet, AniFile::loadAnimationData)
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const crypto = require('crypto');
const { Worker, isMainThread, parentPort, workerData } = require('worker_threads');

const lower = (b) => { const o = Buffer.from(b); for (let i = 0; i < o.length; i++) if (o[i] > 64 && o[i] < 91) o[i] += 32; return o; };

// An archive's list of files, searched as it is rather than taken apart. A mod's
// can say anything, so its sizes are held to what the file really has
class Archive {
  constructor(file, most) {
    this.file = file;
    const f = fs.openSync(file, 'r');
    try {
      const size = fs.fstatSync(f).size, tail = Buffer.alloc(Math.min(size, 65557));
      fs.readSync(f, tail, 0, tail.length, size - tail.length);
      const at = tail.lastIndexOf('PK\x05\x06', 'latin1');
      if (at < 0) throw new Error('not an archive');
      const n = tail.readUInt32LE(at + 12), from = tail.readUInt32LE(at + 16);
      if (n > most || from + n > size) throw new Error('too big');
      this.dir = Buffer.alloc(n);
      fs.readSync(f, this.dir, 0, n, from);
    } finally { fs.closeSync(f); }
    this.low = lower(this.dir);
  }
  names() {
    const out = [];
    for (let p = 0; p + 46 <= this.dir.length && this.dir.readUInt32LE(p) === 0x02014b50 && out.length < 20000;) {
      const n = this.dir.readUInt16LE(p + 28);
      out.push(this.dir.toString('latin1', p + 46, p + 46 + n));
      p += 46 + n + this.dir.readUInt16LE(p + 30) + this.dir.readUInt16LE(p + 32);
    }
    return out;
  }
  read(name) {
    if (!/^[\x20-\x7e\x80-\xff]{1,260}$/.test(name)) return null;
    const want = Buffer.from(name.toLowerCase(), 'latin1');
    for (let at = this.low.indexOf(want); at >= 0; at = this.low.indexOf(want, at + 1)) {
      const p = at - 46;
      if (p < 0 || this.dir.readUInt32LE(p) !== 0x02014b50 || this.dir.readUInt16LE(p + 28) !== want.length) continue;
      const how = this.dir.readUInt16LE(p + 10), packed = this.dir.readUInt32LE(p + 20), whole = this.dir.readUInt32LE(p + 24);
      if (packed > 8 << 20 || whole > 8 << 20) return null;
      const f = fs.openSync(this.file, 'r');
      try {
        const head = Buffer.alloc(30), b = Buffer.alloc(packed), from = this.dir.readUInt32LE(p + 42);
        fs.readSync(f, head, 0, 30, from);
        fs.readSync(f, b, 0, packed, from + 30 + head.readUInt16LE(26) + head.readUInt16LE(28));
        return how === 8 ? zlib.inflateRawSync(b, { maxOutputLength: 8 << 20 }) : b;
      } finally { fs.closeSync(f); }
    }
    return null;
  }
}

// The game's folders in zoo.ini's order (the first copy of a file wins)
const FOLDERS = ['dlupdate', 'updates', 'xpack2/loc', 'xpack2', 'dupdate', 'zupdate1', 'xpack1/loc', 'xpack1', 'zupdate', 'loc', '.'];
class Files {
  constructor(own, game) { this.own = own; this.game = game; this.open = new Map(); this.rest = null; this.room = 16 << 20; }
  archive(file) {
    if (!this.open.has(file)) {
      const mine = this.own.includes(file);
      let a = null;
      try { a = new Archive(file, mine ? this.room : 64 << 20); if (mine) this.room -= a.dir.length; } catch { /* not one, or in use */ }
      this.open.set(file, a);
    }
    return this.open.get(file);
  }
  // (a file that can't be unpacked counts as not there)
  from(file, name) { try { return this.archive(file)?.read(name) || null; } catch { return null; } }
  read(name) {
    for (const f of this.own) { const b = this.from(f, name); if (b) return b; }
    this.rest ??= FOLDERS.flatMap((d) => { const dir = path.join(this.game, d); try { return this.game ? fs.readdirSync(dir).filter((f) => /\.ztd$/i.test(f)).sort().reverse().map((f) => path.join(dir, f)) : []; } catch { return []; } });
    for (const f of this.rest) { const b = this.from(f, name); if (b) return b; }
    return null;
  }
}

// A frame of the game's art as { width, height, rgba }, or null
function draw(files, name, palette = '') {
  const b = files.read(name);
  if (!b || b.length < 24) return null;
  let p, n, last = false;
  if (b.toString('latin1', 0, 4) === 'FATZ') { last = b[8] !== 0; n = b.readUInt32LE(12) >>> 8; p = 17; } else { n = b.readUInt32LE(4); p = 8; }
  if (n > 260 || p + n + 4 > b.length) return null;
  const pal = files.read(palette || b.toString('latin1', p, p + n).split('\0')[0].replace(/\\/g, '/'));
  if (!pal || pal.length < 8) return null;
  p += n + 4;
  const frames = [];
  while (p + 14 <= b.length && frames.length < 200) {
    const size = b.readUInt32LE(p), from = p + 4;
    if (!size || size > b.length) break;
    frames.push({ from: from + 10, end: Math.min(from + size, b.length), height: b.readUInt16LE(from), width: b.readUInt16LE(from + 2), x: -b.readInt16LE(from + 4), y: -b.readInt16LE(from + 6) });
    p = from + size;
  }
  // (a building's last frame is its whole picture, the first drawn over it)
  const use = [...(last && frames.length > 1 ? [frames.at(-1)] : []), frames[0]].filter((f) => f && f.height > 0 && f.height <= 1024 && f.width <= 1024);
  if (!use.length) return null;
  const dots = [];
  let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
  for (const f of use) {
    let q = f.from;
    for (let y = 0; y < f.height && q < f.end; y++) {
      let x = 0;
      for (let runs = b[q++]; runs > 0 && q + 2 <= f.end && x <= 1024; runs--) {
        x += b[q]; const k = b[q + 1]; q += 2;
        for (let i = 0; i < k && q < f.end; i++, x++, q++) {
          const X = f.x + x, Y = f.y + y;
          dots.push(X, Y, b[q]);
          if (X < x0) x0 = X; if (X > x1) x1 = X; if (Y < y0) y0 = Y; if (Y > y1) y1 = Y;
        }
      }
    }
  }
  const width = x1 - x0 + 1, height = y1 - y0 + 1;
  if (dots.length < 60 || width > 1024 || height > 1024) return null;
  // (an animal's shadow is its plain black)
  const rgba = Buffer.alloc(width * height * 4), shade = /^animals\//i.test(name);
  for (let i = 0; i < dots.length; i += 3) {
    const o = ((dots[i + 1] - y0) * width + dots[i] - x0) * 4, c = 4 + dots[i + 2] * 4;
    if (c + 3 < pal.length) { pal.copy(rgba, o, c, c + 3); rgba[o + 3] = shade && !(rgba[o] | rgba[o + 1] | rgba[o + 2]) ? 90 : 255; }
  }
  return { width, height, rgba };
}

function png({ width, height, rgba }) {
  const rows = Buffer.alloc(height * (width * 4 + 1));
  for (let y = 0; y < height; y++) rgba.copy(rows, y * (width * 4 + 1) + 1, y * width * 4, (y + 1) * width * 4);
  const head = Buffer.alloc(13); head.writeUInt32BE(width, 0); head.writeUInt32BE(height, 4); head[8] = 8; head[9] = 6;
  const chunk = (type, data) => { const o = Buffer.alloc(12 + data.length); o.writeUInt32BE(data.length, 0); o.write(type, 4, 'latin1'); data.copy(o, 8); o.writeUInt32BE(zlib.crc32(o.subarray(4, 8 + data.length)), 8 + data.length); return o; };
  return Buffer.concat([Buffer.from('\x89PNG\r\n\x1a\n', 'latin1'), chunk('IHDR', head), chunk('IDAT', zlib.deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]);
}

// Where to look, best first: what mod.json names; a whole animal or building
// in its files; the one its settings file is about; a list picture
function* places(files, names, hint) {
  if (hint.preview) yield [hint.preview, hint.palette];
  const all = names.map((n) => n.replace(/\\/g, '/'));
  const rank = (n) => { const l = n.toLowerCase(); return (/\/(stand|idle)\//.test(l) ? 0 : /\/(sit_idle|walk)\//.test(l) ? 1 : 2) * 10 + (/\/m\//.test(l) ? 0 : 3) + (/\/se$/.test(l) ? 0 : /\/s$/.test(l) ? 1 : 2); };
  yield* all.filter((n) => /^(animals\/[^/]+\/[mfy]\/[^/]+|(objects|scenery|food|items|fences)\/.+\/idle)\/(se|s|e|ne|n|sw)$/i.test(n)).sort((a, b) => rank(a) - rank(b)).slice(0, 8).map((n) => [n]);
  for (const n of all.filter((n) => /\.(ai|uca|ucb|ucs)$/i.test(n)).slice(0, 12)) {
    const text = files.read(n)?.toString('latin1', 0, 65536) || '', icon = /^[ \t]{0,40}Icon[ \t]{0,40}=[ \t]{0,40}([\w./-]{1,200})/im.exec(text)?.[1], type = /^[ \t]{0,40}Type[ \t]{0,40}=[ \t]{0,40}(\w{1,80})/im.exec(text)?.[1];
    if (/^animals\//i.test(n) && type) yield* ['stand', 'idle'].map((a) => [`animals/${type}/m/${a}/SE`]);
    else yield* ['idle', 'bg', 'used'].map((a) => [`objects/${path.posix.basename(n).replace(/\.\w+$/, '')}/${a}/SE`]);
    if (icon) { const top = icon.split('/').slice(0, 2).join('/'); if (!/^objects\/temp$/i.test(top)) yield* [[`${top}/idle/SE`], [`${icon}/N`], [`${icon.split('/').slice(0, -1).join('/')}/N`], [icon]]; }
  }
  yield* all.filter((n) => /\/ic\w+\/n$/i.test(n)).slice(0, 4).map((n) => [n]);
}
function pictureOf(dir, game, hint = {}) {
  const own = fs.readdirSync(dir).filter((f) => /\.ztd$/i.test(f)).slice(0, 20).map((f) => path.join(dir, f)), files = new Files(own, game);
  for (const [name, palette] of places(files, own.flatMap((f) => files.archive(f)?.names() || []), hint)) {
    let d = null;
    try { d = draw(files, name, palette); } catch { /* not as it should be: the next one */ }
    if (d) return png(d);
  }
  return null;
}

// One worker, one mod at a time: let go when it has rested, and when a mod
// takes too long, so a broken one can't hold up the others
const LIMIT = 10000, REST = 5000, KEEP = 200;
class Art {
  constructor(folder, limit = LIMIT, rest = REST) { Object.assign(this, { folder, limit, restFor: rest, worker: null, queue: [], now: null }); }
  async of(dir, game, hint) {
    const stamp = fs.readdirSync(dir).filter((f) => /\.(ztd|json)$/i.test(f)).map((f) => { const s = fs.statSync(path.join(dir, f)); return `${f}:${s.size}:${s.mtimeMs}`; }).join('|');
    const file = path.join(this.folder, `${crypto.createHash('sha256').update(`1|${dir}|${game}|${stamp}`).digest('hex').slice(0, 24)}.png`);
    try { return fs.readFileSync(file); } catch { /* not drawn yet */ }
    const b = await new Promise((done) => { this.queue.push({ what: { dir, game, hint }, done }); this.next(); });
    if (b?.length) try { fs.mkdirSync(this.folder, { recursive: true }); fs.writeFileSync(file, b); this.tidy(); } catch { /* drawn again next time */ }
    return b ? Buffer.from(b) : null;
  }
  // (a changed mod gets a new picture, so the oldest go)
  tidy() {
    const all = fs.readdirSync(this.folder).filter((f) => /^[0-9a-f]{24}\.png$/.test(f));
    if (all.length > KEEP) all.map((f) => ({ f, t: fs.statSync(path.join(this.folder, f)).mtimeMs })).sort((a, b) => a.t - b.t).slice(0, all.length - KEEP).forEach(({ f }) => fs.unlinkSync(path.join(this.folder, f)));
  }
  drop(w) { if (this.worker === w) this.worker = null; w.terminate(); }
  next() {
    if (this.now || !this.queue.length) return;
    clearTimeout(this.rest);
    const w = this.worker ||= this.start(), job = this.now = this.queue.shift();
    job.w = w;
    job.timer = setTimeout(() => { this.drop(w); this.answer(w, null); }, this.limit);
    w.postMessage(job.what);
  }
  answer(w, b) {
    const job = this.now;
    if (job?.w !== w) return;
    clearTimeout(job.timer);
    this.now = null;
    job.done(b);
    if (this.queue.length) this.next(); else if (this.worker === w) { this.rest = setTimeout(() => this.drop(w), this.restFor); this.rest.unref(); }
  }
  start() {
    const w = new Worker(__filename, { workerData: 'art', resourceLimits: { maxOldGenerationSizeMb: 512 } });
    const over = () => { if (this.worker === w) this.worker = null; this.answer(w, null); };
    w.on('message', (b) => this.answer(w, b)); w.on('error', over); w.on('exit', over); w.unref();
    return w;
  }
}
if (!isMainThread && workerData === 'art') parentPort.on('message', ({ dir, game, hint }) => { let b = null; try { b = pictureOf(dir, game, hint); } catch { /* none */ } parentPort.postMessage(b); });
module.exports = { Art, pictureOf };
