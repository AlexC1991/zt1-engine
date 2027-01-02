// ZT1 Launcher: installs, updates and opens Zoo Tycoon (zt1-engine) and the
// ZT1 Lab, looks after the player's mods, and asks a new player how they want
// to play.
//   --try <folder>          settings, mods and programs of its own, the game's
//                           too (for testing)
//   --feed <folder>         with --try: a release from a folder, signed with the
//                           key.pem in it; --slow <bytes a second> to watch it
//   --shots <folder>        each screen as a picture, then it closes; with --try,
//                           also clicks through the quiz (walk.txt)
//   --no-game               as on a PC without Zoo Tycoon
'use strict';
const { app, BrowserWindow, ipcMain, dialog, shell, screen, Menu, Tray } = require('electron');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawn } = require('child_process');
const { pathToFileURL } = require('url');
const { Settings, QUESTIONS } = require('./lib/settings');
const { Config } = require('./lib/config');
const { Mods } = require('./lib/mods');
const { Packages, inUse } = require('./lib/packages');
const { Updates } = require('./lib/updates');
const { Stars } = require('./lib/stars');
const { Releases } = require('./lib/releases');
const { Art } = require('./lib/art');
const engine = require('./lib/engine');
const game = require('./lib/game');

const WIDTH = 1080, HEIGHT = 672;
const PAGES = { github: 'https://github.com/AlexC1991/zt1-engine', coderook: 'https://coderook.com/batty-251/zt1-engine', releases: 'https://github.com/AlexC1991/zt1-engine/releases' };
const arg = (name) => { const i = process.argv.indexOf(name); return i > 0 ? process.argv[i + 1] || '' : ''; };
const tryDir = arg('--try'), shotsDir = arg('--shots');
const dataDir = tryDir ? path.resolve(tryDir) : path.join(process.env.LOCALAPPDATA || app.getPath('home'), 'zt1-engine'); // (Paths::setup's)
const documents = () => { try { return app.getPath('documents'); } catch { return path.join(os.homedir(), 'Documents'); } }; // (moved to a drive that isn't there now)
const zoosDir = tryDir ? path.join(dataDir, 'Saved Games') : path.join(documents(), 'zt1-engine', 'Saved Games'); // (SaveGame::folder's)
const settings = new Settings(dataDir);
app.setPath('userData', path.join(dataDir, 'launcher'));
app.setAppUserModelId('zt1.launcher'); // (its shortcuts' own, installer/zt1-launcher.iss: one button on the taskbar)
const config = new Config(dataDir), mods = new Mods(dataDir, settings), feed = tryDir && arg('--feed');
const practice = feed ? require('./test/practice')(path.resolve(feed)) : null; // (a test's own mod list)
const usualLibrary = tryDir ? path.join(dataDir, 'library') : path.join(process.env.LOCALAPPDATA || dataDir, 'Programs');
const packages = new Packages({ library: config.all.library || usualLibrary, slow: tryDir ? +arg('--slow') : 0,
  settled: async (id) => { while (id === 'game' && asking) await new Promise((r) => setTimeout(r, 100)); },
  takenOver: (id, dir) => { if (!tryDir) game.forgetInstaller(id, dir).catch(() => {}); },
  ...(feed ? { sources: [pathToFileURL(path.resolve(feed)).href + '/'], key: fs.readFileSync(path.join(feed, 'key.pem'), 'utf8') } : {}) });
const program = (id) => (id === 'launcher' ? { exe: process.execPath, version: app.getVersion(), ours: true } : game.app(id, packages, !tryDir));
const updates = new Updates({ packages, dataDir, app: program, version: app.getVersion(), config, changed: () => tell() });

const releases = new Releases({ dataDir });
const art = new Art(path.join(dataDir, 'launcher', 'art'));
const stars = new Stars({ dataDir, changed: () => tell() });

