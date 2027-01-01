// The launcher's own settings, in the data folder's launcher part: an update
// never resets them.
'use strict';
const fs = require('fs');
const path = require('path');
// check: look for updates when it opens; auto: put them in without asking;
// stay: the launcher minimizes after Play, rather than closing; tray: minimized,
// it's an icon beside the clock; toldTray: that's been explained once;
// library: where programs go; zooTycoon: where the player said the 2001 game is
const USUAL = { check: true, auto: false, stay: false, tray: true, toldTray: false, library: '', zooTycoon: '' };

class Config {
  constructor(dataDir) {
    this.file = path.join(dataDir, 'launcher', 'launcher.json');
    let kept = {};
    try { kept = Object(JSON.parse(fs.readFileSync(this.file, 'utf8'))); } catch { /* the first time */ }
    this.all = Object.fromEntries(Object.entries(USUAL).map(([k, v]) => [k, typeof kept[k] === typeof v ? kept[k] : v]));
  }
  set(name, value) {
    if (!(name in USUAL) || typeof value !== typeof USUAL[name]) return;
    this.all[name] = value;
    fs.mkdirSync(path.dirname(this.file), { recursive: true });
    fs.writeFileSync(`${this.file}.new`, JSON.stringify(this.all, null, 2));
    fs.renameSync(`${this.file}.new`, this.file);
  }
}
module.exports = { Config };
