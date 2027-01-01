// node test/updates.test.js - what's asked for and what goes in by itself,
// and everything that depends on the PC: odd letters, programs left open, an
// old installer's copy (a folder, a key and registry entries of its own)
'use strict';
const assert = require('assert');
const crypto = require('crypto');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync, spawn } = require('child_process');
const { pathToFileURL } = require('url');
const { Packages, LIST, MARK, inUse, sign } = require('../lib/packages');
const { Updates } = require('../lib/updates');
const game = require('../lib/game');

const dir = fs.mkdtempSync(path.join(process.env.TEMP || os.tmpdir(), 'zt1-updates-')), feed = path.join(dir, 'feed');
const TAR = path.join(process.env.SystemRoot, 'System32', 'tar.exe'), PING = path.join(process.env.SystemRoot, 'System32', 'PING.EXE');
const { publicKey, privateKey } = crypto.generateKeyPairSync('ed25519');
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
let ran = 0;
const check = async (what, fn) => { await fn(); ran++; console.log(`ok  ${what}`); };
fs.mkdirSync(feed);
const RUN = { game: 'zt1-engine.exe', lab: 'ZT1 Lab.exe' };
// A release of some of the three: { game: '2027.1.1', launcher: '2027.1.1' }
function release(version, which, big = 2 << 20) {
  const packages = {};
  for (const [id, v] of Object.entries(which)) {
    const file = id === 'launcher' ? `ZT1-Launcher-Setup-${v}.exe` : `${id}-${v}.zip`, to = path.join(feed, file);
    if (id === 'launcher') fs.writeFileSync(to, crypto.randomBytes(big));
    else {
      const from = path.join(dir, `made-${id}-${v}`);
      fs.mkdirSync(path.join(from, 'mods', 'came with it'), { recursive: true });
      fs.copyFileSync(PING, path.join(from, RUN[id])); fs.writeFileSync(path.join(from, 'version.txt'), v); fs.writeFileSync(path.join(from, 'art.bin'), crypto.randomBytes(big)); fs.writeFileSync(path.join(from, 'mods', 'came with it', 'mod.json'), v);
      execFileSync(TAR, ['-a', '-cf', to, '-C', from, '.']);
    }
    const bytes = fs.readFileSync(to);
    packages[id] = { version: v, file, size: bytes.length, unpacked: id === 'launcher' ? 0 : big, sha512: crypto.createHash('sha512').update(bytes).digest('hex') };
  }
  fs.writeFileSync(path.join(feed, LIST), sign({ app: 'zt1-launcher', version, notes: 'New', packages }, privateKey));
}
let made = 0;
function launcher({ library, data, auto = false, slow = 0, version = '2027.1.1', takenOver, source } = {}) {
  const dataDir = data || path.join(dir, `data${++made}`);
  const packages = new Packages({ library: library || path.join(dataDir, 'Programs'), sources: [source || pathToFileURL(feed).href + '/'], key: publicKey, slow, takenOver });
  const jobs = [], app = (id) => (id === 'launcher' ? { exe: 'x', version } : { exe: packages.installed(id) && path.join(packages.dir(id), RUN[id]), version: packages.installed(id) });
  const u = new Updates({ packages, dataDir, app, version, config: { all: { auto } }, changed: () => { if (u.job && jobs.at(-1) !== u.job.id) jobs.push(u.job.id); } });
  return { u, packages, dataDir, jobs, at: (id) => { try { return fs.readFileSync(path.join(packages.dir(id), 'version.txt'), 'utf8'); } catch { return ''; } } };
}
const downloads = (p) => fs.readdirSync(p.temp());

