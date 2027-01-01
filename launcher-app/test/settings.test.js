// node test/settings.test.js - the settings the quiz writes, in a folder of its own
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const ini = require('../lib/ini');
const { Settings, SWITCHES, QUESTIONS, LEFT_ALONE, STARTER } = require('../lib/settings');
const { fromSource } = require('../lib/make-data');

const dir = fs.mkdtempSync(path.join(process.env.TEMP || os.tmpdir(), 'zt1-launcher-'));
let ran = 0;
const check = (what, fn) => { fn(); ran++; console.log(`ok  ${what}`); };
try {
  const s = new Settings(dir);
  check("the switches and starter settings are the game's own", () => {
    const now = fromSource();
    assert.ok(Object.keys(now.switches).length > 20 && !Object.values(now.switches).includes(undefined));
    assert.deepStrictEqual(SWITCHES, now.switches);
    assert.strictEqual(STARTER, now.starter.replace(/\n/g, '\r\n'));
    assert.match(STARTER, /^\[resource\]\r\npath=.*\r\n[^]*msaa=0\r\n$/);
  });
  check("every question's switch is one of the game's", () => {
    for (const q of QUESTIONS) for (const n of q.switches) assert.ok(n in SWITCHES && !LEFT_ALONE.includes(n), n);
  });
  check('looking changes nothing', () => { s.answers(); s.isOriginal(); assert.ok(!s.exist()); });
  check('the original: every addition off, mods and updates left alone', () => {
    s.saveOriginal();
    for (const n of Object.keys(SWITCHES)) assert.strictEqual(s.isOn(n), LEFT_ALONE.includes(n) ? SWITCHES[n] : false, n);
    assert.ok(s.isOriginal() && s.read().startsWith(STARTER));
  });
  const answers = Object.fromEntries(QUESTIONS.map((q, i) => [q.id, i % 2 === 0]));
  check('each answer reads back as given', () => { s.saveAnswers(answers); assert.deepStrictEqual(s.answers(), answers); });
  // (all on turns on every addition that's usually on, so nothing is left off unasked)
  check('every addition that is usually on has a question', () => {
    const asked = QUESTIONS.flatMap((q) => q.switches);
    for (const [n, on] of Object.entries(SWITCHES)) assert.ok(!on || LEFT_ALONE.includes(n) || asked.includes(n), n);
    assert.strictEqual(new Set(asked).size, asked.length);
  });
  check('the ones not asked about stay as the player has them', () => {
    s.save({ infocloseslists: true }); s.saveAnswers(answers); assert.ok(s.isOn('infocloseslists'));
  });
  check('one switched on alone leaves the rest', () => {
    s.saveOriginal(); s.switchTo('walking', true); s.switchTo('nothing', true);
    assert.deepStrictEqual(Object.keys(SWITCHES).filter((n) => !LEFT_ALONE.includes(n) && s.isOn(n)), ['staffpaths', 'smoothroutes']);
  });
  check('other settings and odd letters are kept', () => {
    s.write(ini.set(s.read(), 'user', 'lastfile', 'C:\\Zoo\xe9\\mine.zoo')); s.saveOriginal();
    assert.strictEqual(ini.get(s.read(), 'USER', 'LastFile'), 'C:\\Zoo\xe9\\mine.zoo');
  });
  console.log(`${ran} checks, all ok`);
} finally { fs.rmSync(dir, { recursive: true, force: true }); }
