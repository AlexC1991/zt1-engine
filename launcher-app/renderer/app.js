'use strict';
// The launcher's screens. Everything it does goes through preload.js.
const $ = (id) => document.getElementById(id);
// el('button.play', { onclick }, 'Play', child…)
function el(what, props, ...children) {
  const [tag, ...classes] = what.split('.');
  const e = Object.assign(document.createElement(tag), props);
  if (classes.length) e.className = classes.join(' ');
  e.append(...children.filter((c) => c != null));
  return e;
}
const attr = (e, more) => { for (const [k, v] of Object.entries(more)) e.setAttribute(k, v); return e; };

const QUIZ = {
  menu: { title: 'New game menu', short: 'Game menu', on: 'Every setting in one window: graphics, sound, controls and more. The main menu opens it too.', off: 'The small options panel from 2001. The new graphics settings are not in it.', pictures: ['menu'], says: 'The new Game Options' },
  daynight: { title: 'Day and night', short: 'Day and night', on: 'Sunrise, sunset, and lamps that light up at dusk. It only changes how your zoo looks.', off: 'Always daytime, as in 2001.', pictures: ['zoo_sunset', 'zoo_night'], says: 'Sunset, then night' },
  speed: { title: 'Faster time', short: 'Faster time', on: 'A button for normal, double and five times speed, with a clock.', off: 'Normal speed only, as in 2001.', pictures: ['speed'], says: 'The speed button, beside the date' },
  walkways: { title: 'Raised walkways', short: 'Walkways', on: 'Build paths and stairs above the ground.', off: 'Paths on the ground only, as in 2001.', pictures: ['walkways'], says: 'A raised walkway with stairs' },
  building: { title: 'Easier building', short: 'Building', on: 'Drag fences and paths as a line, a bend or a box. Tab changes which.', off: 'Fences and paths follow the mouse, tile by tile, as in 2001.', pictures: ['building'], says: 'Dragging a box of fence' },
  walking: { title: 'Tidier walking', short: 'Tidier walking', on: 'Staff keep to the paths, and everyone walks in straighter lines.', off: 'Staff roam open ground and people walk tile by tile, as in 2001.', pictures: ['walking'] },
  controls: { title: 'Mouse wheel and shortcuts', short: 'Mouse and keys', on: 'Zoom with the wheel, undo with Ctrl+Z, turn things with Q and E.', off: 'The buttons on the screen only, as in 2001.', pictures: ['zoom_in', 'zoom_out'], says: 'Zoomed in and out' },
  windows: { title: 'Movable windows', short: 'Windows', on: 'Drag any window where you like. New ones open beside the others.', off: 'Windows open where the original puts them, even over each other.', pictures: ['windows'] },
  advice: { title: 'Clearer advice', short: 'Advice', on: "Zookeepers name what an exhibit lacks, shows say why they can't start, and tools give hints on the map.", off: 'The advice from 2001, which can call an exhibit fine while its animal is unhappy.', pictures: ['advice'], says: 'A zookeeper on what a zebra needs' },
  art: { title: 'Repaired art', short: 'Repaired art', on: "Missing animal moves are back, big fish stay inside the glass, and removing a tank leaves no hole.", off: "The original's own slips, just as they were.", pictures: ['art'] },
  unlocked: { title: 'Everything unlocked', short: 'All unlocked', on: 'Freeform zoos have every animal and building from day one.', off: 'New ones arrive month by month, as in 2001.', pictures: ['unlocked'] },
  celebrations: { title: 'Celebrations', short: 'Celebrations', on: 'Halloween, Christmas and other days dress up your zoo for a while.', off: 'Only the few special days from 2001.' },
};