(async () => {
  await check("the launcher's own update comes down by itself, and its setup is cleared away once it's in", async () => {
    release('2027.1.8', { launcher: '2027.1.8' });
    const a = launcher(); await a.u.look();
    assert.deepStrictEqual(a.u.errors, {}); assert.ok(a.u.setup.endsWith('ZT1-Launcher-Setup-2027.1.8.exe') && fs.existsSync(a.u.setup));
    release('2027.1.15', { launcher: '2027.1.15' }); const b = launcher({ data: a.dataDir }); await b.u.look();
    assert.deepStrictEqual(downloads(b.packages), ['ZT1-Launcher-Setup-2027.1.15.exe']);
    const c = launcher({ data: a.dataDir, version: '2027.1.15' }); await c.u.look(); assert.deepStrictEqual(downloads(c.packages), []); assert.strictEqual(c.u.setup, '');
  });
  await check("and a newer one takes its place, also when it was cleared away", async () => {
    release('2027.1.8', { launcher: '2027.1.8', game: '2027.1.8' }); const a = launcher(); await a.u.look(); assert.match(a.u.setup, /2027\.1\.8/);
    release('2027.1.15', { launcher: '2027.1.15', game: '2027.1.15' }); await a.u.look(); assert.match(a.u.setup, /2027\.1\.15/); assert.deepStrictEqual(downloads(a.packages), ['ZT1-Launcher-Setup-2027.1.15.exe']);
    await a.u.get('game'); fs.rmSync(a.u.setup); const setup = await a.u.getLauncher(); assert.ok(setup && fs.existsSync(setup));
  });
  await check("one that doesn't go in is tried once, not again at once", async () => {
    release('2027.1.1', { game: '2027.1.1' }); const a = launcher({ auto: true }); await a.u.look(); await a.u.get('game'); release('2027.1.8', { game: '2027.1.8' }); await a.u.fetch();
    let times = 0; const real = a.packages.install; a.packages.install = async () => { times++; throw new Error('no'); };
    await a.u.get('game'); assert.strictEqual(times, 1); assert.ok(a.u.errors.game); a.packages.install = real; await a.u.look(); assert.strictEqual(a.at('game'), '2027.1.8'); assert.deepStrictEqual(a.u.errors, {});
  });
  await check("the launcher's own question to the game is waited for", async () => {
    release('2027.1.8', { game: '2027.1.8' }); const a = launcher(); await a.u.look(); let over = false; a.packages.settled = async () => { await wait(200); over = true; };
    await a.u.get('game'); assert.ok(over); assert.strictEqual(a.at('game'), '2027.1.8');
  });
  await check("a program asked for goes before the launcher's own download, which carries on after it", async () => {
    release('2027.1.8', { launcher: '2027.1.8', game: '2027.1.8' });
    const a = launcher({ slow: 4e6 }), looking = a.u.look(); await wait(150); assert.strictEqual(a.u.job.id, 'launcher'); assert.strictEqual(a.u.blocked('game'), '');
    await a.u.get('game'); await looking; assert.strictEqual(a.at('game'), '2027.1.8'); assert.deepStrictEqual(a.jobs, ['launcher', 'game', 'launcher']); assert.ok(fs.existsSync(a.u.setup)); assert.strictEqual(a.u.done.id, 'game');
  });
  await check("another program's download is said to be in the way", async () => {
    release('2027.1.8', { game: '2027.1.8', lab: '2027.1.8' });
    const a = launcher({ slow: 4e6 }); await a.u.look(); const going = a.u.get('lab'); await wait(60);
    assert.match(a.u.blocked('game'), /ZT1 Lab/); assert.strictEqual(a.u.blocked('lab'), ''); await going; assert.strictEqual(a.u.blocked('game'), '');
  });
  await check('by themselves: both go in, and stopping one stops there', async () => {
    release('2027.1.1', { game: '2027.1.1', lab: '2027.1.1' });
    const a = launcher(); await a.u.look(); assert.strictEqual(a.at('game'), ''); await a.u.get('game'); await a.u.get('lab');
    release('2027.1.8', { game: '2027.1.8', lab: '2027.1.8' });
    const b = launcher({ data: a.dataDir, auto: true, slow: 2e6 }), looking = b.u.look(); await wait(250); assert.strictEqual(b.u.job.id, 'game');
    await b.u.cancel('game'); await looking; assert.strictEqual(b.u.job, null); assert.strictEqual(b.at('lab'), '2027.1.1'); assert.strictEqual(b.packages.part('game'), 0);
    const c = launcher({ data: a.dataDir, auto: true }); await c.u.look(); assert.strictEqual(c.at('game') + c.at('lab'), '2027.1.82027.1.8');
  });
  await check('with a list from last time: no internet is said, and a newer list is waited for', async () => {
    release('2027.1.8', { game: '2027.1.8' }); const a = launcher(); await a.u.look();
    const b = launcher({ data: a.dataDir, source: pathToFileURL(path.join(dir, 'nowhere')).href + '/' }); b.packages.open = async () => { throw new Error('offline'); };
    await b.u.get('game'); assert.match(b.u.errors.game, /internet/); assert.strictEqual(b.u.job, null);
    fs.rmSync(path.join(feed, 'game-2027.1.8.zip')); release('2027.1.15', { game: '2027.1.15' });
    const c = launcher({ data: a.dataDir }), open = c.packages.open; c.packages.open = async function (...x) { await wait(150); return open.apply(this, x); };
    const looking = c.u.look(); await c.u.get('game'); await looking; assert.deepStrictEqual(c.u.errors, {}); assert.strictEqual(c.at('game'), '2027.1.15');
  });
  await check('put in again: paused and carried on, and not called an update', async () => {
    release('2027.1.8', { game: '2027.1.8' }); const a = launcher(); await a.u.look(); await a.u.get('game');
    a.packages.slow = 2e6; const going = a.u.get('game'); await wait(250); a.u.pause(); await going;
    const o = a.u.state().offers.game; assert.ok(o.part > 0 && o.part < o.size && !o.waiting); a.packages.slow = 0;
    await a.u.get('game'); assert.deepStrictEqual(a.u.done, { id: 'game', version: '2027.1.8', updated: false, again: true });
  });
  await check("a folder with letters from any language", async () => {
    for (const name of ['José', 'Łukasz', 'Игры', 'ゲーム']) { const a = launcher({ library: path.join(dir, name) }); await a.u.look(); await a.u.get('game'); assert.deepStrictEqual(a.u.errors, {}, name); assert.strictEqual(a.at('game'), '2027.1.8', name); }
  });
  await check('left open with its working folder elsewhere: not updated, not removed', async () => {
    const a = launcher(); await a.u.look(); await a.u.get('game'); const exe = path.join(a.packages.dir('game'), RUN.game);
    assert.strictEqual(inUse(exe), false);
    const busy = spawn(exe, ['-n', '60', '127.0.0.1'], { stdio: 'ignore', windowsHide: true, cwd: dir }); await wait(400);
    release('2027.1.15', { game: '2027.1.15' });
    try { assert.ok(inUse(exe) && a.packages.running('game')); await a.u.look(); await a.u.get('game'); assert.match(a.u.errors.game, /Close Zoo Tycoon/); assert.throws(() => a.packages.remove('game'), /Close Zoo Tycoon/); }
    finally { const gone = new Promise((r) => busy.once('exit', r)); busy.kill(); await gone; await wait(200); }
    assert.strictEqual(a.at('game'), '2027.1.8'); await a.u.get('game'); assert.strictEqual(a.at('game'), '2027.1.15'); assert.deepStrictEqual(downloads(a.packages), []);
  });
  await check("the player's own mods in the game's folder are kept, and last year's that came with it aren't", async () => {
    const a = launcher(), at = a.packages.dir('game'), mine = path.join(at, 'mods', 'mine', 'mod.json');
    fs.mkdirSync(path.dirname(mine), { recursive: true }); fs.writeFileSync(mine, 'mine'); fs.writeFileSync(path.join(at, RUN.game), 'old'); fs.writeFileSync(path.join(at, 'unins000.exe'), 'x');
    let taken = []; a.packages.takenOver = (...x) => taken.push(x); await a.u.look(); await a.u.get('game'); assert.strictEqual(fs.readFileSync(mine, 'utf8'), 'mine'); assert.deepStrictEqual(taken, [['game', at]]);
    const mark = JSON.parse(fs.readFileSync(path.join(at, MARK), 'utf8')); assert.deepStrictEqual(mark.mods, ['came with it']); assert.deepStrictEqual(a.packages.ownMods('game'), ['mine']);
    fs.writeFileSync(path.join(at, MARK), JSON.stringify({ ...mark, mods: [...mark.mods, 'dropped'] })); fs.mkdirSync(path.join(at, 'mods', 'dropped'));
    taken = []; await a.u.get('game'); assert.deepStrictEqual(fs.readdirSync(path.join(at, 'mods')).sort(), ['came with it', 'mine']); assert.deepStrictEqual(taken, []);
  });
  await check("Zoo Tycoon's folder, however its name was written down", async () => {
    const data = path.join(dir, 'found'); fs.mkdirSync(data); const ini = path.join(data, 'game-folder.txt');
    const zoo = (name) => { const d = path.join(dir, name); fs.mkdirSync(d); for (const f of ['animals.ztd', 'ui.ztd', 'scenery.ztd']) fs.writeFileSync(path.join(d, f), ''); return d; };
    const french = zoo('Jeux été'), russian = zoo('Зоо'), chosen = zoo('Chosen ゲーム');
    fs.writeFileSync(ini, Buffer.from(`${french}\n`, 'latin1')); assert.strictEqual(await game.findZooTycoon(data), french);
    fs.writeFileSync(ini, `${french}\n`); assert.strictEqual(await game.findZooTycoon(data), french);
    fs.writeFileSync(ini, Buffer.concat([Buffer.from(`${dir}\\`), Buffer.from([0xc7, 0xee, 0xee]), Buffer.from('\n')])); assert.strictEqual(await game.findZooTycoon(data), russian);
    assert.strictEqual(await game.findZooTycoon(data, chosen), chosen);
  });
  await check("an old installer's entry goes with its copy, and another copy's stays", async () => {
    const root = 'HKCU\\Software\\zt1-launcher-test', key = `${root}\\{3D042E10-EB97-4317-8B95-1039FCB8036A}_is1`, menu = path.join(dir, 'menu'), link = path.join(menu, 'ZT1-Engine', 'Uninstall ZT1-Engine.lnk'), mine = path.join(dir, 'Żoo', 'ZT1-Engine');
    const there = () => { try { execFileSync('reg', ['query', key], { stdio: 'ignore' }); return true; } catch { return false; } };
    fs.mkdirSync(path.dirname(link), { recursive: true }); fs.writeFileSync(link, '');
    try {
      execFileSync('reg', ['add', key, '/v', 'InstallLocation', '/d', `${mine}\\\\`, '/f'], { stdio: 'ignore' });
      await game.forgetInstaller('game', path.join(dir, 'other'), { root, menu }); assert.ok(there() && fs.existsSync(link));
      await game.forgetInstaller('game', mine, { root, menu }); assert.ok(!there() && !fs.existsSync(link));
    } finally { try { execFileSync('reg', ['delete', root, '/f'], { stdio: 'ignore' }); } catch { /* gone */ } }
  });
  console.log(`${ran} checks, all ok`);
})().catch((e) => { console.error(`FAILED ${e.stack}`); process.exitCode = 1; }).finally(() => fs.rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }));
