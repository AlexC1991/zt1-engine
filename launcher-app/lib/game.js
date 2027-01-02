// Where things are: the player's Zoo Tycoon (as src/Paths.cpp finds it), the
// game and the Lab.
'use strict';
const fs = require('fs');
const path = require('path');
const { execFile } = require('child_process');

const looksLikeGame = (dir) => !!dir && ['animals.ztd', 'ui.ztd', 'scenery.ztd'].filter((f) => fs.existsSync(path.join(dir, f))).length >= 2;

// (asked for in UTF-8: a folder's name can have any letters)
function registry(key, value, more = '') {
  return new Promise((done) => {
    execFile('cmd.exe', ['/d', '/s', '/c', `"chcp 65001>nul & reg query "${key}" /v ${value}${more}"`], { windowsHide: true, timeout: 4000, windowsVerbatimArguments: true },
      (err, out) => done(err ? '' : (new RegExp(`${value}\\s+REG_SZ\\s+(.+)`).exec(out) || [])[1]?.trim() || ''));
  });
}
// The game writes game-folder.txt in the PC's own language's letters, which
// nothing says: each way of reading it is tried until there's a game there
const LETTERS = ['utf-8', ...[1252, 1250, 1251, 1253, 1254, 1255, 1256, 1257, 1258, 874].map((n) => `windows-${n}`), 'shift_jis', 'gbk', 'euc-kr', 'big5'];
// What the bytes can say, in each of them
function* readings(bytes) { for (const letters of LETTERS) try { yield new TextDecoder(letters, { fatal: true }).decode(bytes); } catch { /* not these */ } }
function remembered(file) {
  let bytes;
  try { bytes = fs.readFileSync(file); } catch { return ''; } // (not chosen yet)
  for (const t of readings(bytes)) { const dir = t.split(/\r?\n/)[0]; if (looksLikeGame(dir)) return dir; }
  return '';
}
// chosen: what the player picked in the launcher
async function findZooTycoon(dataDir, chosen) {
  const tries = [process.env.ZT1_GAME_DIR, chosen, remembered(path.join(dataDir, 'game-folder.txt'))];
  for (const dir of tries) if (looksLikeGame(dir)) return dir;
  for (const dir of [await registry('HKLM\\SOFTWARE\\Microsoft\\Microsoft Games\\Zoo Tycoon\\1.0', 'AppPath', ' /reg:32'), 'C:\\Program Files (x86)\\Microsoft Games\\Zoo Tycoon', 'C:\\Program Files\\Microsoft Games\\Zoo Tycoon',
    'C:\\Program Files (x86)\\EA Games\\Zoo Tycoon', 'C:\\Program Files (x86)\\GOG Galaxy\\Games\\Zoo Tycoon', 'C:\\Program Files (x86)\\Steam\\steamapps\\common\\Zoo Tycoon', 'C:\\GOG Games\\Zoo Tycoon'])
    if (looksLikeGame(dir)) return dir;
  return '';
}

// The game and the Lab: the launcher's own, or one the installers there were
// before it put in the usual place (its version read from the program itself:
// Windows' list of programs can be out of date)
const { APPS } = require('./packages');
const versions = new Map();
// (app.asar read by hand: Electron's own reading of it keeps the file open for
// as long as the launcher runs, and the Lab's folder could never be replaced.
// Its start: 4, the header's size, two more sizes, then the list of files)
let plainFs;
try { plainFs = require('original-fs'); } catch { plainFs = fs; }
function asarVersion(file) {
  const f = plainFs.openSync(file, 'r');
  try {
    const read = (size, at) => { const b = Buffer.alloc(size); if (plainFs.readSync(f, b, 0, size, at) !== size) throw new Error('cut short'); return b; };
    const sizes = read(16, 0), one = JSON.parse(read(sizes.readUInt32LE(12), 16).toString('utf8')).files['package.json'];
    return String(JSON.parse(read(one.size, 8 + sizes.readUInt32LE(4) + Number(one.offset)).toString('utf8')).version);
  } finally { plainFs.closeSync(f); }
}
function versionOf(id, exe) {
  try {
    const key = `${exe}|${fs.statSync(exe).mtimeMs}`;
    if (!versions.has(key)) versions.set(key, id === 'lab'
      ? asarVersion(path.join(path.dirname(exe), 'resources', 'app.asar'))
      : /(?<![\d.])20[2-8]\d\.\d{1,2}\.\d{1,2}(\.\d+)?(?![\d.])/.exec(fs.readFileSync(exe, 'latin1'))?.[0] || '');
    return versions.get(key);
  } catch { return ''; }
}
// others: false for a test, which leaves the PC's own copies alone
function app(id, packages, others = true) {
  const version = packages.installed(id);
  if (version) return { exe: path.join(packages.dir(id), APPS[id].run), version, ours: true };
  const own = id === 'game' && process.env.ZT1_LAUNCHER_GAME;
  const tries = [own, ...(others ? [path.join(packages.dir(id), APPS[id].run), path.join(process.env.LOCALAPPDATA || '', 'Programs', APPS[id].folder, APPS[id].run)] : [])];
  const exe = tries.find((f) => f && fs.existsSync(f)) || '';
  return { exe, version: exe && versionOf(id, exe), ours: false };
}

// A copy an old installer made is the launcher's now, and its uninstaller went
// with the old folder: Windows' list of programs and the Start menu are told
// (installer/zt1-engine.iss and zt1-lab.iss: AppId, and the menu's names)
const OLD = { game: ['{3D042E10-EB97-4317-8B95-1039FCB8036A}', 'ZT1-Engine'], lab: ['{7C51A9E4-9F2B-4C6E-9E17-2B6A5D4F8C31}', 'ZT1 Lab'] };
async function forgetInstaller(id, dir, { root = 'HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall', menu = path.join(process.env.APPDATA || '', 'Microsoft', 'Windows', 'Start Menu', 'Programs') } = {}) {
  const [guid, name] = OLD[id], key = `${root}\\${guid}_is1`, at = await registry(key, 'InstallLocation');
  if (!at || path.resolve(at).toLowerCase() !== path.resolve(dir).toLowerCase()) return; // (another copy's)
  await new Promise((done) => { execFile('reg', ['delete', key, '/f'], { windowsHide: true, timeout: 4000 }, done); });
  fs.rmSync(path.join(menu, name, `Uninstall ${name}.lnk`), { force: true });
}

module.exports = { looksLikeGame, findZooTycoon, app, forgetInstaller, versionOf, readings };
