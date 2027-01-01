// The player's choices, kept where the game keeps them: zoo.ini [Extras]
// (src/Features.hpp), so Game Options shows the same switches.
'use strict';
const fs = require('fs');
const path = require('path');
const ini = require('./ini');

// Every addition and its usual setting (Features.hpp's list;
// test/settings.test.js fails when they differ)
const SWITCHES = require('./switches.json');

// The quiz: one question can turn on more than one switch
const QUESTIONS = [
  { id: 'menu', switches: ['optionswindow'] },
  { id: 'daynight', switches: ['daynight'] },
  { id: 'speed', switches: ['fastforward'] },
  { id: 'walkways', switches: ['elevatedpaths'] },
  { id: 'building', switches: ['fencemodes', 'pathmodes'] },
  { id: 'walking', switches: ['staffpaths', 'smoothroutes'] },
  { id: 'controls', switches: ['wheelzoom', 'hotkeys'] },
  { id: 'windows', switches: ['dragwindows', 'smartstack'] },
  { id: 'advice', switches: ['suitabilityadvice', 'showstatus', 'maptooltips'] },
  { id: 'art', switches: ['misnamedart', 'tankclip', 'tankgroundback'] },
  { id: 'unlocked', switches: ['allunlocked'] },
  { id: 'celebrations', switches: ['celebrations'] },
];

// Not part of how the game plays: "just like the original" leaves them (mods
// do nothing until the player adds one)
const LEFT_ALONE = ['mods', 'modmenu', 'modfilter', 'custommaps', 'updatechecks'];
const additions = () => Object.keys(SWITCHES).filter((n) => !LEFT_ALONE.includes(n));

// The game makes its first zoo.ini only when there's none: the same one is
// made here (src/Paths.cpp kDefaultZooIni), so choosing before the first run
// doesn't leave it without the rest
const STARTER = fs.readFileSync(path.join(__dirname, 'starter-zoo.ini'), 'utf8').replace(/\r?\n/g, '\r\n');

class Settings {
  constructor(dir) { this.dir = dir; this.file = path.join(dir, 'zoo.ini'); }
  exist() { return fs.existsSync(this.file); }
  // (byte for byte: a player's folder can have letters of any code page)
  read() { return this.exist() ? fs.readFileSync(this.file, 'latin1') : STARTER; }
  write(text) {
    fs.mkdirSync(this.dir, { recursive: true });
    const next = `${this.file}.new`;
    fs.writeFileSync(next, text, 'latin1');
    fs.renameSync(next, this.file);
  }
  isOn(name, text = this.read()) {
    const v = ini.get(text, 'Extras', name).toLowerCase();
    if (['1', 'on', 'true'].includes(v)) return true;
    if (['0', 'off', 'false'].includes(v)) return false;
    return SWITCHES[name];
  }
  isOriginal(text = this.read()) { return !additions().some((n) => this.isOn(n, text)); }
  answers(text = this.read()) {
    return Object.fromEntries(QUESTIONS.map((q) => [q.id, q.switches.every((n) => this.isOn(n, text))]));
  }
  save(changes, text = this.read()) {
    for (const [name, on] of Object.entries(changes)) text = ini.set(text, 'Extras', name, on ? '1' : '0');
    this.write(text);
  }
  saveOriginal() { this.save(Object.fromEntries(additions().map((n) => [n, false]))); }
  // One question's answer changed on its own
  switchTo(id, on) {
    const q = QUESTIONS.find((x) => x.id === id);
    if (q) this.save(Object.fromEntries(q.switches.map((n) => [n, !!on])));
  }
  // (the few not asked about stay as the player has them)
  saveAnswers(answers) {
    const changes = {};
    for (const q of QUESTIONS) for (const n of q.switches) changes[n] = !!answers[q.id];
    this.save(changes);
  }
}
module.exports = { Settings, SWITCHES, QUESTIONS, LEFT_ALONE, STARTER };
