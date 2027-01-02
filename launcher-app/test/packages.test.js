// node test/packages.test.js - installing, updating and going wrong, from a
// folder of its own with a key of its own (nothing comes from the internet)
'use strict';
const assert = require('assert');
const crypto = require('crypto');
const fs = require('fs');
const http = require('http');
const os = require('os');
const path = require('path');
const { execFileSync, spawn } = require('child_process');
const { pathToFileURL } = require('url');
const { Packages, LIST, newer, openList, sign } = require('../lib/packages');

const dir = fs.mkdtempSync(path.join(process.env.TEMP || os.tmpdir(), 'zt1-packages-'));
const TAR = path.join(process.env.SystemRoot, 'System32', 'tar.exe');
let ran = 0;
const check = async (what, fn) => { await fn(); ran++; console.log(`ok  ${what}`); };
const { publicKey, privateKey } = crypto.generateKeyPairSync('ed25519');
const feed = path.join(dir, 'feed'), library = path.join(dir, 'library');
fs.mkdirSync(feed);
function release(version, { spoil, exe = 'zt1-engine.exe', big = 3 << 20, extra = {} } = {}) {
  const from = path.join(dir, `made-${version}`), file = `ZT1-${version}.zip`;
  fs.mkdirSync(path.join(from, 'data'), { recursive: true });
  fs.writeFileSync(path.join(from, exe), `game ${version}`);
  fs.writeFileSync(path.join(from, 'data', 'art.bin'), crypto.randomBytes(big));
  for (const [f, v] of Object.entries(extra)) fs.writeFileSync(path.join(from, f), v);
  execFileSync(TAR, ['-a', '-cf', path.join(feed, file), '-C', from, '.']);
  const bytes = fs.readFileSync(path.join(feed, file));
  const list = { app: 'zt1-launcher', version, notes: ['Something new'], packages: { game: { version, file, size: bytes.length, unpacked: big + 100, sha512: crypto.createHash('sha512').update(bytes).digest('hex') } } };
  fs.writeFileSync(path.join(feed, LIST), sign(list, privateKey));
  if (spoil) { bytes[bytes.length >> 1] ^= 255; fs.writeFileSync(path.join(feed, file), bytes); }
  return list;
}
const make = (base) => new Packages({ library, sources: [base || pathToFileURL(feed).href + '/'], key: publicKey });
const says = () => fs.readFileSync(path.join(library, 'ZT1-Engine', 'zt1-engine.exe'), 'utf8');
const fails = (promise, kind) => assert.rejects(promise, (e) => { assert.strictEqual(e.kind, kind, e.stack); return true; });