let win = null, tray = null, zooTycoon = '', leaving = false, getting = null;
const opened = new Set(); // (what this launcher opened and is still open)
let asking = 0;           // (the questions to the game going on: ask)
const seen = new Set();   // (and what was found open: it closes after Play, and is opened again)
const isOpen = (id) => opened.has(id) || seen.has(id);
function lookOpen() {
  const was = [...seen].join();
  // (the launcher's own question to the game isn't the player's game)
  for (const id of ['game', 'lab']) if (id !== 'game' || !asking) { const { exe } = program(id); if (exe && inUse(exe)) seen.add(id); else seen.delete(id); }
  if (was !== [...seen].join()) tell();
}

function state() {
  return {
    version: app.getVersion(), hasSettings: settings.exist(), original: settings.isOriginal(), answers: settings.answers(), questions: QUESTIONS.map((q) => q.id),
    zooTycoon, apps: Object.fromEntries(['game', 'lab'].map((id) => { const { exe, version, ours } = program(id); return [id, { here: !!exe, version, ours, open: isOpen(id) }]; })),
    config: { ...config.all, library: packages.library }, modsFolder: mods.folder(), saves: zoosDir, updates: updates.state(), getting, stars: stars.count,
  };
}
// (at most ten times a second)
let telling = null;
function tell() {
  telling ||= setTimeout(() => {
    telling = null;
    if (win && !win.isDestroyed()) win.webContents.send('state', state());
    if (leaving && !updates.job && !getting) app.quit();
  }, 100);
}
async function look() {
  zooTycoon = process.argv.includes('--no-game') ? '' : await game.findZooTycoon(dataDir, config.all.zooTycoon);
}
// What the game is told: whose settings, where Zoo Tycoon is, and that mods
// and updates are the launcher's
function told() {
  return { ZT1_LAUNCHER: '1', ...(zooTycoon ? { ZT1_GAME_DIR: zooTycoon, ZT1_EXE: path.join(zooTycoon, 'zoo.exe') } : {}), ...(tryDir ? { ZT1_CONFIG_PATH: settings.file, ZT1_MODS_CONFIG: mods.cfg } : {}) };
}
// ---- beside the clock: where it goes when it's minimized, if the player likes
function trayMenu() {
  const can = (id) => !!program(id).exe && !isOpen(id) && !changing(id) && (id === 'lab' || (!!zooTycoon && settings.exist()));
  const go = (id) => async () => { const r = await open(id); if (r.error) { bring(); dialog.showMessageBox(win, { type: 'warning', title: 'ZT1 Launcher', message: r.error }); } };
  return Menu.buildFromTemplate([{ label: 'Show the launcher', click: bring }, { type: 'separator' },
    { label: 'Play Zoo Tycoon', enabled: can('game'), click: go('game') }, { label: 'Open ZT1 Lab', enabled: can('lab'), click: go('lab') },
    { type: 'separator' }, { label: 'Close the launcher', click: () => app.quit() }]);
}
function needTray(need) {
  if (need && !tray) {
    tray = new Tray(path.join(__dirname, 'icon.ico'));
    tray.setToolTip('ZT1 Launcher');
    tray.on('click', bring);
    tray.on('right-click', () => { lookOpen(); tray.popUpContextMenu(trayMenu()); }); // (made then, so it's up to date)
  } else if (!need && tray) { tray.destroy(); tray = null; }
}
function toTray() {
  needTray(true);
  win.hide();
  if (!config.all.toldTray && !shotsDir) { saving(() => config.set('toldTray', true)); tray.displayBalloon({ title: 'ZT1 Launcher is still here', content: 'Click its icon beside the clock to bring it back. You can change this in Settings.', iconType: 'info' }); }
}
function bring() {
  if (!win || win.isDestroyed()) return;
  leaving = false; // (they want it after all)
  if (win.isMinimized()) win.restore();
  win.show(); win.focus();
  // (it may have been away for days)
  if (!shotsDir && config.all.check && Date.now() - updates.looked > 3600000) updates.look();
}
// (its files are being changed)
const changing = (id) => updates.job?.id === id && updates.job.step !== 'downloading';
function open(id) {
  return new Promise((done) => {
    const { exe } = program(id);
    if (!exe) return done({ error: "It isn't installed." });
    lookOpen();
    if (isOpen(id)) return done({ error: "It's open already." });
    if (changing(id)) return done({ error: "It's being updated. Give it a moment." });
    const env = { ...process.env, ...told() };
    delete env.ELECTRON_RUN_AS_NODE;
    const child = spawn(exe, [], { cwd: path.dirname(exe), detached: true, stdio: 'ignore', env });
    child.once('error', () => done({ error: "Windows couldn't open it. Try again, or repair it in Settings." }));
    child.once('exit', () => { opened.delete(id); lookOpen(); tell(); });
    child.once('spawn', () => {
      child.unref(); opened.add(id); done(state());
      // (a download is finished first, out of the way)
      setTimeout(() => { if (config.all.stay || updates.job || getting) { leaving = !config.all.stay; win.minimize(); if (config.all.tray) toTray(); tell(); } else app.quit(); }, 400);
    });
  });
}
const saving = (fn) => {
  try { const wrong = fn(); return typeof wrong === 'string' && wrong ? { error: wrong } : state(); } catch { return { error: "It couldn't be saved. Check there's space on the disk." }; }
};
async function pickFolder(title, from) {
  const picked = await dialog.showOpenDialog(win, { title, defaultPath: from, properties: ['openDirectory', 'createDirectory'] });
  return picked.canceled ? '' : picked.filePaths[0];
}
const canWrite = (dir) => { try { fs.mkdirSync(dir, { recursive: true }); const f = path.join(dir, '.zt1-try'); fs.writeFileSync(f, ''); fs.rmSync(f); return true; } catch { return false; } };

