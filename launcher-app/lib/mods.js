// The player's mods, as the game keeps them (src/Mods.cpp): folders in the
// mods folder, and mods.cfg saying which are on. Adding one and the online
// list go through the game itself (its own checks, and its own key).
'use strict';
const fs = require('fs');
const path = require('path');
const ini = require('./ini');
const { readings } = require('./game');

const isDir = (p) => { try { return fs.statSync(p).isDirectory(); } catch { return false; } };
const isFile = (p) => { try { return fs.statSync(p).isFile(); } catch { return false; } };
const text = (v) => (typeof v === 'string' ? v : '');
const strings = (v) => (Array.isArray(v) ? v.map((x) => text(x) || text(x?.id)).filter(Boolean) : []);
// (inside its own folder only)
const inside = (dir, name) => {
  if (!name || name.includes('..') || path.isAbsolute(name)) return '';
  const p = path.join(dir, name);
  return isFile(p) ? p : '';
};
const PICTURE = { '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg', '.bmp': 'image/bmp' };

// (Mods.cpp settingsOf: the same limits and the same kept values)
function settingsOf(list, kept) {
  const out = [];
  for (const v of Array.isArray(list) ? list : []) {
    const name = text(v?.name);
    if (!name) continue;
    const t = { name, label: text(v.label) || name, about: text(v.about), type: ['toggle', 'choice'].includes(v.type) ? v.type : 'slider', min: 0, max: 1, choices: [] };
    let standard;
    if (t.type === 'toggle') standard = v.value ? 1 : 0;
    else if (t.type === 'choice') {
      t.choices = (Array.isArray(v.choices) ? v.choices : []).map(String);
      if (!t.choices.length) continue;
      t.max = t.choices.length - 1;
      const at = t.choices.indexOf(v.value);
      standard = at >= 0 ? at : Number(v.value) || 0;
    } else {
      t.min = Number(v.min ?? 0) || 0;
      t.max = Number(v.max ?? 1) || 0;
      standard = Number(v.value ?? t.min) || 0;
    }
    const clamp = (n) => Math.min(Math.max(n, Math.min(t.min, t.max)), Math.max(t.min, t.max));
    const k = kept(name);
    t.value = clamp(k === '' ? standard : parseFloat(k) || 0);
    if (t.type !== 'slider') t.value = Math.round(t.value);
    out.push(t);
  }
  return out;
}

class Mods {
  // settings: lib/settings.js's, for a mod's own settings (zoo.ini [Mod:<folder>])
  constructor(dataDir, settings) { this.dataDir = dataDir; this.cfg = path.join(dataDir, 'mods.cfg'); this.settings = settings; }

  // mods.cfg: folder=, loadMods=, and an enabled= line for each one on
  // (byte for byte, as zoo.ini)
  read() {
    const c = { folder: '', on: new Set(), load: null };
    let lines = [];
    try { lines = fs.readFileSync(this.cfg, 'latin1').split(/\r?\n/); } catch { /* none yet */ }
    for (const line of lines) {
      const eq = line.indexOf('=');
      if (eq < 0) continue;
      const k = line.slice(0, eq), v = line.slice(eq + 1);
      if (k === 'folder') c.folder = v;
      else if (k === 'loadMods') c.load = v !== '0';
      else if (k === 'enabled' && v) c.on.add(v);
    }
    // (names in the PC's own letters, as the game wrote them: what's there by
    // one of the readings is what's meant, and it's written back as it was)
    c.raw = new Map();
    const meant = (v, there) => {
      if (!/[^\x00-\x7f]/.test(v)) return v;
      for (const t of readings(Buffer.from(v, 'latin1'))) if (there(t)) { c.raw.set(t, v); return t; }
      return v;
    };
    c.folder = meant(c.folder, isDir);
    const own = c.folder || path.join(this.dataDir, 'mods');
    c.on = new Set([...c.on].map((v) => meant(v, (t) => isDir(path.join(own, t)))));
    if (c.load === null) c.load = this.settings.isOn('mods');
    if (!c.load) c.on.clear();
    return c;
  }
  write(c) {
    fs.mkdirSync(this.dataDir, { recursive: true });
    const next = `${this.cfg}.new`, raw = (v) => c.raw?.get(v) ?? v;
    fs.writeFileSync(next, `${c.folder ? `folder=${raw(c.folder)}\n` : ''}loadMods=${c.load ? 1 : 0}\n${[...c.on].map(raw).sort().map((e) => `enabled=${e}\n`).join('')}`, 'latin1');
    fs.renameSync(next, this.cfg);
  }
  folder() { return this.read().folder || path.join(this.dataDir, 'mods'); }