const LAB = [
  { id: 'make', name: 'Make', picture: 'lab_make', says: 'Make a new animal, building or map' },
  { id: 'test', name: 'Test', picture: 'lab_test_zoo', says: 'Try it in a live zoo and watch what it needs' },
  { id: 'compare', name: 'Compare', picture: 'lab_compare', says: 'Play this game and the original side by side' },
];
// (drawn for the launcher: lines unless filled)
const ICONS = {
  daynight: '<path class="f" d="M12 5.500a6.500 6.500 0 000 13z"/><circle cx="12" cy="12" r="6.500"/><path d="M4.200 4.200l1.600 1.600M2 12h1.800M4.200 19.800l1.600-1.600"/><path class="f" d="M20.300 5.200l.5 1.300 1.300.5-1.300.5-.5 1.300-.5-1.300-1.300-.5 1.300-.5zM20.800 15l.4 1 1 .4-1 .4-.4 1-.4-1-1-.4 1-.4z"/>',
  menu: '<path d="M3.500 4.500h17v15h-17zM9 4.500v15"/><path class="f" d="M5 7.500h2.500v1.500H5zM5 11h2.500v1.500H5zM5 14.500h2.500V16H5z"/><path d="M12 9h6M12 12.500h6M12 16h4"/>',
  building: '<path d="M3 9.500h18M3 15.500h18M6 20V7l1.500-2L9 7v13M15 20V7l1.500-2L18 7v13"/>',
  advice: '<path d="M4 4.500h16v11h-9l-4 4v-4H4z"/><path class="f" d="M11.100 6.700h1.800l-.3 4.300h-1.200zM11.100 12h1.800v1.700h-1.800z"/>',
  art: '<path d="M4 20c0-2.500 1.200-4 3-4s2.700 1.200 2.700 2.500S8.500 20.500 4 20zM9 15.500L18.500 4l1.700 1.500L11 17"/>',
  speed: '<path class="f" d="M3.500 6l8 6-8 6zM12 6l8 6-8 6z"/>',
  walkways: '<path d="M2 20h3.500v-3.500H9V13h3.500V9.500H22M14.500 9.500V20M20 9.500V20M12.500 9.500V5.500H22M17 5.500v4"/>',
  walking: '<path class="f" d="M8 3.500c1.900 0 2.800 1.900 2.600 4-.1 1.400-.8 2.500-.9 3.700l-3.300.3C6.200 10 5.200 8.900 5.200 7c0-2 1.100-3.500 2.800-3.500zM6.600 13l3.100-.3c.2 1.600-.3 2.700-1.400 2.800-1.100.1-1.700-.9-1.700-2.500zM16 8c-1.900 0-2.800 1.900-2.600 4 .1 1.400.8 2.500.9 3.700l3.300.3c.2-1.500 1.200-2.600 1.200-4.500 0-2-1.100-3.500-2.800-3.500zM17.400 17.500l-3.100-.3c-.2 1.600.3 2.700 1.400 2.800 1.100.1 1.700-.9 1.700-2.500z"/>',
  controls: '<rect x="6.500" y="2.500" width="11" height="19" rx="5.500"/><path d="M6.500 10h11M12 2.500V10"/><path class="f" d="M10.800 5h2.400v3.500h-2.400z"/>',
  windows: '<path d="M8 15.500H3v-12h13V8"/><path class="f" d="M3 3.500h13v2.700H3zM8 8.500h13v2.700H8z"/><path d="M8 8.500h13v12H8z"/>',
  unlocked: '<path d="M8 11V7.500a4 4 0 017.700-1.500"/><path class="f" fill-rule="evenodd" d="M5.500 11h13v9.500h-13zm5.500 3.200v3.300h2v-3.300z"/>',
  celebrations: '<path d="M12 10V3M12 14v7M10 12H3M14 12h7M10.600 10.600L5.700 5.700M13.400 10.600l4.900-4.900M10.600 13.400l-4.900 4.900M13.400 13.400l4.900 4.900"/><circle class="f" cx="12" cy="12" r="1.700"/>',
  star: '<path class="f" d="M12 2.800l2.800 5.900 6.400.8-4.700 4.400 1.200 6.400L12 17.200l-5.700 3.100 1.200-6.400L2.800 9.500l6.400-.8z"/>',
  github: '<path class="f" transform="translate(2 2) scale(1.25)" d="M8 0C3.580 0 0 3.580 0 8c0 3.540 2.290 6.530 5.470 7.590.4.070.550-.170.550-.380 0-.190-.010-.820-.010-1.490-2.010.370-2.530-.490-2.690-.940-.090-.230-.480-.940-.820-1.130-.280-.150-.680-.520-.010-.530.630-.010 1.080.580 1.230.820.720 1.210 1.870.870 2.330.660.070-.520.280-.870.510-1.070-1.780-.2-3.640-.890-3.640-3.950 0-.870.310-1.590.820-2.150-.080-.2-.360-1.020.080-2.120 0 0 .670-.210 2.200.820a7.600 7.600 0 014 0c1.530-1.040 2.200-.820 2.200-.820.440 1.100.160 1.920.080 2.120.510.560.820 1.270.820 2.150 0 3.070-1.870 3.750-3.650 3.950.290.250.540.730.540 1.480 0 1.070-.010 1.930-.010 2.200 0 .210.150.460.550.380A8 8 0 0016 8c0-4.420-3.580-8-8-8z"/>',
  // (CodeRook's own mark, from coderook.com/favicon.svg)
  coderook: '<g transform="scale(.75)" stroke-width="2.600"><rect x="13" y="4" width="15" height="15" rx="3.700" stroke="#9a7a3c"/><rect x="4" y="13" width="15" height="15" rx="3.700" fill="#14271c" stroke="#E8A13F"/></g>',
  tick: '<path d="M5.500 12.500l4.300 4.300 8.700-9.300"/>',
  mod: '<path d="M4 8h5c-1.500-3.500.500-5 2.500-5S15.500 4.500 14 8h6v5c-3.500-1.500-5 .5-5 2.300 0 1.900 1.500 3.900 5 2.400V21H4z"/>',
  down: '<path d="M12 3.500v11M7 10l5 5 5-5M4.500 19.500h15"/>',
  right: '<path d="M12 3l7.500 2.800v5.700c0 4.500-3 7.700-7.500 9.500-4.500-1.800-7.500-5-7.500-9.500V5.800z"/><path d="M8.500 11.800l2.500 2.500 4.500-5"/>',
  place: '<path d="M3.500 11.500L12 4l8.500 7.500M6 9.800V20h12V9.800M10 20v-5.500h4V20"/>',
  make: '<path d="M4 20l1-4.500L15.500 5l3.500 3.500L8.500 19zM13 7.500l3.500 3.500"/>',
  test: '<path d="M9.500 3v6L4.500 18.500c-.8 1.500 0 2.500 1.500 2.500h12c1.500 0 2.300-1 1.500-2.500L14.500 9V3M8 3h8"/><path class="f" d="M7.700 14.500h8.600l2 4.200c.3.700 0 1.100-.7 1.100H6.400c-.7 0-1-.4-.7-1.100z"/>',
  compare: '<path d="M3 5h7.500v14H3zM13.500 5H21v14h-7.500z"/><path class="f" d="M13.500 5H21v14h-7.500z"/>',
};

