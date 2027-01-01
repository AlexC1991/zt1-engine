// node test/mods.test.js - the mods list and its switches, in a folder of its own
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { Settings } = require('../lib/settings');
const { Mods } = require('../lib/mods');

const dir = fs.mkdtempSync(path.join(process.env.TEMP || os.tmpdir(), 'zt1-mods-'));
let ran = 0;
const check = (what, fn) => { fn(); ran++; console.log(`ok  ${what}`); };
const put = (at, name, json, more = {}) => {
  const d = path.join(dir, at, name);
  fs.mkdirSync(path.join(d, '.modrepo'), { recursive: true });
  if (json) fs.writeFileSync(path.join(d, 'mod.json'), typeof json === 'string' ? json : JSON.stringify(json));
  for (const [f, v] of Object.entries(more)) fs.writeFileSync(path.join(d, f), v);
};
try {
  const s = new Settings(path.join(dir, 'data')), m = new Mods(s.dir, s), game = path.join(dir, 'game');
  check('no mods yet', () => { assert.deepStrictEqual(m.list(game), []); assert.ok(!fs.existsSync(m.cfg)); });
  put('data/mods', 'yeti', { name: 'Yeti', id: 'yeti-1', author: 'A', dependencies: ['snow'], picture: '../../x.png', settings: [{ name: 'size', min: 1, max: 3, value: 2 }, { name: 'cold', type: 'toggle', value: true }, { name: 'fur', type: 'choice', choices: ['White', 'Grey'], value: 'Grey' }] });
  put('data/mods', 'snow', { name: 'Snow', id: 'snow' }, { '.modrepo/base.json': '{"version":"1.2"}', '.modrepo/picture.png': 'x' });
  put('data/mods', 'broken', '{ not json');
  put('data/mods', 'lost', { name: 'Lost', requires: [{ id: 'gone' }] });
  put('data/mods', '.work', { name: 'Hidden' });
  put('game/mods', 'zt1-toon', { name: 'Toon' });
  put('game/mods', 'Snow', { name: 'Not this one' });
  const names = () => m.list(game).map((x) => x.name), on = () => m.list(game).filter((x) => x.on).map((x) => x.name);
  const get = (f) => m.list(game).find((x) => x.folder === f);
  check("both folders, the player's own first, hidden ones left out", () => assert.deepStrictEqual(names(), ['broken', 'Lost', 'Snow', 'Toon', 'Yeti']));
  check('a picture outside its folder is not used, the online one is', () => { assert.strictEqual(get('yeti').picture, ''); assert.ok(get('snow').picture.endsWith('picture.png')); assert.deepStrictEqual(get('snow').parts, { base: '1.2' }); });
  check('one on brings what it needs', () => { assert.strictEqual(m.switchTo('yeti', true, game), ''); assert.deepStrictEqual(on(), ['Snow', 'Yeti']); });
  check("kept as the game's own mods.cfg", () => assert.strictEqual(fs.readFileSync(m.cfg, 'latin1'), 'loadMods=1\nenabled=snow\nenabled=yeti\n'));
  check('one another needs stays on', () => { assert.match(m.switchTo('snow', false, game), /^Yeti needs it/); assert.deepStrictEqual(on(), ['Snow', 'Yeti']); });
  check('one that needs a missing mod changes nothing', () => { assert.match(m.switchTo('lost', true, game), /gone/); assert.deepStrictEqual(on(), ['Snow', 'Yeti']); });
  check('its settings: usual values, limits, and kept', () => {
    assert.deepStrictEqual(get('yeti').settings.map((x) => x.value), [2, 1, 1]);
    m.set('yeti', 'size', 9, game); m.set('yeti', 'fur', 0, game); m.set('yeti', 'nothing', 1, game);
    assert.deepStrictEqual(get('yeti').settings.map((x) => x.value), [3, 1, 0]);
    assert.match(s.read(), /\[Mod:yeti\]\r\nsize=3\r\nfur=0/);
  });
  check("a folder and a mod in the PC's own letters", () => {
    const own = path.join(dir, 'Моды'), cp = (t) => Buffer.from([...t].map((c) => (c >= 'А' && c <= 'я' ? c.charCodeAt(0) - 0x410 + 0xc0 : c.charCodeAt(0))));
    fs.mkdirSync(path.join(own, 'Тигр'), { recursive: true }); fs.mkdirSync(path.join(own, 'plain'), { recursive: true });
    const r = new Mods(path.join(dir, 'russian'), s); fs.mkdirSync(r.dataDir);
    const as = Buffer.concat([Buffer.from('folder='), cp(own), Buffer.from('\nloadMods=1\nenabled='), cp('Тигр'), Buffer.from('\n')]); fs.writeFileSync(r.cfg, as);
    assert.strictEqual(r.folder(), own); assert.deepStrictEqual(r.list().map((x) => [x.name, x.on]), [['plain', false], ['Тигр', true]]);
    assert.strictEqual(r.switchTo('plain', true), ''); assert.strictEqual(r.switchTo('plain', false), ''); assert.ok(fs.readFileSync(r.cfg).equals(as));
    assert.strictEqual(r.switchTo('Тигр', false), ''); assert.ok(!r.list().some((x) => x.on)); assert.strictEqual(r.folder(), own);
  });
  check('all off, and the rest of mods.cfg stays', () => {
    assert.strictEqual(m.moveTo(path.join(dir, 'data', 'mods')), ''); m.allOff(); assert.deepStrictEqual(on(), []);
    assert.match(fs.readFileSync(m.cfg, 'latin1'), /^folder=.*mods\nloadMods=1\n$/);
  });
  check('mods switched off as a whole: none counts as on', () => { fs.writeFileSync(m.cfg, 'loadMods=0\nenabled=yeti\n'); assert.deepStrictEqual(on(), []); assert.strictEqual(m.switchTo('snow', true, game), ''); assert.deepStrictEqual(on(), ['Snow']); });
  console.log(`${ran} checks, all ok`);
} finally { fs.rmSync(dir, { recursive: true, force: true }); }