  // gameDir: the mods that come with the game are beside it
  list(gameDir = '') {
    const c = this.read(), seen = new Set(), out = [], own = c.folder || path.join(this.dataDir, 'mods');
    for (const root of [own, gameDir && path.join(gameDir, 'mods')]) {
      if (!root || !isDir(root) || (root !== own && path.resolve(root).toLowerCase() === path.resolve(own).toLowerCase())) continue;
      for (const name of fs.readdirSync(root)) {
        const dir = path.join(root, name), key = name.toLowerCase();
        if (name.startsWith('.') || seen.has(key) || !isDir(dir)) continue;
        seen.add(key);
        let j = {};
        try { j = Object(JSON.parse(fs.readFileSync(path.join(dir, 'mod.json'), 'utf8').replace(/^\ufeff/, ''))); } catch { /* the folder's name will do */ }
        const parts = {};
        try {
          for (const f of fs.readdirSync(path.join(dir, '.modrepo'))) if (f.endsWith('.json'))
            parts[f.slice(0, -5)] = text(JSON.parse(fs.readFileSync(path.join(dir, '.modrepo', f), 'utf8')).version) || '?';
        } catch { /* not from the online list */ }
        out.push({
          folder: name, path: dir, id: text(j.id) || name, name: text(j.name) || name, author: text(j.author), version: text(j.version), about: text(j.about),
          needs: [...strings(j.dependencies), ...strings(j.requires)], changes: strings(j.replaces).length, bundled: root !== own, parts,
          picture: inside(dir, text(j.picture)) || inside(dir, path.join('.modrepo', 'picture.png')),
          art: { preview: text(j.preview), palette: text(j.palette) },
          settings: settingsOf(j.settings, (n) => ini.get(this.settings.read(), `Mod:${name}`, n)), on: c.on.has(name),
        });
      }
    }
    return out.sort((a, b) => a.name.localeCompare(b.name));
  }
  // The mod's own picture, small enough to show
  picture(mod) {
    const type = PICTURE[path.extname(mod.picture || '').toLowerCase()];
    if (!type || fs.statSync(mod.picture).size > 4 << 20) return '';
    return `data:${type};base64,${fs.readFileSync(mod.picture).toString('base64')}`;
  }

  // On brings what it needs with it; off is refused while another needs it.
  // What went wrong, or ''
  switchTo(folder, on, gameDir = '') {
    const all = this.list(gameDir), c = this.read(), mod = all.find((m) => m.folder === folder);
    if (!mod) return 'That mod is no longer in the mods folder.';
    if (!on) {
      const by = all.find((m) => m.on && m !== mod && m.needs.some((n) => n === mod.folder || n === mod.id));
      if (by) return `${by.name} needs it. Switch that one off first.`;
      c.on.delete(folder);
    } else {
      const todo = [mod], done = new Set();
      while (todo.length) {
        const m = todo.pop();
        if (done.has(m)) continue;
        done.add(m);
        if (/[^\x00-\xff]/.test(m.folder) && !c.raw.has(m.folder)) return `The game can't read the folder name "${m.folder}". Rename it with plain letters.`;
        c.on.add(m.folder);
        for (const n of m.needs) {
          const need = all.find((x) => x.folder === n || x.id === n);
          if (!need) return `It needs another mod that isn't here: ${n}.`;
          todo.push(need);
        }
      }
      c.load = true;
    }
    this.write(c);
    return '';
  }
  allOff() { const c = this.read(); c.on.clear(); this.write(c); }
  // (its mods stay where they are; the ones on by name stay on)
  moveTo(folder) {
    if (/[^\x00-\xff]/.test(folder) && folder !== this.folder()) return "The game can't read that folder's name. Pick one with plain letters.";
    this.write({ ...this.read(), folder });
    return '';
  }
  set(folder, name, value, gameDir = '') {
    const t = this.list(gameDir).find((m) => m.folder === folder)?.settings.find((x) => x.name === name);
    if (!t || !Number.isFinite(value)) return;
    const n = Math.min(Math.max(value, Math.min(t.min, t.max)), Math.max(t.min, t.max));
    this.settings.write(ini.set(this.settings.read(), `Mod:${folder}`, name, String(Number(n.toPrecision(6)))));
  }
}
module.exports = { Mods };