// ---- mods. Bringing one in and the online list are the game's own work
const gameDir = () => { const { exe } = program('game'); return exe && path.dirname(exe); };
async function ask(command, args, more) {
  lookOpen(); asking++;
  try { return await engine.ask(program('game').exe, [command, ...args], { env: told(), ...more }); } finally { asking--; lookOpen(); }
}
// Why the game can't be asked, or ''
const cannot = (command, old) => (!program('game').exe ? 'Install Zoo Tycoon first.' : !zooTycoon ? 'Find your Zoo Tycoon first.' : changing('game') ? 'Zoo Tycoon is being updated. Give it a moment.' : engine.knows(program('game').exe, command) ? '' : old);
// The game reads only plain letters in what it's given: a mod from a folder
// with others in its name is copied somewhere plain first
const plain = (s) => !/[^\x00-\x7f]/.test(s);
function plainly(file) {
  const from = path.basename(file).toLowerCase() === 'mod.json' ? path.dirname(file) : file;
  for (const dir of [os.tmpdir(), process.env.PUBLIC, process.env.ProgramData]) if (dir && plain(dir)) try {
    const made = fs.mkdtempSync(path.join(dir, 'zt1-mod-')), to = path.join(made, path.basename(from));
    try { fs.cpSync(from, to, { recursive: true }); return { made, file: to }; } catch { fs.rmSync(made, { recursive: true, force: true }); }
  } catch { /* the next */ }
  return null;
}
let known = new Map(); // (as last read, for the page's pictures and sizes)
function modList() {
  const { exe } = program('game'), all = mods.list(gameDir());
  known = new Map(all.map((m) => [m.folder, m]));
  return {
    folder: mods.folder(), here: !!exe,
    list: all.map(({ path: _, art: __, picture, ...m }) => ({ ...m, picture: !!picture })),
  };
}
const modded = (wrong) => (wrong ? { error: wrong } : modList());
const found = (folder) => mods.list(gameDir()).find((m) => m.folder === folder);
async function sizeOf(dir) {
  let n = 0;
  for (const e of await fs.promises.readdir(dir, { withFileTypes: true }).catch(() => [])) {
    if (e.isDirectory()) n += await sizeOf(path.join(dir, e.name));
    else if (e.isFile()) n += (await fs.promises.stat(path.join(dir, e.name)).catch(() => ({ size: 0 }))).size;
  }
  return n;
}
async function addMod(file) {
  const wrong = cannot('--import-mod', "Update Zoo Tycoon first: this version can't bring a mod in.");
  if (wrong) return { error: wrong };
  if (!file) {
    const picked = await dialog.showOpenDialog(win, { title: 'Add a mod', properties: ['openFile'], filters: [{ name: 'Mods', extensions: ['ztd', 'zip', 'json'] }] });
    if (picked.canceled) return modList();
    [file] = picked.filePaths;
  }
  const name = path.basename(path.basename(file).toLowerCase() === 'mod.json' ? path.dirname(file) : file);
  if (!plain(name)) return { error: `The game can't read the name "${name}". Give it plain letters, then try again.` };
  const copy = plain(file) ? { file } : plainly(file);
  if (!copy) return { error: 'The game can\'t read that folder\'s name. Move the mod to one with plain letters, such as C:\\Mods.' };
  const r = await ask('--import-mod', [copy.file]);
  if (copy.made) fs.rm(copy.made, { recursive: true, force: true }, () => {});
  if (!r?.ok) return { error: r?.message || "It couldn't be added." };
  return { ...modList(), added: r.folder };
}
async function removeMod(folder) {
  const m = found(folder);
  if (!m || m.bundled) return modList();
  const wrong = m.on ? mods.switchTo(folder, false, gameDir()) : '';
  if (wrong) return { error: wrong };
  try {
    if (fs.lstatSync(m.path).isSymbolicLink()) fs.unlinkSync(m.path); // (a link: only the link)
    else await shell.trashItem(m.path);
  } catch { return { error: "It couldn't be removed. Close anything that's using it, then try again." }; }
  return modList();
}