let gettingWas = '';
let now = null, answers = {}, at = 0, screen = 'home', place = 'home';

function note(text, good) {
  document.querySelector('.note')?.remove();
  if (!text) return;
  const n = attr(el(`div.note${good ? '.good' : ''}`, {}, text), { role: 'alert' });
  document.body.append(n);
  setTimeout(() => n.remove(), 7000);
}
// A button's work, once at a time; what went wrong is said
const doing = (fn) => async (e) => {
  const b = e.currentTarget;
  if (b.disabled) return;
  b.disabled = true;
  note('');
  try {
    const r = await fn();
    if (r?.error) note(r.error);
    else if (r?.questions) { now = r; foot(false); }
    return r;
  } finally { b.disabled = false; }
};
// A round button as on the game's own bars: a gold disc in a green ring
function badge(id, name, onclick, ...more) {
  const disc = el('span.disc', {});
  disc.innerHTML = `<svg viewBox="0 0 24 24">${ICONS[id]}</svg>`;
  const b = el('button.badge', { onclick }, disc, el('span.name', {}, name), ...more);
  b.dataset.id = id;
  return b;
}
const icon = (id, what = 'span.disc') => { const d = el(what, {}); d.innerHTML = `<svg viewBox="0 0 24 24">${ICONS[id]}</svg>`; return d; };
const image = (name, more = '') => el(`img${more}`, { src: `pictures/${name}.jpg`, alt: '' });

// One zoo two ways, the second on the left of a slanted line
const split = (right, left) => el('div.split', {}, image(right), image(left, '.left'), el('i.edge', {}));

// The player shows where their Zoo Tycoon is
async function find() {
  const r = await launcher.find();
  if (r.zooTycoon) { now = r; show(now.hasSettings ? 'home' : 'first'); }
  return r;
}

// A program that isn't on this PC: its whole page is grey, with the download
// in the middle and none of its options; the colour comes in from the left as
// it downloads (pages.js fills in the middle)
const notHere = (id, right, left) => el(`section.place.${id}.away`, {}, split(right, left), el('div.live', {}, split(right, left)), el('i.front', {}), el('div.get.panel', {}));

