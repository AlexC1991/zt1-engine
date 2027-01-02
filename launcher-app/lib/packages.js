// Installing and updating the game and the Lab: one signed list per release
// says each package's file, size and SHA-512; a package is a zip of a
// ready-to-run folder, unpacked beside the old one and swapped in once it's
// been checked, so one that fails leaves the old one working.
'use strict';
// (Electron's own fs takes the Lab's app.asar for a folder)
let fs;
try { fs = require('original-fs'); } catch { fs = require('fs'); }
const path = require('path');
const crypto = require('crypto');
const { once } = require('events');
const { spawn } = require('child_process');

// Where releases are, in turn (as lab-app/update.js); every one is read and
// the newest signed list taken. The key is the Lab's own updates'
const SOURCES = [
  'https://api.coderook.com/v1/public/projects/batty-251/zt1-engine/updates/',
  'https://github.com/AlexC1991/zt1-engine/releases/latest/download/',
];
const PUBLIC_KEY = '-----BEGIN PUBLIC KEY-----\nMCowBQYDK2VwAyEABGQRg9tkIg53GGoBPFrdqdi1DV5/6sAa3Np2bYdA+hE=\n-----END PUBLIC KEY-----\n';
const LIST = 'ZT1-Launcher.json'; // (a name the old updaters never look for)
const MARK = 'zt1-package.json';  // (in a package's folder: which version it is)
// (the folders the old installers used, so shortcuts keep working)
const APPS = { game: { folder: 'ZT1-Engine', run: 'zt1-engine.exe' }, lab: { folder: 'ZT1-Lab', run: 'ZT1 Lab.exe', also: path.join('tree', 'engine', 'zt1-engine.exe') }, launcher: { folder: 'ZT1-Launcher' } };

function newer(a, b) {
  const x = String(a).split('.').map(Number), y = String(b).split('.').map(Number);
  for (let i = 0; i < 4; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) > (y[i] || 0);
  return false;
}
// What went wrong, in words the player can use
class Trouble extends Error { constructor(words, kind = '') { super(words); this.kind = kind; } }
const CLOSE = { game: 'Close Zoo Tycoon first, then try again.', lab: 'Close the ZT1 Lab first, then try again.' };
const OFFLINE = "Couldn't reach the download. Check your internet and try again.";

// Whether a program is running: Windows lets nobody write to one that is. (The
// game's working folder is the 2001 game's, so its own folder can be moved
// from under it)
function inUse(exe) {
  try { fs.closeSync(fs.openSync(exe, 'r+')); return false; } catch (e) { return e.code === 'EBUSY'; }
}

// The list: { payload: "<JSON>", signature } - the signature is of the
// payload's own bytes, so nothing in it can be changed
function openList(raw, key = PUBLIC_KEY) {
  const { payload, signature } = Object(JSON.parse(raw));
  const sig = Buffer.from(String(signature), 'base64');
  if (typeof payload !== 'string' || sig.length !== 64 || !crypto.verify(null, Buffer.from(payload), key, sig)) throw new Trouble("The update list isn't one we made, so it wasn't used.");
  const list = JSON.parse(payload);
  if (list.app !== 'zt1-launcher' || !/^\d+(\.\d+){2,3}$/.test(list.version)) throw new Trouble("The update list couldn't be read.");
  for (const [id, p] of Object.entries(Object(list.packages)))
    if (!APPS[id] || !(id === 'launcher' ? /^ZT1-Launcher-Setup-[\w.-]+\.exe$/ : /^[\w.-]+\.zip$/).test(p.file) || !/^\d+(\.\d+){2,3}$/.test(p.version) || !Number.isSafeInteger(p.size) || p.size < 1 || !Number.isSafeInteger(p.unpacked) || !/^[a-f0-9]{128}$/.test(p.sha512))
      throw new Trouble("The update list couldn't be read.");
  return list;
}
const sign = (list, privateKey) => { const payload = JSON.stringify(list); return JSON.stringify({ payload, signature: crypto.sign(null, Buffer.from(payload), privateKey).toString('base64') }); };