const handlers = {
  state,
  original: () => saving(() => settings.saveOriginal()),
  answers: (given) => saving(() => settings.saveAnswers(Object(given))),
  switchTo: (v) => saving(() => settings.switchTo(String(v?.id), !!v?.on)),
  open: (id) => open(id === 'lab' ? 'lab' : 'game'),
  news: () => releases.list(updates.list),
  // (a link in the notes: the project's own two sites only)
  link: (url) => { try { const u = new URL(String(url)); if (u.protocol === 'https:' && ['github.com', 'coderook.com', 'www.coderook.com'].includes(u.hostname)) shell.openExternal(u.href); } catch { /* not one */ } },
  page: (name) => { if (Object.hasOwn(PAGES, name)) shell.openExternal(PAGES[name]); },
  look: () => { updates.look(); return state(); },
  install: (id) => { if (!['game', 'lab'].includes(id)) return state(); const wrong = updates.blocked(id) || (id === 'game' && getting ? 'Wait for the mod to finish first.' : ''); if (wrong) return { error: wrong }; updates.get(id); return state(); },
  pause: () => { updates.pause(); return state(); },
  cancel: async (id) => { await updates.cancel(id === 'lab' ? 'lab' : 'game'); return state(); },
  async remove(id) {
    if (id !== 'lab' && id !== 'game') return state();
    if (updates.job?.id === id) return { error: "It's being updated. Give it a moment." };
    if (id === 'game' && getting) return { error: 'Wait for the mod to finish first.' };
    await packages.settled(id);
    try {
      if (packages.installed(id)) await packages.canGo(id);
      // (mods the player put in the game's own folder: to the Recycle Bin)
      if (!packages.running(id)) for (const f of packages.ownMods(id)) await shell.trashItem(path.join(packages.dir(id), 'mods', f));
      if (id === 'lab' && !packages.running(id)) {
        const at = packages.scriptsIn(packages.dir(id));
        for (const f of [...packages.ownScripts().map((s) => path.join(at, s)), `${at}-before-update`, ...packages.nameFiles()]) if (fs.existsSync(f)) await shell.trashItem(f);
      }
      packages.remove(id); return state();
    } catch (e) { return { error: e.kind ? e.message : "It couldn't be removed. Close anything that's using it, then try again." }; }
  },
  // (its own setup, checked when it came down, run as this closes)
  async updateLauncher() {
    if (updates.job && updates.job.id !== 'launcher') return { error: 'Wait for the download to finish first.' };
    if (!await updates.getLauncher()) return updates.errors.launcher ? { error: updates.errors.launcher } : state();
    if (!app.isPackaged) return { error: "This is a test copy of the launcher, so it can't restart as the new one." };
    return new Promise((done) => {
      const child = spawn(updates.setup, ['/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/RELAUNCH'], { detached: true, stdio: 'ignore' });
      child.once('error', () => { updates.setup = ''; done({ error: "Windows couldn't open the launcher's update. Try again." }); });
      child.once('spawn', () => { child.unref(); done(state()); app.quit(); });
    });
  },
  setting: (v) => saving(() => { if (['check', 'auto', 'stay', 'tray'].includes(v?.name)) config.set(v.name, v.value); if (v?.name === 'tray') needTray(config.all.tray); }),
  shortcut: (id) => saving(() => { const { exe } = program(id === 'lab' ? 'lab' : 'game'); if (exe && !shell.writeShortcutLink(path.join(app.getPath('desktop'), id === 'lab' ? 'ZT1 Lab.lnk' : 'Zoo Tycoon.lnk'), { target: exe, cwd: path.dirname(exe) })) return "The shortcut couldn't be made."; }),
  show: async (what) => { const dir = { mods: mods.folder(), saves: zoosDir }[what]; if (dir && canWrite(dir)) await shell.openPath(dir); return state(); },
  async library() {
    if (updates.job) return { error: 'Wait for the download to finish first.' };
    if (['game', 'lab'].some((id) => packages.installed(id))) return { error: "Remove what's installed there first, then pick another folder." };
    const dir = await pickFolder('Where should Zoo Tycoon and the ZT1 Lab go?', packages.library);
    if (!dir) return state();
    if (game.looksLikeGame(dir) || /[()]/.test(dir) || !canWrite(dir)) return { error: game.looksLikeGame(dir) ? 'Not in the 2001 game\'s own folder, please. Pick another.' : /[()]/.test(dir) ? "The Lab can't run from a folder with brackets in its name. Pick another." : "Windows won't let the launcher write there. Pick another." };
    return saving(() => { config.set('library', dir); packages.library = dir; updates.errors = {}; });
  },
  async find() {
    const dir = await pickFolder('Where is Zoo Tycoon? (the folder with zoo.exe and animals.ztd)', zooTycoon || undefined);
    if (!dir) return state();
    if (!game.looksLikeGame(dir)) return { error: "That folder isn't Zoo Tycoon. Pick the one with zoo.exe and animals.ztd in it." };
    const kept = saving(() => { fs.mkdirSync(dataDir, { recursive: true }); if (plain(dir)) fs.writeFileSync(path.join(dataDir, 'game-folder.txt'), dir + '\n'); config.set('zooTycoon', dir); }); // (the file is for the game opened by itself)
    if (kept.error) return kept;
    await look();
    return state();
  },
  mods: modList,
  // (its own picture, or its animal or building drawn from its files)
  async modPicture(folder) {
    const m = known.get(folder) || found(folder);
    if (!m) return null;
    try {
      const own = mods.picture(m);
      if (own) return { src: own, sprite: false };
      const b = await art.of(m.path, zooTycoon, m.art);
      return b ? { src: `data:image/png;base64,${b.toString('base64')}`, sprite: true } : null;
    } catch { return null; }
  },
  modSize: (folder) => { const m = known.get(folder) || found(folder); return m ? sizeOf(m.path) : 0; },
  modSwitch: (v) => modded(mods.switchTo(String(v?.folder), !!v?.on, gameDir())),
  modSet: (v) => { mods.set(String(v?.folder), String(v?.name), Number(v?.value), gameDir()); return modList(); },
  modAdd: (file) => addMod(typeof file === 'string' ? file : ''),
  modRemove: (folder) => removeMod(String(folder)),
  async modFolder() {
    const dir = await pickFolder('Where should your mods be kept?', mods.folder());
    if (!dir) return modList();
    if (!canWrite(dir)) return { error: "Windows won't let the launcher write there. Pick another." };
    return modded(mods.moveTo(dir));
  },
  async modFind() {
    if (practice) return { mods: practice.list() };
    const wrong = cannot('--mod-repo', 'The online list comes with the next version of Zoo Tycoon.');
    if (wrong) return { error: wrong };
    const r = await ask('--mod-repo', ['list']);
    return r?.ok ? { mods: Object(r.catalogue).mods || [] } : { error: r?.message || "Couldn't get the list. Check your internet." };
  },
  async modGet(v) {
    if (getting) return { error: 'One mod at a time, please.' };
    if (updates.job?.id === 'game') return { error: 'Wait for Zoo Tycoon to finish first.' };
    if (practice) return practice.get(v, { say: (g) => { getting = g; tell(); }, stopper: (fn) => { handlers.modStop = fn; }, to: mods.folder(), done: modList });
    const stop = new AbortController();
    getting = { mod: String(v?.mod), part: String(v?.part), name: String(v?.name), done: 0, total: 0 }; tell();
    handlers.modStop = () => stop.abort();
    const r = await ask('--mod-repo', ['install', getting.mod, getting.part], { signal: stop.signal, each: (l) => { if (l.total) { Object.assign(getting, { done: l.done, total: l.total }); tell(); } } });
    getting = null; tell();
    return r?.ok ? modList() : { error: stop.signal.aborted ? 'Stopped.' : r?.message || "It couldn't be downloaded. Check your internet." };
  },
};
for (const [name, fn] of Object.entries(handlers)) ipcMain.handle(name, (e, value) => (e.senderFrame === win?.webContents.mainFrame ? fn(value) : null));
ipcMain.handle('modStop', () => { handlers.modStop?.(); });