let homeMoved = null, homeWas = ''; // (the round buttons, when the additions change in the game)
const answersNow = () => JSON.stringify([now.answers, now.original]);
const screens = {
  home() {
    homeMoved = null;
    if (!now.zooTycoon || !now.apps.game.here) return notHere('home', 'home_day', 'home_night');
    // pointing at an addition shows it; a click switches it
    const frame = el('figure.frame', {}), how = el('h2', {});
    let shown = '';
    const look = (id) => {
      const q = QUIZ[id], on = !!now.answers[id];
      if (id !== shown || !frame.firstChild) frame.replaceChildren(...(q?.pictures || ['home_zoo']).map((p, i) => image(p, i ? '.fade' : '')), el('figcaption', {}));
      shown = id;
      frame.lastChild.replaceChildren(...(q ? [el('b', {}, `${q.title}: ${on ? 'on' : 'off'}`), on ? q.on : q.off] : [now.original ? 'Your zoo, as it was in 2001' : 'Your zoo, with the additions you picked']));
    };
    const badges = now.questions.map((id) => {
      const b = attr(badge(id, QUIZ[id].short, async (e) => { await doing(() => launcher.switchTo({ id, on: !now.answers[id] }))(e); b.focus({ preventScroll: true }); fresh(); look(id); }), { role: 'switch', 'aria-label': QUIZ[id].title });
      b.addEventListener('mouseenter', () => look(id));
      b.addEventListener('focus', () => look(id));
      return b;
    });
    const fresh = () => {
      homeWas = answersNow();
      how.textContent = now.original ? 'Just like the original' : 'With new additions';
      now.questions.forEach((id, i) => badges[i].setAttribute('aria-checked', !!now.answers[id]));
    };
    fresh(); look('');
    homeMoved = () => { fresh(); look(shown); };
    return el('section.place.home', {}, split('home_day', 'home_night'),
      el('div.about', {}, el('h1', {}, 'Zoo Tycoon'), el('p', {}, 'The zoo you grew up with, on a modern PC. Play it as it was in 2001, or with new additions.'), how, el('div.badges', {}, ...badges),
        el('div.links', {}, el('button.link', { onclick: () => show('first') }, 'Change how you play'), el('button.link', { onclick: () => show('news') }, "What's new"))),
      frame, el('div.work.panel', {}));
  },
  lab() {
    if (!now.apps.lab.here) return notHere('lab', 'lab_zoo', 'lab_plan');
    const picture = image(LAB[at].picture), says = el('figcaption', {}, LAB[at].says);
    const tools = LAB.map((t, i) => attr(badge(t.id, t.name, () => {
      at = i;
      picture.src = `pictures/${t.picture}.jpg`;
      says.textContent = t.says;
      tools.forEach((b, j) => b.setAttribute('aria-pressed', i === j));
    }), { 'aria-pressed': i === at }));
    return el('section.place.lab', {}, split('lab_zoo', 'lab_plan'),
      el('div.about', {}, el('h1', {}, 'ZT1 Lab'), el('p', {}, 'The workshop behind the zoo. Make your own animals, buildings and maps, and see how the original game works inside.'), el('div.badges', {}, ...tools),
        el('div.links', {}, el('button.link', { onclick: () => show('news') }, "What's new"))),
      el('figure.frame', {}, picture, says), el('div.work.panel', {}));
  },
  first() {
    return el('section.first', {},
      el('h1', {}, 'How would you like to play?'), el('p', {}, 'You can change this at any time.'),
      el('div.ways', {},
        el('button.way.panel', { onclick: doing(async () => { const r = await launcher.original(); if (!r.error) { now = r; show('home'); } return r; }) },
          el('span.pic', {}, image('zoo_2001')), el('b', {}, 'Just like the original'), el('span.t', {}, 'Zoo Tycoon as it was in 2001, on a modern PC. All the additions are off.')),
        el('button.way.panel', { onclick: () => { answers = { ...now.answers }; at = 0; show('ask'); } },
          el('span.pic', {}, image('zoo_night')), el('b', {}, 'With new additions'), el('span.t', {}, `Pick the new things you want, one at a time. ${now.questions.length} quick questions.`))),
      el('button.link', { onclick: () => show('home') }, now.hasSettings ? 'Back' : 'Skip for now'));
  },
  ask() {
    const id = now.questions[at], q = QUIZ[id];
    const pick = (on) => () => { answers[id] = on; at++; show(at < now.questions.length ? 'ask' : 'done'); };
    const answer = (on, name, about) => el(`button.answer${!!answers[id] === on ? '.now' : ''}`, { onclick: pick(on) }, el('b', {}, name, !!answers[id] === on ? el('i', {}, 'now') : null), el('span', {}, about));
    const frame = el('figure.frame', {});
    if (q.pictures) frame.append(...q.pictures.map((p, i) => image(p, i ? '.fade' : '')));
    else frame.append(el('div.none', {}, 'Picture to come'));
    if (q.says) frame.append(el('figcaption', {}, q.says));
    return el('section.ask.panel', {},
      el('div.words', {}, el('p.count', {}, `${at + 1} of ${now.questions.length}`), el('h1', {}, q.title),
        answer(true, 'Turn it on', q.on), answer(false, 'Leave it off', q.off),
        el('button.link', { onclick: () => { if (at-- > 0) show('ask'); else show('first'); } }, 'Back')),
      frame);
  },
  done() {
    const list = el('ul', {}, ...now.questions.map((id) => {
      const s = attr(el('button.switch', { onclick() { answers[id] = !answers[id]; s.setAttribute('aria-checked', answers[id]); } }), { role: 'switch', 'aria-checked': !!answers[id], 'aria-label': QUIZ[id].title });
      return el('li', {}, QUIZ[id].title, s);
    }));
    return el('section.done.panel', {}, el('h1', {}, 'Your choices'), list,
      el('div.row', {}, el('button.main', { onclick: doing(async () => { const r = await launcher.answers(answers); if (!r.error) { now = r; show('home'); } return r; }) }, 'Save choices'),
        el('button.link', { onclick: () => { at = now.questions.length - 1; show('ask'); } }, 'Back')));
  },
};
function show(name) {
  if (name === 'lab' && screen !== 'lab') at = 0;
  if (name === 'home' || name === 'lab') place = name;
  // (nothing half asked or half read is left for the next time)
  if (name !== screen) { reading = ''; removing = ''; asking = false; if (name === 'news' && releases) getNews(); }
  screen = name;
  $('page').replaceChildren(screens[name]());
  foot();
}
// (a download's progress, a program opened or closed)
launcher.changed((s) => {
  const had = now.apps, was = settingsKey();
  now = s;
  // (just installed: its own page takes over, and the first question)
  const here = screen === 'home' ? 'game' : screen;
  if (now.apps[here] && now.apps[here].here !== had[here].here) return show(here === 'game' && now.apps.game.here && !now.hasSettings ? 'first' : screen);
  if (screen === 'home' && homeMoved && homeWas !== answersNow()) homeMoved();
  foot(false);
  if (screen === 'settings' && was !== settingsKey()) drawSettings();
  if (screen === 'mods' && mods) {
    const at = now.getting ? `${now.getting.mod}/${now.getting.part}` : '';
    if (modsMoved()) { if (!online || online.error) getOnline(); modWork(() => launcher.mods()); } else if (at !== gettingWas) drawMods(); else if (at) modsTick();
    gettingWas = at;
  }
});
addEventListener('blur', () => document.body.classList.add('away'));
addEventListener('focus', () => document.body.classList.remove('away'));
addEventListener('keydown', (e) => {
  // (in a list it closes it, and in a search it clears that first)
  if (e.key !== 'Escape' || screen === 'home' || e.target.tagName === 'SELECT' || (e.target.type === 'search' && e.target.value)) return;
  show(screen === 'news' ? place : 'home');
});