// A file a piece at a time, only as it's asked for (Node's Readable.toWeb goes
// on pushing after it's cancelled, and that error reaches nobody but the player)
function pieces(file, from) {
  let f = null;
  return new ReadableStream({
    async pull(c) {
      f ??= await fs.promises.open(file);
      const { bytesRead, buffer } = await f.read(Buffer.alloc(1 << 16), 0, 1 << 16, from);
      from += bytesRead;
      if (bytesRead) return c.enqueue(new Uint8Array(buffer.buffer, buffer.byteOffset, bytesRead));
      await f.close(); c.close();
    },
    cancel: () => f?.close(),
  }, { highWaterMark: 0 });
}

class Packages {
  // library: where the programs go; sources/key: a test's own; fetch: the app's
  // settled(id): the launcher's own errands with the program are over;
  // takenOver(id, dir): an old installer's copy has become the launcher's
  constructor({ library, sources = SOURCES, key = PUBLIC_KEY, fetch: get = fetch, tar, slow = 0, patience = 30000, settled = () => {}, takenOver = () => {} }) {
    Object.assign(this, { library, sources, key, get, slow, patience, settled, takenOver, list: null, tar: tar || path.join(process.env.SystemRoot || 'C:\\Windows', 'System32', 'tar.exe') });
  }
  dir(id) { return path.join(this.library, APPS[id].folder); }
  temp() { return path.join(this.library, '.download'); }
  // How much of its download is here already
  part(id) { const p = this.list?.packages?.[id]; try { return p ? Math.min(fs.statSync(path.join(this.temp(), p.file)).size, p.size) : 0; } catch { return 0; } }
  drop(id) { const p = this.list?.packages?.[id]; try { if (p) fs.rmSync(path.join(this.temp(), p.file), { force: true }); } catch { /* in use: the next time */ } }
  // Its program is running, or (the Lab) the game that came with it
  running(id) { return [APPS[id].run, APPS[id].also].some((f) => f && inUse(path.join(this.dir(id), f))); }
  // The version the launcher put here, or ''
  installed(id) {
    try { return fs.existsSync(path.join(this.dir(id), APPS[id].run)) ? String(JSON.parse(fs.readFileSync(path.join(this.dir(id), MARK), 'utf8')).version) : ''; } catch { return ''; }
  }

  async open(url, headers, signal) {
    if (url.startsWith('file:')) { // (a test's own folder)
      const file = new URL(url), from = Number(/\d+/.exec(headers.Range || '')?.[0] || 0);
      if (!fs.existsSync(file)) return { status: 404 };
      return { status: from ? 206 : 200, get body() { return pieces(file, from); }, text: async () => fs.readFileSync(file, 'utf8') };
    }
    return this.get(url, { headers, signal, redirect: 'follow' });
  }
  // The newest signed list any source has
  async look(signal) {
    let best = null, why = null;
    for (const base of this.sources) {
      try {
        const r = await this.open(base + LIST, { 'Cache-Control': 'no-cache' }, signal && AbortSignal.any([signal, AbortSignal.timeout(20000)]) || AbortSignal.timeout(20000));
        if (r.status !== 200) throw new Trouble(r.status === 404 ? "There's nothing to download yet." : OFFLINE, r.status === 404 ? 'none' : 'offline');
        const raw = await r.text();
        if (raw.length > 512 * 1024) throw new Trouble("The update list couldn't be read.");
        const list = openList(raw, this.key);
        if (!best || newer(list.version, best.version)) best = { ...list, base, raw };
      } catch (e) { if (!why || why.kind === 'offline') why = e instanceof Trouble ? e : new Trouble(OFFLINE, 'offline'); }
    }
    if (!best) throw why;
    return (this.list = best);
  }