(async () => {
  await check('versions are compared as numbers', () => { assert.ok(newer('2027.1.10', '2027.1.9') && newer('2027.1.1', '2026.12.27') && !newer('2027.1.1', '2027.1.1')); });
  await check('a list signed by anybody else is refused, and one changed after signing', () => {
    const list = release('2027.1.1'), other = crypto.generateKeyPairSync('ed25519');
    assert.throws(() => openList(sign(list, other.privateKey), publicKey), /we made/);
    const raw = JSON.parse(sign(list, privateKey)); raw.payload = raw.payload.replace('2027.1.1', '2027.9.9');
    assert.throws(() => openList(JSON.stringify(raw), publicKey), /we made/);
    assert.throws(() => openList(sign({ ...list, packages: { game: { ...list.packages.game, file: '../x.zip' } } }, privateKey), publicKey), /read/);
  });
  const p = make();
  await check('installed from nothing', async () => {
    const steps = []; assert.strictEqual(p.installed('game'), '');
    await p.look(); assert.strictEqual(await p.install('game', (s) => steps.push(s.step)), '2027.1.1');
    assert.strictEqual(p.installed('game'), '2027.1.1'); assert.strictEqual(says(), 'game 2027.1.1');
    assert.deepStrictEqual([...new Set(steps)], ['downloading', 'checking', 'installing']);
    assert.deepStrictEqual(fs.readdirSync(p.temp()), []);
  });
  await check('updated, with nothing of the old one left', async () => {
    fs.writeFileSync(path.join(library, 'ZT1-Engine', 'old-file.txt'), 'x'); release('2027.1.8'); await p.look(); await p.install('game');
    assert.strictEqual(says(), 'game 2027.1.8'); assert.ok(!fs.existsSync(path.join(library, 'ZT1-Engine', 'old-file.txt')));
  });
  await check("the online mod list's own number is made once and kept through an update", async () => {
    const key = path.join(library, 'ZT1-Engine', 'modrepo.key'), extra = { 'modrepo.dll': 'x' };
    release('2027.1.9', { extra }); await p.look(); await p.install('game'); const was = fs.readFileSync(key, 'utf8'); assert.match(was, /^[0-9a-f]{64}$/);
    release('2027.1.10', { extra }); await p.look(); await p.install('game'); assert.strictEqual(fs.readFileSync(key, 'utf8'), was);
    release('2027.1.8'); await p.look(); await p.install('game');
  });
  await check('a file the first place has not got yet comes from the next one', async () => {
    const half = path.join(dir, 'half'); fs.mkdirSync(half); fs.copyFileSync(path.join(feed, LIST), path.join(half, LIST));
    const two = new Packages({ library: path.join(dir, 'two'), sources: [pathToFileURL(half).href + '/', ...p.sources], key: publicKey });
    await two.look(); assert.ok(two.list.base.includes('half')); assert.strictEqual(await two.install('game'), '2027.1.8');
    const one = new Packages({ library: path.join(dir, 'one'), sources: two.sources.slice(0, 1), key: publicKey }); await one.look(); await fails(one.install('game'), 'offline');
  });
  await check('a place that never answers, is still checking the file, calls part of it done or breaks off is left for the next one', async () => {
    const zip = fs.readFileSync(path.join(feed, 'ZT1-2027.1.8.zip')), list = fs.readFileSync(path.join(feed, LIST)), asked = [];
    for (const how of ['silent', 'busy', 'short', 'broken']) {
      const s = http.createServer((q, a) => { asked.push(how); if (q.url.endsWith(LIST)) a.end(list); else if (how === 'busy') { a.statusCode = 503; a.end('attachment_checking'); } else if (how === 'short') a.end(zip.subarray(0, 200000)); else if (how === 'broken') { a.writeHead(200, { 'Content-Length': zip.length }); a.write(zip.subarray(0, 200000), () => setTimeout(() => a.destroy(), 50)); } });
      await new Promise((ok) => s.listen(0, '127.0.0.1', ok));
      const q = new Packages({ library: path.join(dir, `q-${how}`), sources: [`http://127.0.0.1:${s.address().port}/`, ...p.sources], key: publicKey, patience: 300 });
      await q.look(); assert.ok(q.list.base.startsWith('http')); assert.strictEqual(await q.install('game'), '2027.1.8');
      // (half of it down already: the rest comes from the next place too)
      const r = new Packages({ library: path.join(dir, `r-${how}`), sources: q.sources, key: publicKey, patience: 300 }); await r.look();
      fs.mkdirSync(r.temp(), { recursive: true }); fs.writeFileSync(path.join(r.temp(), 'ZT1-2027.1.8.zip'), zip.subarray(0, zip.length >> 1));
      assert.strictEqual(await r.install('game'), '2027.1.8'); s.closeAllConnections(); s.close();
    }
    assert.strictEqual(asked.length, 16);
  });
  await check('a line that slows to next to nothing is asked again, from where it was; and nothing that came is thrown away', async () => {
    const zip = fs.readFileSync(path.join(feed, 'ZT1-2027.1.8.zip')), list = fs.readFileSync(path.join(feed, LIST)), from = []; let drip;
    // (one place crawls after the first 2 MB; the other can't carry on, only start again)
    const crawl = http.createServer((q, a) => { if (q.url.endsWith(LIST)) return a.end(list); const at = +(/\d+/.exec(q.headers.range || '')?.[0] || 0); from.push(at); a.statusCode = at ? 206 : 200;
      if (at) return a.end(zip.subarray(at)); let n = 0; drip = setInterval(() => a.write(zip.subarray(n, n += n < 2 << 20 ? 1 << 18 : 100)), 60); a.on('close', () => clearInterval(drip)); });
    const whole = http.createServer((q, a) => { if (q.url.endsWith(LIST)) return a.end(list); from.push('again'); a.end(zip.subarray(0, 1000)); });
    for (const s of [crawl, whole]) await new Promise((ok) => s.listen(0, '127.0.0.1', ok));
    const q = new Packages({ library: path.join(dir, 'crawl'), sources: [crawl, whole].map((s) => `http://127.0.0.1:${s.address().port}/`), key: publicKey, patience: 1500 });
    await q.look(); assert.strictEqual(await q.install('game'), '2027.1.8'); assert.strictEqual(from[0], 0); assert.strictEqual(from[1], 'again'); assert.ok(from[2] > 2 << 20, String(from)); assert.strictEqual(from.length, 3);
    for (const s of [crawl, whole]) { s.closeAllConnections(); s.close(); }
  });
  await check("another person's files, or a source checkout, are never put aside", async () => {
    const other = new Packages({ library: path.join(dir, 'other'), sources: p.sources, key: publicKey }), at = other.dir('game');
    fs.mkdirSync(path.join(at, 'src'), { recursive: true }); fs.writeFileSync(path.join(at, 'zt1-engine.exe'), 'mine'); fs.writeFileSync(path.join(at, 'unins000.exe'), 'x');
    await other.look(); await fails(other.install('game'), 'folder'); assert.strictEqual(fs.readFileSync(path.join(at, 'zt1-engine.exe'), 'utf8'), 'mine');
    fs.rmSync(path.join(at, 'src'), { recursive: true }); fs.writeFileSync(path.join(at, 'modrepo.key'), 'k');
    assert.strictEqual(await other.install('game'), '2027.1.8'); assert.ok(!fs.existsSync(path.join(at, 'unins000.exe')));
  });
  await check("the names a player gave in the Lab go into the new one", () => {
    const lab = new Packages({ library: path.join(dir, 'labs') }), re = path.join(lab.dir('lab'), 'tree', 're'), fresh = path.join(dir, 'fresh-lab'), to = path.join(fresh, 'tree', 're');
    fs.mkdirSync(re, { recursive: true }); fs.mkdirSync(to, { recursive: true });
    fs.writeFileSync(path.join(re, 'knowledge.json'), JSON.stringify({ functions: { a: 'old', mine: 'mine' }, log: [1] })); fs.writeFileSync(path.join(re, 'made_functions.json'), '[7]');
    fs.writeFileSync(path.join(to, 'knowledge.json'), JSON.stringify({ functions: { a: 'new' }, log: [] })); lab.names(fresh);
    assert.deepStrictEqual(JSON.parse(fs.readFileSync(path.join(to, 'knowledge.json'))), { functions: { a: 'new', mine: 'mine' }, log: [] }); assert.strictEqual(fs.readFileSync(path.join(to, 'made_functions.json'), 'utf8'), '[7]');
    // (each old list stays, whatever comes after it)
    const keptIn = (d) => { const at = path.join(d, 'tree', 're', 'knowledge-before-update'); return fs.readdirSync(at).sort().map((v) => JSON.parse(fs.readFileSync(path.join(at, v, 'knowledge.json'))).functions.a); };
    assert.deepStrictEqual(keptIn(fresh), ['old']);
    const again = new Packages({ library: path.join(dir, 'labs2') }), third = path.join(dir, 'third-lab');
    fs.cpSync(fresh, again.dir('lab'), { recursive: true }); fs.mkdirSync(path.join(third, 'tree', 're'), { recursive: true });
    fs.writeFileSync(path.join(again.dir('lab'), 'tree', 're', 'knowledge.json'), JSON.stringify({ functions: { a: 'mine now' } }));
    fs.writeFileSync(path.join(third, 'tree', 're', 'knowledge.json'), JSON.stringify({ functions: { a: 'newer' } })); again.names(third);
    assert.deepStrictEqual(keptIn(third).sort(), ['mine now', 'old']);
  });
  await check("the scripts a player wrote or changed in the Lab stay through an update", () => {
    const q = new Packages({ library: path.join(dir, 'labs'), sources: [], key: publicKey }), at = q.scriptsIn(q.dir('lab')), fresh = path.join(dir, 'labs', 'fresh'), now = q.scriptsIn(fresh);
    for (const d of [at, now]) fs.mkdirSync(d, { recursive: true });
    const put = (d, f, v) => fs.writeFileSync(path.join(d, f), v), got = (...f) => { try { return fs.readFileSync(path.join(...f), 'utf8'); } catch { return null; } };
    for (const f of ['hunger.cpp', 'happiness.cpp', 'tour.cpp']) put(at, f, 'as it came');
    fs.writeFileSync(path.join(q.dir('lab'), 'ZT1 Lab.exe'), ''); fs.writeFileSync(path.join(q.dir('lab'), 'zt1-package.json'), JSON.stringify({ app: 'lab', version: '2027.1.1', scripts: q.scripts(q.dir('lab')) }));
    put(at, 'hunger.cpp', 'changed by me'); put(at, 'mine.cpp', 'my own'); fs.mkdirSync(path.join(at, 'bits')); put(at, 'bits/part.hpp', 'my part');
    put(now, 'hunger.cpp', 'new'); put(now, 'happiness.cpp', 'new'); put(now, 'tour.cpp', 'as it came');
    assert.deepStrictEqual(q.ownScripts().sort(), [path.join('bits', 'part.hpp'), 'hunger.cpp', 'mine.cpp']);
    q.keepScripts(fresh);
    assert.strictEqual(got(now, 'mine.cpp'), 'my own'); assert.strictEqual(got(now, 'hunger.cpp'), 'new'); assert.strictEqual(got(now, 'happiness.cpp'), 'new');
    assert.strictEqual(got(`${now}-before-update`, '2027.1.1', 'hunger.cpp'), 'changed by me'); assert.ok(!fs.existsSync(path.join(`${now}-before-update`, '2027.1.1', 'happiness.cpp')));
    assert.strictEqual(got(now, 'bits', 'part.hpp'), 'my part');
    put(at, 'hunger.cpp', 'changed again'); q.keepScripts(fresh); q.keepScripts(fresh);
    assert.strictEqual(got(`${now}-before-update`, '2027.1.1', 'hunger.cpp'), 'changed by me'); assert.strictEqual(got(`${now}-before-update`, '2027.1.1 (2)', 'hunger.cpp'), 'changed again'); assert.ok(!fs.existsSync(path.join(`${now}-before-update`, '2027.1.1 (3)')));
  });
  await check("reading an old Lab's version leaves its folder free to be replaced (in Electron)", () => {
    const electron = path.join(__dirname, '..', '..', 'lab-app', 'node_modules', 'electron', 'dist', 'electron.exe'), lab = path.join(dir, 'oldlab');
    const about = Buffer.from(JSON.stringify({ name: 'zt1-lab', version: '2026.12.27' })), head = Buffer.from(JSON.stringify({ files: { 'package.json': { size: about.length, offset: '0' } } }));
    const pad = (4 - (head.length % 4)) % 4, sizes = Buffer.alloc(16);
    [4, head.length + pad + 8, head.length + pad + 4, head.length].forEach((n, i) => sizes.writeUInt32LE(n, i * 4));
    fs.mkdirSync(path.join(lab, 'resources'), { recursive: true }); fs.writeFileSync(path.join(lab, 'ZT1 Lab.exe'), '');
    fs.writeFileSync(path.join(lab, 'resources', 'app.asar'), Buffer.concat([sizes, head, Buffer.alloc(pad), about]));
    const script = path.join(dir, 'oldlab.js');
    fs.writeFileSync(script, `const g=require(${JSON.stringify(path.join(__dirname, '..', 'lib', 'game.js'))});const v=g.versionOf('lab',${JSON.stringify(path.join(lab, 'ZT1 Lab.exe'))});require(process.versions.electron?'original-fs':'fs').renameSync(${JSON.stringify(lab)},${JSON.stringify(lab + '-moved')});console.log(v+' moved');`);
    assert.strictEqual(execFileSync(fs.existsSync(electron) ? electron : process.execPath, [script], { env: { ...process.env, ELECTRON_RUN_AS_NODE: '1' }, encoding: 'utf8' }).trim(), '2026.12.27 moved');
  });
  await check('a damaged download is thrown away and the old one still works', async () => { release('2027.1.15', { spoil: true }); await p.look(); await fails(p.install('game'), 'damaged'); assert.strictEqual(p.installed('game'), '2027.1.8'); assert.strictEqual(says(), 'game 2027.1.8'); });
  await check('and so is one without the program in it', async () => { release('2027.1.16', { exe: 'other.exe' }); await p.look(); await fails(p.install('game'), 'damaged'); assert.strictEqual(says(), 'game 2027.1.8'); });
  await check('while it is open, it is left alone', async () => {
    release('2027.1.17'); await p.look();
    fs.copyFileSync(path.join(process.env.SystemRoot, 'System32', 'PING.EXE'), path.join(library, 'ZT1-Engine', 'busy.exe'));
    const busy = spawn(path.join(library, 'ZT1-Engine', 'busy.exe'), ['-n', '60', '127.0.0.1'], { stdio: 'ignore', windowsHide: true, cwd: path.join(library, 'ZT1-Engine') });
    await new Promise((r) => setTimeout(r, 400));
    try { await fails(p.install('game'), 'open'); await assert.rejects(async () => p.remove('game'), /Close Zoo Tycoon/); } finally { const gone = new Promise((r) => busy.once('exit', r)); busy.kill(); await gone; }
    assert.strictEqual(says(), 'game 2027.1.8'); await new Promise((r) => setTimeout(r, 200));
    assert.strictEqual(await p.install('game'), '2027.1.17');
  });
  await check('a file in it open for a moment is waited for', async () => {
    const was = p.installed('game'), f = path.join(p.dir('game'), 'held.txt'); fs.writeFileSync(f, 'x');
    const h = fs.openSync(f, 'r'); let held = true; setTimeout(() => { held = false; fs.closeSync(h); }, 900);
    assert.strictEqual(await p.install('game'), was); assert.ok(!held);
  });
  await check("one that stays open: nothing is taken out before it can go", async () => {
    const f = path.join(p.dir('game'), 'held.txt'); fs.writeFileSync(f, 'x'); const h = fs.openSync(f, 'r'), was = p.installed('game');
    try { await fails(p.canGo('game'), 'open'); } finally { fs.closeSync(h); }
    assert.strictEqual(p.installed('game'), was); await p.canGo('game'); assert.strictEqual(p.installed('game'), was);
    fs.renameSync(p.dir('game'), `${p.dir('game')}-going`); p.recover('game'); assert.strictEqual(p.installed('game'), was);
  });
  await check('the PC going off half way through the swap: the old one comes back', async () => {
    fs.mkdirSync(p.temp(), { recursive: true }); fs.renameSync(p.dir('game'), path.join(p.temp(), 'game-old')); assert.strictEqual(p.installed('game'), '');
    p.recover('game'); assert.strictEqual(p.installed('game'), '2027.1.17');
  });
  // over http, with a line that drops
  let cut = 0, asked = [], slow = false;
  const server = http.createServer((q, a) => {
    const file = path.join(feed, decodeURIComponent(q.url.slice(1)));
    if (!fs.existsSync(file)) { a.writeHead(404); return a.end(); }
    const all = fs.readFileSync(file), from = Number(/bytes=(\d+)/.exec(q.headers.range || '')?.[1] || 0);
    if (file.endsWith('.zip')) asked.push(from);
    a.writeHead(from ? 206 : 200, { 'Content-Length': all.length - from });
    if (cut && file.endsWith('.zip')) { const n = cut; cut = -1; if (n < 0) { a.statusCode = 503; a.end(); } else a.write(all.subarray(from, from + n), () => setTimeout(() => a.destroy(), 50)); }
    else if (slow && file.endsWith('.zip')) { let i = from; const t = setInterval(() => { a.write(all.subarray(i, i += 200000)); if (i >= all.length) { clearInterval(t); a.end(); } }, 40); a.on('close', () => clearInterval(t)); }
    else a.end(all.subarray(from));
  });
  await new Promise((r) => server.listen(0, '127.0.0.1', r));
  const web = make(`http://127.0.0.1:${server.address().port}/`);
  try {
    await check('a line that drops and stays down: said so, and carried on from where it was', async () => {
      release('2027.2.1'); await web.look(); cut = 1 << 20; await fails(web.install('game'), 'offline'); cut = 0;
      assert.strictEqual(says(), 'game 2027.1.17'); assert.strictEqual(await web.install('game'), '2027.2.1'); assert.ok(asked[1] > 0, String(asked)); assert.strictEqual(says(), 'game 2027.2.1');
    });
    await check('paused, then carried on', async () => {
      release('2027.2.8'); await web.look(); slow = true; asked = []; const c = new AbortController();
      setTimeout(() => c.abort(), 250); await fails(web.install('game', undefined, c.signal), 'paused'); slow = false;
      assert.strictEqual(await web.install('game'), '2027.2.8'); assert.ok(asked[1] > 0, String(asked));
    });
    await check('nothing there, and nobody there', async () => {
      fs.rmSync(path.join(feed, LIST)); await fails(web.look(), 'none');
      await fails(make('http://127.0.0.1:1/').look(), 'offline');
    });
  } finally { server.closeAllConnections(); server.close(); }
  await check('no room on the disk is said before downloading', async () => { const l = release('2027.3.1'); l.packages.game.unpacked = 1e15; fs.writeFileSync(path.join(feed, LIST), sign(l, privateKey)); await p.look(); await fails(p.install('game'), 'space'); });
  await check('removed', () => { p.remove('game'); assert.strictEqual(p.installed('game'), ''); assert.ok(!fs.existsSync(p.dir('game'))); });
  console.log(`${ran} checks, all ok`);
})().catch((e) => { console.error(`FAILED ${e.stack}`); process.exitCode = 1; }).finally(() => fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }));