// A small screen gets a smaller launcher, never a cut-off one
function fitted() {
  const { width, height } = screen.getPrimaryDisplay().workAreaSize;
  return Math.min(1, (width - 20) / WIDTH, (height - 20) / HEIGHT);
}
async function start() {
  Menu.setApplicationMenu(null);
  // (a test keeps its mods to itself, the game it opens too)
  if (tryDir && !mods.read().folder) mods.moveTo(path.join(dataDir, 'mods'));
  await look(); lookOpen();
  const zoom = shotsDir ? 1 : fitted();
  win = new BrowserWindow({
    width: Math.round(WIDTH * zoom), height: Math.round(HEIGHT * zoom), useContentSize: true, resizable: false, maximizable: false, fullscreenable: false,
    title: 'ZT1 Launcher', icon: path.join(__dirname, 'icon.ico'), show: false, backgroundColor: '#0f1512',
    titleBarStyle: 'hidden', titleBarOverlay: { color: '#00000000', symbolColor: '#ffffff', height: 32 },
    webPreferences: { preload: path.join(__dirname, 'preload.js'), contextIsolation: true, nodeIntegration: false, sandbox: true, zoomFactor: zoom, spellcheck: false },
  });
  win.on('minimize', () => { if (config.all.tray) toTray(); });
  win.on('restore', () => { leaving = false; });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-navigate', (e) => e.preventDefault());
  if (!shotsDir) win.once('ready-to-show', () => win.show());
  await win.loadFile(path.join(__dirname, 'renderer', 'index.html'));
  if (shotsDir) { await require('./test/shots')({ win, dir: shotsDir, QUESTIONS, settings, packages, updates, mods, config, feed, tryDir, dataDir, outside: { bring, trayMenu, tray: () => tray, lookOpen, tell, ask } }); app.quit(); }
  else {
    needTray(config.all.tray);
    if (config.all.check) updates.look();
    stars.look(); setInterval(() => stars.look(), 10 * 60000);
    win.on('focus', () => { stars.look(); lookOpen(); });
    setInterval(() => { if (win && !win.isDestroyed() && win.isVisible()) lookOpen(); }, 4000);
  }
}
// (a covered window isn't drawn, so its pictures would be of the screen before)
if (shotsDir) app.commandLine.appendSwitch('disable-features', 'CalculateNativeWinOcclusion');
if (!shotsDir && !app.requestSingleInstanceLock()) app.quit();
else {
  app.on('second-instance', bring);
  app.whenReady().then(start);
  app.on('window-all-closed', () => app.quit());
}