// (main.js --shots: a screen, and the state it's to be drawn in)
const over = (a, b) => { for (const [k, v] of Object.entries(b)) a[k] = v && typeof v === 'object' && !Array.isArray(v) && a[k] ? over({ ...a[k] }, v) : v; return a; };
window.launcherShow = async (name, more) => {
  const [s, n] = name.split(':');
  now = over(await launcher.state(), more?.now || {});
  screen = s;
  if (s === 'news') { place = n === 'lab' ? 'lab' : 'home'; reading = n || ''; }
  if (s === 'mods') { modsMoved(); held = !!more?.online; mods = await launcher.mods(); finding = n !== 'yours' && n !== 'remove'; online = more?.online || (await launcher.modFind()); chosen = more?.chosen || ''; asking = n === 'remove'; search = more?.search || ''; showing = 'all'; }
  answers = { ...now.answers }; at = +n || 0;
  show(s);
  if (s === 'home' && n) document.querySelectorAll('.badge')[n]?.dispatchEvent(new Event('mouseenter'));
};
(async () => {
  // (pages.js, after this one, draws the bottom bar: it may not be in yet)
  if (document.readyState === 'loading') await new Promise((ok) => addEventListener('DOMContentLoaded', ok, { once: true }));
  now = await launcher.state();
  show(now.hasSettings || !now.zooTycoon || !now.apps.game.here ? 'home' : 'first');
})();
