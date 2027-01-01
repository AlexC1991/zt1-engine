// main.js --shots <folder>: each screen as a picture, with made-up downloads
// and mods where a real one can't be caught; and with --try, the launcher
// clicked through as a player would (walk.txt)
'use strict';
const fs = require('fs');
const path = require('path');
const MB = 1e6;
const app = (here, version, more) => ({ here, version, ours: here, open: false, ...more });
const offer = (version, size, waiting = '', part = 0) => ({ version, size, space: size * 3, waiting, part });
const job = (id, step, done, total, rate = 6 * MB) => ({ id, step, done: done * MB, total: total * MB, rate });
const both = { game: app(true, '2026.12.27'), lab: app(true, '2026.12.27') };
const calm = { looking: false, trouble: '', looked: 1, job: null, errors: {}, done: null };
const now = (apps, updates) => ({ now: { stars: 24, zooTycoon: 'C:\\Program Files (x86)\\Microsoft Games\\Zoo Tycoon', hasSettings: true, apps: { ...both, ...apps }, updates: { ...calm, offers: { game: offer('2026.12.27', 7 * MB), lab: offer('2026.12.27', 595 * MB), launcher: null }, ...updates } } });
const out = { game: offer('2027.1.10', 7 * MB, '2027.1.10'), lab: offer('2027.1.10', 595 * MB, '2027.1.10'), launcher: null };
const mod = (id, name, author, mb, about) => ({ id, name, author, version: '1.0', about, parts: [{ id: 'all', name: '', size: mb * MB }] });
const ONLINE = { mods: [mod('a', 'A mod from the list', 'Somebody', 14, 'What its maker says about it goes here.'), { ...mod('b', 'Another mod', 'Somebody else', 230, 'And this one.'), parts: [{ id: 'one', name: 'Zoo Tycoon', size: 230e6 }, { id: 'two', name: 'Dinosaur Digs', size: 120e6 }] }] };
const SCREENS = [
  ['home', now()], ['lab', now()], ['first', now()], ['ask:0', now()], ['done', now()],
  ['home', now({ game: app(false, '') }), 'install'], ['home', now({}, { offers: out }), 'update'], ['home', now({}, { offers: out, job: job('game', 'downloading', 3, 7, MB) }), 'down'],
  ['lab', now({ lab: app(false, '') }), 'labinstall'], ['lab', now({ lab: app(false, '') }, { job: job('lab', 'downloading', 212, 595) }), 'labdown'], ['lab', now({}, { offers: { ...out, lab: offer('2027.1.10', 595 * MB, '2027.1.10', 212 * MB) } }), 'labpaused'],
  ['lab', now({}, { offers: out, job: job('lab', 'checking', 595, 595) }), 'labcheck'], ['lab', now({}, { offers: out, job: job('lab', 'installing', 595, 595) }), 'labputting'], ['lab', now({}, { offers: out, errors: { lab: 'Close the ZT1 Lab first, then try again.' } }), 'labfailed'],
  ['home', now({}, { offers: out, errors: { game: "Windows won't let the launcher write to that folder. Pick another in Settings." } }), 'longfailed'], ['mods', now({}, { offers: out, errors: { game: "Couldn't reach the download. Check your internet and try again." } }), 'modsfailed'], ['home', now({}, { done: { id: 'game', version: '2026.12.27', updated: false, again: true } }), 'repaired'],
  ['home', now({}, { job: job('lab', 'downloading', 212, 595) }), 'other'], ['home', now({}, { done: { id: 'game', version: '2027.1.10', updated: true } }), 'updated'], ['home', now({}, { trouble: 'offline', offers: { game: null, lab: null, launcher: null } }), 'offline'],
  ['home', now({ game: app(false, '') }, { job: job('game', 'downloading', 3, 7, MB) }), 'gamedown'], ['home', now({ game: app(false, '') }, { job: job('game', 'installing', 7, 7) }), 'gameputting'], ['lab', now({}, { done: { id: 'lab', version: '2027.1.10', updated: false } }), 'labdone'],
  ['lab', now({ lab: app(false, '') }, { offers: { game: null, lab: null, launcher: null }, trouble: 'offline' }), 'laboffline'], ['mods', now({}, { job: job('lab', 'downloading', 212, 595) }), 'modsdown'],
  ['lab', now({ lab: app(false, '') }, { offers: { game: null, lab: offer('2026.12.27', 595 * MB, '', 212 * MB), launcher: null } }), 'labhalf'], ['lab', now({ lab: app(false, '') }, { job: job('lab', 'checking', 595, 595) }), 'labnewcheck'],
  ['home', now({ game: app(false, '') }, { errors: { game: 'The download was damaged.' } }), 'gamefailed'], ['home', { now: { ...now({ game: app(false, '') }).now, zooTycoon: '' } }, 'lost'], ['lab', now({ lab: app(false, '') }, { job: job('game', 'downloading', 3, 7, MB) }), 'labwaits'],
  ['mods', now({ game: app(false, '') }), 'modsnogame'], ['home', now({}, { offers: { ...out, game: null, lab: null, launcher: offer('0.2.0', 98 * MB, '0.2.0') } }), 'launcherout'], ['home', now({ game: app(false, '') }, { job: job('launcher', 'downloading', 40, 98), offers: { ...out, launcher: offer('0.2.0', 98 * MB, '0.2.0') } }), 'launcherdown'],
  ['news', now()], ['news:2026.11.15', now()], ['news:lab', now()], ['mods', now()], ['mods', { ...now(), online: ONLINE, chosen: 'b' }, 'modsparts'], ['mods', { ...now(), online: { error: 'The online list comes with the next version of Zoo Tycoon.' } }, 'modsoffline'], ['mods', { ...now(), search: 'quag' }, 'modssearch'], ['mods:yours', now()], ['mods:remove', { ...now(), chosen: 'glacier bay' }], ['mods', { now: { ...now().now, getting: { mod: 'lighthouse', part: 'all', name: 'Lighthouse', done: 6e5, total: 1e6 } }, chosen: 'lighthouse' }, 'modsgetting'], ['settings', now({}, { offers: out })],
];