  // One package downloaded, checked, unpacked and swapped in. say({ step,
  // done, total, rate }) as it goes; stopping keeps what has come so far
  async install(id, say = () => {}, signal = new AbortController().signal) {
    const p = this.list?.packages?.[id];
    if (!p) throw new Trouble("There's nothing to download yet.", 'none');
    const temp = this.temp(), zip = path.join(temp, p.file), fresh = path.join(temp, `${id}-new`), old = path.join(temp, `${id}-old`), dir = this.dir(id);
    const stop = () => { if (signal.aborted) throw new Trouble('Paused.', 'paused'); };
    try {
      fs.mkdirSync(temp, { recursive: true });
      this.recover(id);
      if (id !== 'launcher' && !this.mayReplace(id)) throw new Trouble(`There are other files in ${this.dir(id)}. Pick another folder in Settings.`, 'folder');
      // (what an earlier version left half downloaded)
      const wanted = Object.values(this.list.packages).map((x) => x.file);
      for (const f of fs.readdirSync(temp)) if (/\.(zip|exe)$/.test(f) && !wanted.includes(f)) try { fs.rmSync(path.join(temp, f), { force: true }); } catch { /* in use: the next time */ }
      this.space(p, zip);
      await this.download(p, zip, say, signal);
      stop();
      say({ step: 'checking' });
      if (await this.hash(zip) !== p.sha512) { fs.rmSync(zip, { force: true }); throw new Trouble("The download wasn't right, so it wasn't used. Try again.", 'damaged'); }
      stop();
      if (id === 'launcher') return zip; // (its own setup, run as it closes)
      say({ step: 'installing' });
      fs.rmSync(fresh, { recursive: true, force: true });
      fs.mkdirSync(fresh);
      await this.unpack(zip, fresh, signal);
      stop();
      if (!fs.existsSync(path.join(fresh, APPS[id].run))) throw new Trouble("The download wasn't right, so it wasn't used. Try again.", 'damaged');
      this.modKey(id, fresh);
      if (id === 'lab') this.names(fresh);
      const mods = this.inMods(fresh);
      await this.settled(id);
      stop();
      if (this.running(id)) throw new Trouble(CLOSE[id], 'open');
      this.keepMods(id, fresh);
      const scripts = id === 'lab' ? this.scripts(fresh) : undefined; // (the ones that come with it)
      if (id === 'lab') this.keepScripts(fresh);
      fs.writeFileSync(path.join(fresh, MARK), JSON.stringify({ app: id, version: p.version, mods, scripts }));
      const installer = fs.existsSync(path.join(dir, 'unins000.exe'));
      await this.swap(id, dir, fresh, old);
      // (it's in: what can't be cleared away now is the next time)
      for (const f of [zip, old, path.join(temp, `${id}-gone`)]) try { fs.rmSync(f, { recursive: true, force: true, maxRetries: 3, retryDelay: 200 }); } catch { /* */ }
      if (installer) this.takenOver(id, dir);
      return p.version;
    } catch (e) {
      if (signal.aborted) throw new Trouble('Paused.', 'paused');
      if (e instanceof Trouble) throw e;
      if (e.code === 'ENOSPC') throw new Trouble("There isn't enough space on the disk.", 'space');
      if (['EACCES', 'EPERM', 'EROFS'].includes(e.code)) throw new Trouble("Windows won't let the launcher write to that folder. Pick another in Settings.", 'folder');
      if (e.code === 'EBUSY') throw new Trouble('Something else is using those files. Close it, then try again.', 'open');
      throw new Trouble(OFFLINE, 'offline');
    }
  }
  // (what's left of the zip, the unpacked folder, and room to spare)
  space(p, zip) {
    let have = 0;
    try { have = fs.statSync(zip).size; } catch { /* from the start */ }
    const need = p.size - Math.min(have, p.size) + p.unpacked + (64 << 20), s = fs.statfsSync(this.temp()), free = s.bavail * s.bsize;
    if (free < need) throw new Trouble(`It needs ${Math.ceil((need - free) / (1 << 20)).toLocaleString('en')} MB more space on the disk.`, 'space');
  }
  // From where the list was, then the next place, carrying on from what has
  // come: a site may still be checking a new file for viruses, or stop part of
  // the way and call it done (measured: CodeRook, with the Lab's 743 MB). The
  // list says what's in the file wherever it comes from. It goes round for as
  // long as more keeps coming; a place that can only start again from nothing is
  // used when nothing else gets any further
  async download(p, zip, say, signal) {
    const had = () => { try { return fs.statSync(zip).size; } catch { return 0; } };
    if (had() > p.size) fs.rmSync(zip);
    say({ step: 'downloading', done: had(), total: p.size, rate: 0 });
    const places = [this.list.base, ...this.sources.filter((s) => s !== this.list.base)];
    for (let round = 0, stuck = 0; round < 20 && stuck < 2; round++) {
      const at = had();
      for (const base of places) {
        if (had() === p.size) return;
        try { await this.pull(base, p, zip, say, signal, stuck > 0); } catch (e) { if (signal?.aborted || !(e instanceof Trouble) || e.kind !== 'offline') throw e; }
      }
      stuck = had() > at ? 0 : stuck + 1;
    }
    if (had() !== p.size) throw new Trouble(OFFLINE, 'offline');
  }
  async pull(base, p, zip, say, signal, again) {
    let done = 0, r;
    try { done = fs.statSync(zip).size; } catch { /* from the start */ }
    const lost = () => new Trouble(OFFLINE, 'offline');
    // (one that takes the question and never answers is left after a while)
    const quiet = new AbortController(), wait = setTimeout(() => quiet.abort(), this.patience);
    try { r = await this.open(base + encodeURIComponent(p.file), done ? { Range: `bytes=${done}-` } : {}, signal ? AbortSignal.any([signal, quiet.signal]) : quiet.signal); } catch (e) { throw signal?.aborted ? e : lost(); } finally { clearTimeout(wait); }
    if (!(r.status === 200 && (!done || again)) && !(done && r.status === 206)) { r.body?.cancel?.().catch(() => {}); throw lost(); }
    if (r.status === 200) done = 0;
    const out = fs.createWriteStream(zip, { flags: done ? 'a' : 'w' });
    let bad = null, last = Date.now(), before = done, rate = 0, best = 0, mark = last, marked = done;
    out.on('error', (e) => { bad = e; });
    try {
      const reader = r.body.getReader();
      for (;;) {
        // (a line that has gone quiet is a lost one)
        let timer, got;
        try { got = await Promise.race([reader.read(), new Promise((_, no) => { timer = setTimeout(() => no(lost()), this.patience); })]); } catch (e) { reader.cancel().catch(() => {}); throw signal?.aborted ? e : lost(); } finally { clearTimeout(timer); }
        if (bad) throw bad;
        if (got.done) break;
        if (signal?.aborted) { reader.cancel().catch(() => {}); throw new Trouble('Paused.', 'paused'); }
        done += got.value.length;
        if (this.slow) await new Promise((ok) => setTimeout(ok, (got.value.length * 1000) / this.slow)); // (a test's)
        if (done > p.size) { reader.cancel().catch(() => {}); break; }
        if (!out.write(got.value)) await once(out, 'drain');
        const t = Date.now();
        // (and so is one that has slowed to next to nothing: GitHub's went from
        // tens of MB a second to 16 KB and stayed there; asked again, it's quick)
        if (t - mark > this.patience) { const n = ((done - marked) * 1000) / (t - mark); if (n < 100000 && n * 20 < best) { reader.cancel().catch(() => {}); throw lost(); } best = Math.max(best, n); mark = t; marked = done; }
        if (t - last > 400) { const n = ((done - before) * 1000) / (t - last); rate = rate ? rate * 0.7 + n * 0.3 : n; best = Math.max(best, rate); last = t; before = done; say({ step: 'downloading', done, total: p.size, rate }); }
      }
    } finally { await new Promise((ok) => out.destroyed ? ok() : out.end(ok)); }
    if (bad) throw bad;
    if (done > p.size) { fs.rmSync(zip, { force: true }); throw new Trouble("The download wasn't right, so it wasn't used. Try again.", 'damaged'); }
    if (done < p.size) throw lost();
  }
  hash(file) {
    return new Promise((ok, no) => { const h = crypto.createHash('sha512'); fs.createReadStream(file, { highWaterMark: 1 << 20 }).on('data', (b) => h.update(b)).on('error', no).on('end', () => ok(h.digest('hex'))); });
  }
  // (Windows' own tar: it reads zips, and never writes outside the folder. It's
  // run from in there: it can't open a full path with letters from outside the
  // PC's own language)
  unpack(zip, to, signal) {
    return new Promise((ok, no) => {
      const t = spawn(this.tar, ['-xf', path.relative(to, zip)], { cwd: to, windowsHide: true, stdio: 'ignore', signal });
      t.on('error', no);
      t.on('exit', (code) => (code === 0 ? ok() : no(new Trouble("The files couldn't be unpacked. Check there's space on the disk.", 'space'))));
    });
  }
  // The online mod list needs a random number of this copy's own beside
  // modrepo.dll (as installer/zt1-engine.iss MakeModRepoKey): the one it had,
  // or a new one
  modKey(id, fresh) {
    const at = id === 'lab' ? path.join('tree', 'engine') : '.';
    const mine = path.join(fresh, at, 'modrepo.key');
    if (!fs.existsSync(path.join(fresh, at, 'modrepo.dll')) || fs.existsSync(mine)) return;
    try { fs.copyFileSync(path.join(this.dir(id), at, 'modrepo.key'), mine); } catch { fs.writeFileSync(mine, crypto.randomBytes(32).toString('hex'), { flag: 'wx' }); }
  }
  // The mods in the game's own folder: the ones that came with it are named in
  // MARK, and the rest are the player's (an old installer's copy has no list,
  // so there it's the ones the new one doesn't have)
  inMods(dir) { try { return fs.readdirSync(path.join(dir, 'mods')); } catch { return []; } }
  ownMods(id) {
    if (id !== 'game') return [];
    let came = null;
    try { came = JSON.parse(fs.readFileSync(path.join(this.dir(id), MARK), 'utf8')).mods; } catch { /* an old installer's */ }
    return this.inMods(this.dir(id)).filter((f) => !Array.isArray(came) || !came.includes(f));
  }
  keepMods(id, fresh) {
    for (const f of this.ownMods(id)) {
      const from = path.join(this.dir(id), 'mods', f), to = path.join(fresh, 'mods', f);
      if (fs.existsSync(to)) continue;
      fs.mkdirSync(path.dirname(to), { recursive: true });
      if (fs.lstatSync(from).isSymbolicLink()) fs.symlinkSync(fs.readlinkSync(from), to, 'junction');
      else fs.cpSync(from, to, { recursive: true });
    }
  }
  // The Lab's own scripts are in its folder too (lab-app/main.js SCRIPTS), and
  // a player writes more there, or changes one: the ones that came with it are
  // in MARK with what was in them (an old installer's copy has no list, so
  // there any could be the player's). A changed one the new Lab also has goes
  // beside it, in scripts-before-update
  scriptsIn(dir) { return path.join(dir, 'tree', 're', 'lab', 'scripts'); }
  scripts(dir) {
    const at = this.scriptsIn(dir), all = {};
    const look = (sub) => {
      for (const f of fs.readdirSync(path.join(at, sub), { withFileTypes: true })) {
        const name = path.join(sub, f.name);
        if (f.isDirectory()) look(name); else if (f.isFile()) all[name] = crypto.createHash('sha256').update(fs.readFileSync(path.join(at, name))).digest('hex');
      }
    };
    if (fs.existsSync(at)) look('');
    return all;
  }
  ownScripts() {
    let came = null;
    try { came = JSON.parse(fs.readFileSync(path.join(this.dir('lab'), MARK), 'utf8')).scripts; } catch { /* an old installer's */ }
    return Object.entries(this.scripts(this.dir('lab'))).filter(([f, h]) => !came || came[f] !== h).map(([f]) => f);
  }
  keepScripts(fresh) {
    const from = this.scriptsIn(this.dir('lab')), to = this.scriptsIn(fresh), aside = `${from}-before-update`;
    if (fs.existsSync(aside)) fs.cpSync(aside, `${to}-before-update`, { recursive: true });
    for (const f of this.ownScripts()) {
      const mine = path.join(from, f), its = path.join(to, f);
      let at = its;
      if (fs.existsSync(its)) {
        if (fs.readFileSync(mine).equals(fs.readFileSync(its))) continue;
        at = this.aside(`${to}-before-update`, f, fs.readFileSync(mine));
        if (!at) continue;
      }
      fs.mkdirSync(path.dirname(at), { recursive: true });
      fs.copyFileSync(mine, at);
    }
  }
  // Where a file put aside goes, by the Lab's version: never over another one
  // ('' when the same one is there already)
  aside(folder, file, bytes) {
    const was = this.installed('lab') || 'alpha';
    for (let n = 1; ; n++) {
      const at = path.join(folder, n > 1 ? `${was} (${n})` : was, file);
      if (!fs.existsSync(at)) return at;
      if (fs.readFileSync(at).equals(bytes)) return '';
    }
  }
  // The names a player gave the original's functions are kept inside the Lab's
  // own folder (re/kb.py, made_functions.json): the ones the new one doesn't
  // have go into it, and each old list stays beside it
  nameFiles() { return ['knowledge.json', 'made_functions.json', 'knowledge-before-update'].map((f) => path.join(this.dir('lab'), 'tree', 're', f)); }
  names(fresh) {
    const re = (d, f) => path.join(d, 'tree', 're', f), old = this.dir('lab');
    try { if (fs.existsSync(re(old, 'made_functions.json'))) fs.copyFileSync(re(old, 'made_functions.json'), re(fresh, 'made_functions.json')); } catch { /* none */ }
    const list = re(old, 'knowledge.json'), kept = re(fresh, 'knowledge-before-update');
    if (fs.existsSync(re(old, 'knowledge-before-update'))) fs.cpSync(re(old, 'knowledge-before-update'), kept, { recursive: true });
    if (fs.existsSync(list)) {
      const at = this.aside(kept, 'knowledge.json', fs.readFileSync(list));
      if (at) { fs.mkdirSync(path.dirname(at), { recursive: true }); fs.copyFileSync(list, at); }
    }
    try {
      const was = JSON.parse(fs.readFileSync(re(old, 'knowledge.json'), 'utf8')), now = JSON.parse(fs.readFileSync(re(fresh, 'knowledge.json'), 'utf8'));
      let added = 0;
      for (const [part, list] of Object.entries(was)) if (!Array.isArray(list) && now[part] && !Array.isArray(now[part]))
        for (const [k, v] of Object.entries(Object(list))) if (!Object.hasOwn(now[part], k)) { now[part][k] = v; added++; }
      if (added) fs.writeFileSync(re(fresh, 'knowledge.json'), JSON.stringify(now, null, 1));
    } catch { /* none, or not one we can read: the new one as it is */ }
  }
  // Whether a folder may be put aside for a new one: the launcher's own, or an
  // old installer's - never a source checkout or anybody's other files
  mayReplace(id) {
    const dir = this.dir(id), has = (f) => fs.existsSync(path.join(dir, f));
    return !fs.existsSync(dir) || !fs.readdirSync(dir).length || has(MARK) || (has(APPS[id].run) && has('unins000.exe') && !has('.git') && !has('src'));
  }
  // (a virus scanner or the search can have a file of thousands open for a
  // moment, and Windows won't rename its folder then)
  async move(from, to) {
    for (let i = 0; ; i++) try { return fs.renameSync(from, to); } catch (e) {
      if (i === 12 || !['EPERM', 'EACCES', 'EBUSY'].includes(e.code)) throw e;
      await new Promise((r) => setTimeout(r, 250));
    }
  }
  // The new folder in place of the old: put back if it can't be
  async swap(id, dir, fresh, old) {
    fs.rmSync(old, { recursive: true, force: true });
    const had = fs.existsSync(dir);
    try { if (had) await this.move(dir, old); } catch { throw new Trouble(CLOSE[id], 'open'); }
    try { await this.move(fresh, dir); } catch (e) { if (had) await this.move(old, dir); throw e.code === 'ENOENT' ? e : new Trouble('Something else is using those files. Close it, then try again.', 'open'); }
  }
  // (the PC went off between the two renames: the old one goes back)
  recover(id) {
    const going = `${this.dir(id)}-going`; // (canGo's)
    if (fs.existsSync(going) && !fs.existsSync(this.dir(id))) fs.renameSync(going, this.dir(id));
    const old = path.join(this.temp(), `${id}-old`);
    if (fs.existsSync(old) && !fs.existsSync(this.dir(id))) fs.renameSync(old, this.dir(id));
  }
  // Whether its folder can go: asked before anything of the player's in it is
  // put in the Recycle Bin (something else can be using it)
  async canGo(id) {
    if (this.running(id)) throw new Trouble(CLOSE[id], 'open');
    const dir = this.dir(id), aside = `${dir}-going`;
    fs.rmSync(aside, { recursive: true, force: true });
    try { await this.move(dir, aside); } catch { throw new Trouble('Something else is using its folder. Close it, then try again.', 'open'); }
    await this.move(aside, dir);
  }
  // Only a folder this launcher installed
  remove(id) {
    if (!this.installed(id)) return;
    if (this.running(id)) throw new Trouble(CLOSE[id], 'open');
    const gone = path.join(this.temp(), `${id}-gone`); // (not -old, which recover puts back)
    fs.mkdirSync(this.temp(), { recursive: true });
    fs.rmSync(gone, { recursive: true, force: true });
    try { fs.renameSync(this.dir(id), gone); } catch { throw new Trouble(CLOSE[id], 'open'); }
    try { fs.rmSync(gone, { recursive: true, force: true, maxRetries: 3, retryDelay: 200 }); } catch { /* the next time */ }
  }
}
module.exports = { Packages, Trouble, OFFLINE, APPS, inUse, LIST, MARK, newer, openList, sign };