module.exports = async ({ win, dir, QUESTIONS, settings, packages, updates, mods, config, feed, tryDir, outside }) => {
  fs.mkdirSync(dir, { recursive: true });
  const wait = (ms) => new Promise((r) => setTimeout(r, ms)), js = (code) => win.webContents.executeJavaScript(code);
  const until = async (what, code, ms = 20000) => { for (const end = Date.now() + ms; Date.now() < end; await wait(60)) if (await js(code)) return; throw new Error(`never: ${what}`); };
  const picture = async (name) => {
    await wait(250);
    await js(`Promise.all([...document.images].map((i) => i.decode().catch(() => {}))).then(() => {
      for (const a of document.getAnimations()) if (a.effect.getTiming().iterations !== Infinity) a.finish();
      return new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(() => r(1))));
    })`);
    await wait(80);
    fs.writeFileSync(path.join(dir, `${name}.png`), (await win.webContents.capturePage()).toPNG());
  };
  win.webContents.on('console-message', (e) => fs.appendFileSync(path.join(dir, 'console.txt'), `${e.message}\n`));
  win.showInactive();
  await wait(1000);
  if (feed) { await updates.look(); await wait(200); }
  const words = [];
  for (const [name, more, as] of SCREENS) {
    await js(`launcherShow(${JSON.stringify(name)}, ${JSON.stringify(more)})`);
    if (name.startsWith('news')) await until('the notes', "document.querySelector('.notes')");
    await picture(as || name.replace(':', ''));
    // (what's cut off or spills out of its place)
    const spill = await js("[...document.querySelectorAll('#page *, #foot *')].filter((e) => e.children.length === 0 && e.textContent && (e.scrollWidth > e.clientWidth + 1 && getComputedStyle(e).overflow !== 'visible' || e.getBoundingClientRect().right > 1080 || (e.getBoundingClientRect().bottom > 672 && !e.closest('.scroll, .modlist')))).map((e) => e.textContent.slice(0, 60))");
    if (spill.length) words.push(`${as || name}: cut off: ${spill.join(' | ')}`);
  }
  if (!tryDir) return;
  const list = [...words], check = (what, ok) => list.push(`${ok ? 'ok     ' : 'FAILED '} ${what}`);
  const click = async (text) => { if (!await js(`(() => { const b = [...document.querySelectorAll('button')].find((b) => !b.disabled && b.textContent.startsWith(${JSON.stringify(text)})); b?.click(); return !!b; })()`)) throw new Error(`no "${text}" button`); await wait(150); };
  const says = (text) => `(document.querySelector('#foot').textContent + (document.querySelector('.work, .get')?.textContent || '')).includes(${JSON.stringify(text)})`;
  try {
    await js("launcherShow('home')");
    if (feed && packages.installed('game')) {
      const was = packages.installed('game');
      check('an update is offered, and the old one can still be played', await js(says('is out')) && await js(says('Play anyway')));
      await click('Update Zoo Tycoon'); await until('updated', says('Updated to'), 40000);
      check(`updated from ${was} to ${packages.installed('game')}`, was !== packages.installed('game'));
      await click("What's new"); await until('the notes', "document.querySelectorAll('.notes li').length > 5"); await picture('walk-news');
    } else if (feed) {
      check('not installed: a grey page, none of the options', await js("!!document.querySelector('.away') && !document.querySelector('.badge')"));
      await click('Download Zoo Tycoon');
      await until('a download with Pause', says('Pause'));
      await picture('walk-downloading');
      await click('Pause'); await until('paused', says('Resume'));
      check('paused, with what came so far kept', packages.part('game') > 0);
      await click('Resume'); await until('installed', "screen === 'first' || !!document.querySelector('.home .badge')", 40000);
      check('installed: a new player is asked how to play', settings.exist() || await js("screen === 'first'"));
      await js("show('home')");
      check('installed: the game is there, and Play', !!packages.installed('game') && await js("document.querySelector('#foot .main').textContent === 'Play Zoo Tycoon'"));
      await picture('walk-installed');
    }
    await js("show('home')");
    await click('Change how you play'); await click('With new additions');
    for (let i = 0; i < QUESTIONS.length; i++) await click(i % 2 ? 'Leave it off' : 'Turn it on');
    await js("document.querySelectorAll('.switch')[1].click()");
    await click('Save choices');
    check('each answer is saved, and the one changed at the end', Object.values(settings.answers()).every((on, i) => on === (i === 1 || i % 2 === 0)));
    await js("document.querySelectorAll('.home .badge')[1].click()"); await wait(200);
    check('a badge on the home screen switches its addition', !settings.answers()[QUESTIONS[1].id]);
    settings.switchTo(QUESTIONS[1].id, true); outside.tell(); await wait(300);
    check('one turned on in the game itself shows here', await js("document.querySelectorAll('.home .badge')[1].getAttribute('aria-checked') === 'true'"));
    await js("document.querySelectorAll('.home .badge')[1].click()"); await wait(200); check('and the next click turns it off', !settings.answers()[QUESTIONS[1].id]);
    await click('Change how you play'); await click('Just like the original');
    check('just like the original turns every addition off', settings.isOriginal() && await js("document.querySelector('.home h2').textContent === 'Just like the original'"));
    await click('Mods'); await until('the mods', "document.querySelectorAll('.tile').length > 0");
    const all = mods.list(packages.installed('game') ? packages.dir('game') : ''), tiles = await js("document.querySelectorAll('.tile').length"), mine = await js("document.querySelectorAll('.tile.here').length");
    check(`a square for every mod: ${mine} installed, ${tiles - mine} not`, mine === all.length && (!feed || tiles > mine));
    await until('pictures', "document.querySelectorAll('.tile.here img').length >= 5");
    await click('Not installed'); check('only the ones not installed', await js("document.querySelectorAll('.tile.here').length === 0 && document.querySelectorAll('.tile').length > 0") || !feed);
    if (tiles > mine) {
      const name = await js("document.querySelector('.tile[aria-pressed=true] b').textContent");
      await click('Download'); await until('a mod downloading', "document.querySelector('.tile .fill')");
      await js("window.sameTile = document.querySelector('.tile'); document.querySelector('.details .scroll').scrollTop = 20; window.sawTop = document.querySelector('.details .scroll').scrollTop"); await wait(700); await picture('walk-modgetting');
      check('a download redraws nothing but its bars', await js("window.sameTile.isConnected && document.querySelector('.details .scroll').scrollTop === window.sawTop"));
      check('both bars move together', await js("(() => { const w = (q) => parseFloat(document.querySelector(q).style.width); return w('#foot .progress i') > 0 && Math.abs(w('#foot .progress i') - w('.details .progress i')) < 6; })()"));
      await until('the mod', `mods.list.some((m) => m.name === ${JSON.stringify(name)})`); check(`downloaded, and switched off to begin with: ${name}`, mods.list().some((m) => m.name === name && !m.on));
    }
    await click('Your mods');
    const one = mods.list(packages.installed('game') ? packages.dir('game') : '').find((m) => !m.needs.length && !m.on);
    if (one) {
      const flip = () => js(`[...document.querySelectorAll('.mod .switch')].find((b) => b.getAttribute('aria-label') === ${JSON.stringify(`${one.name} in your zoo`)}).click()`);
      await flip(); await wait(300); check(`a mod switched on: ${one.name}`, mods.read().on.has(one.folder));
      await click('On'); check('and listed under On', await js("document.querySelectorAll('.mod').length === 1")); await js("document.querySelector('.pill').click()"); await wait(150);
      await js("const u = document.querySelector('.use .switch'); u.focus(); u.click()"); await wait(300); check('the switch beside it keeps its focus', await js("!!document.activeElement.closest('.use')"));
      await js("document.querySelector('.use .switch').click()"); await wait(300);
      await flip(); await wait(300); check('and off again', !mods.read().on.has(one.folder));
    }
    check('only a later version is an update', await js("newer('1.1', '1.0') && newer('1.10', '1.9') && !newer('1.0', '1.1') && !newer('1.0', '1.0') && !newer('1', '1.0')"));
    check('a copy added by hand is not updated into a second one', await js(`(() => { const [m, o] = [mods, online]; mods = { list: [{ ...m.list[0], folder: 'By hand 1.0', id: 'x', version: '1.0', parts: {} }] }; online = { mods: [{ id: 'x', folder: 'x', name: 'X', version: '1.1', parts: [{ id: 'all', size: 1 }] }] }; const e = everyMod(); mods = m; online = o; return e.length === 1 && !e[0].update && e[0].later; })()`));
    await js("const s = document.querySelector('.search'); s.value = 'lion'; s.dispatchEvent(new Event('input')); s.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }))"); check('Escape in a search stays on the page', await js("screen === 'mods'")); await js("search = ''");
    await click('Settings'); await click('Check'); await wait(400);
    await click('Minimize'); await wait(200);
    check('a setting is kept', JSON.parse(fs.readFileSync(path.join(tryDir, 'launcher', 'launcher.json'), 'utf8')).stay === true);
    check('and the keyboard stays on it', await js("document.activeElement.dataset.key === 'staytrue'"));
    await click('Close'); await wait(200);
    await click('Remove'); await wait(200); check('Remove asks first, with Keep ready', await js("document.activeElement.textContent === 'Keep'")); await click('Keep'); await wait(200);
    await picture('walk-settings');
    await js("[...document.querySelectorAll('.small')].find((b) => b.textContent === 'Remove').click()"); await wait(200); await js("show('home'); show('settings')"); check('a Remove left unanswered is forgotten', await js("![...document.querySelectorAll('.set b')].some((b) => b.textContent.startsWith('Remove '))"));
    if (feed && packages.installed('game')) {
      // (put in again, a bit at a time)
      packages.slow = 1e6; await js("[...document.querySelectorAll('[data-key=repairgame]')][0].click()"); await until('a repair', says('Pause')); await wait(300); await click('Pause'); await until('the repair paused', says('Resume'));
      check('a repair can be paused, and carried on', await js(says('Paused'))); await picture('walk-repair'); packages.slow = 0;
      const real = packages.open; packages.open = async () => { throw new Error('no internet'); };
      await click('Resume'); await until('the reason', says('Check your internet')); check('with no internet the button says so', true); await picture('walk-offline');
      packages.open = real; await click('Try again'); await until('repaired', says('is ready'), 40000); check('and it goes in when the internet is back', !await js(says('Updated to')));
    }
    await js("document.querySelector('.tab:nth-child(3)').click()"); await wait(500); await picture('walk-mods');
    // ---- minimized: beside the clock, or on the taskbar
    let hid = 0; win.on('hide', () => hid++); // (isVisible is false for any minimized window)
    config.set('tray', true); win.minimize(); await wait(600);
    check('minimized, it goes beside the clock', hid === 1 && !!outside.tray());
    check('with a menu to play from', outside.trayMenu().items.map((i) => i.label).filter(Boolean).join() === 'Show the launcher,Play Zoo Tycoon,Open ZT1 Lab,Close the launcher' && outside.trayMenu().items[2].enabled === !!packages.installed('game'));
    outside.bring(); await wait(500); check('and comes back', win.isVisible() && !win.isMinimized());
    config.set('tray', false); win.minimize(); await wait(500); check('or it goes to the taskbar', hid === 1 && win.isMinimized());
    outside.bring(); await wait(400); check('and comes back from there', !win.isMinimized());
    // ---- Play, with a stand-in for the game (ZT1_TEST_STUB: writes what it's told, waits 6 seconds)
    const stub = process.env.ZT1_TEST_STUB, exe = stub && packages.installed('game') && path.join(packages.dir('game'), require('../lib/packages').APPS.game.run);
    if (exe) {
      const real = fs.readFileSync(exe); fs.copyFileSync(stub, exe);
      config.set('stay', true); config.set('tray', true);
      await js("show('home'); launcher.open('game')"); await wait(1200);
      check('Play opens the game, and the launcher waits beside the clock', !win.isVisible() && await js('now.apps.game.open'));
      check('a second Play is refused', !!(await js("launcher.open('game')")).error && !outside.trayMenu().items[2].enabled);
      const told = fs.readFileSync(path.join(path.dirname(exe), 'told.txt'), 'utf8');
      check('the game is told where things are', /^ZT1_LAUNCHER=1$/m.test(told) && /^ZT1_GAME_DIR=.+/m.test(told) && /^ZT1_CONFIG_PATH=.+/m.test(told));
      await until('the game closed', '!now.apps.game.open'); check('closed again, Play is ready', true); outside.bring(); await wait(300);
      const asked = outside.ask('--mod-repo', ['list']); await wait(900); outside.lookOpen(); await wait(300);
      check("the launcher's own question to the game isn't a game being played", await js('!now.apps.game.open')); await asked;
      const alone = require('child_process').spawn(exe, { cwd: dir, stdio: 'ignore' }); await wait(700); outside.lookOpen(); await wait(300);
      check('a game opened some other way is seen', await js("now.apps.game.open && document.querySelector('#foot .main').disabled")); check('and is not removed under the player', !!(await js("launcher.remove('game')")).error && !!packages.installed('game'));
      await new Promise((ok) => (alone.exitCode === null ? alone.once('exit', ok) : ok())); await wait(200); outside.lookOpen(); await wait(300); check('and when it has closed', await js('!now.apps.game.open'));
      config.set('stay', false);
      const { app } = require('electron'), out = path.join(dir, 'walk.txt'), end = () => { fs.writeFileSync(out, [...list, 'ok      Play closes the launcher when that is the choice'].join('\n') + '\n'); fs.writeFileSync(exe, real); };
      await wait(300); app.once('will-quit', () => { try { end(); } catch { /* the stand-in is still open: the next walk puts it right */ } });
      await js("launcher.open('game')"); await wait(5000);
      check('Play closes the launcher when that is the choice', false);
    }
  } catch (e) { check(e.message, false); await picture('walk-failed'); }
  fs.writeFileSync(path.join(dir, 'walk.txt'), list.join('\n') + '\n');
};
