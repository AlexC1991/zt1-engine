'use strict';
// The bottom bar's button and progress, What's new, Mods and Settings.
// (app.js has the helpers and the other screens; everything another person
// wrote - a mod's words, the notes - goes in as text, never as HTML)
const NAME = { game: 'Zoo Tycoon', lab: 'ZT1 Lab' };
const size = (n) => (n >= 1e9 ? `${(n / 1e9).toFixed(1)} GB` : n >= 1e6 ? `${Math.round(n / 1e6)} MB` : `${Math.max(1, Math.round(n / 1e3))} KB`);
const ofSize = (done, total) => (total >= 1e9 ? `${(done / 1e9).toFixed(1)} of ${size(total)}` : `${Math.round(done / 1e6)} of ${size(total)}`);
function left(job) {
  if (!job.rate) return '';
  const s = (job.total - job.done) / job.rate, m = Math.round(s / 60);
  return s < 50 ? 'less than a minute left' : m <= 1 ? '1 minute left' : `${m} minutes left`;
}
const news = ["What's new", () => show('news')];
const link = (text, onclick) => el('button.link', { onclick }, text);
const act = (fn) => doing(fn);

// What the bar says and does for a program: { line, links, bar, button }
function saying(id) {
  const a = now.apps[id], u = now.updates, o = u.offers[id], job = u.job, go = id === 'lab' ? 'Open' : 'Play', whole = `${go} ${NAME[id]}`, get = () => launcher.install(id);
  const start = async () => { const r = await launcher.open(id); return r; };
  const play = { text: whole, run: start }, anyway = [`${go} anyway`, act(start)];
  if (id === 'game' && !now.zooTycoon) return { line: '', button: { text: 'Find Zoo Tycoon', run: find } };
  if (a.open) return { line: `${NAME[id]} is open.`, button: { text: whole, off: true } };
  if (job?.id === id) {
    const cancel = ['Cancel', act(() => launcher.cancel(id))];
    if (job.step === 'downloading') return { line: `${ofSize(job.done, job.total)}${left(job) ? `, ${left(job)}` : ''}`, links: a.here ? [anyway] : [cancel], bar: job.done / job.total, button: { text: 'Pause', quiet: true, run: launcher.pause } };
    return { line: job.step === 'checking' ? 'Making sure the download is right' : 'Putting it in place', bar: 1, button: { text: job.step === 'checking' ? 'Checking' : 'Installing', off: true } };
  }
  const other = job && job.id !== 'launcher' ? { line: `${NAME[job.id]}: ${ofSize(job.done, job.total)}`, bar: job.done / job.total } : null;
  // (the reason is on its own page: too long for here)
  if (u.errors[id]) return { line: `${NAME[id]} wasn't ${a.here ? 'updated' : 'installed'}.`, bad: true, links: [['Why?', () => show(id === 'lab' ? 'lab' : 'home')], ...(a.here ? [anyway] : [])], button: { text: 'Try again', run: get } };
  if (o && o.part > 0 && o.part < o.size) return { line: `Paused at ${ofSize(o.part, o.size)}.`, links: [['Cancel', act(() => launcher.cancel(id))], ...(a.here ? [anyway] : [])], bar: o.part / o.size, faded: true, button: { text: 'Resume', run: get } };
  if (!a.here) {
    const text = `Download ${NAME[id]}`;
    if (other) return { ...other, button: { text, off: true } };
    if (!o) return { line: '', button: u.looking ? { text: 'Looking for it', off: true } : { text: 'Try again', run: launcher.look } };
    return { line: '', button: { text, run: get } };
  }
  if (other) return { ...other, button: play };
  if (o?.waiting) return { line: `Version ${o.waiting} is out.`, links: [news, anyway], button: { text: `Update ${NAME[id]}`, run: get } };
  if (u.done?.id === id) return { line: u.done.updated ? `Updated to ${u.done.version}.` : u.done.again ? 'Repaired.' : 'Installed.', links: u.done.updated ? [news] : [], button: play };
  return { line: u.looking ? 'Looking for updates' : u.trouble === 'offline' ? `No internet. You can still ${id === 'lab' ? 'open it' : 'play'}.` : a.version ? `Version ${a.version}` : '', button: play };
}

// ---- a program being fetched. Here already: a panel under its picture. Not
// here: the middle of its grey page. The gold runs through the three steps
const STEPS = ['downloading', 'checking', 'installing'];
const ABOUT = {
  game: 'The zoo you grew up with, on a modern PC. It plays your own copy of the 2001 game.',
  lab: 'The workshop behind the zoo. Make your own animals, buildings and maps.',
};
let workKey = '';
function work(id, again) {
  const box = document.querySelector('.work, .get');
  if (!box) return false;
  const a = now.apps[id], u = now.updates, o = u.offers[id], job = u.job?.id === id ? u.job : null, half = !job && o?.part > 0 && o.part < o.size, away = box.classList.contains('get');
  const kind = id === 'game' && !now.zooTycoon ? 'lost' : u.errors[id] ? 'failed' : job ? 'going' : half ? 'half' : !a.here ? 'none' : o?.waiting ? 'waiting' : u.done?.id === id ? 'done' : '';
  const step = job ? STEPS.indexOf(job.step) : half ? 0 : kind === 'done' ? 3 : -1, part = job && step === 0 ? job.done / job.total : half ? o.part / o.size : step > 0 ? 1 : 0;
  const busy = !job && u.job && u.job.id !== 'launcher' ? u.job.id : '';
  const key = [id, kind, step, o?.size, o?.waiting, u.errors[id], u.looking, u.trouble, busy, now.config.library, now.hasSettings, away].join();
  if (again || key !== workKey) {
    workKey = key;
    box.hidden = !kind;
    const fact = (name, words, ...more) => el('div', {}, el('span', {}, name), el('b', { title: words }, words), ...more);
    const rail = () => attr(el('div.rail', {}, ...STEPS.flatMap((s, i) => { const d = icon(['down', 'right', 'place'][i]); if (step >= i) d.classList.add('lit'); if (step === i && !half) d.classList.add('at'); return [i ? el(`div.track${step === i ? '.busy' : ''}`, {}, el('i', {})) : null, d]; })), { role: 'progressbar', 'aria-valuemin': 0, 'aria-valuemax': 100, 'aria-label': `Downloading ${NAME[id]}` });
    const counts = () => el('div.counts', {}, el('span', {}), el('span', {}), el('span', {}));
    const title = { lost: "We couldn't find Zoo Tycoon", failed: u.errors[id], half: 'Paused', none: NAME[id], waiting: `${NAME[id]} ${o?.waiting} is out`, done: `${NAME[id]} is ready`, going: job && [`Downloading ${NAME[id]}`, 'Making sure the download is right', 'Putting it in place'][step] }[kind] || '';
    const head = () => el('div.head', {}, attr(el(`h2${kind === 'failed' ? '.bad' : ''}`, {}, title), { role: 'status' }), el('strong', {}));
    if (!away) {
      box.replaceChildren(...(!kind ? [] : [head(),
        ...(kind === 'waiting' ? [el('div.what', {}, fact('To download', size(o.size)), fact('You have', a.version || 'an older one'), el('div', {}, link("What's new", () => show('news'))))]
          : kind === 'failed' ? [el('p', {}, 'Your old version still works.')] : [rail(), counts()])]));
    } else {
      const big = (text, run, mark, off) => el('button.main.big', { disabled: !!off, onclick: act(run) }, mark ? icon(mark, 'i') : null, text), get = () => launcher.install(id), quit = link('Cancel', act(() => launcher.cancel(id)));
      const library = act(async () => { const r = await launcher.library(); if (r?.apps) { now = r; foot(); } return r; });
      box.replaceChildren(...({
        lost: () => [el('h1', {}, title), el('p', {}, "This plays your own copy of the 2001 game, so it needs to be on this PC. If it is, show us the folder it's in: the one with zoo.exe."), big('Find Zoo Tycoon', find)],
        none: () => [el('h1', {}, title), el('p', {}, ABOUT[id]),
          o ? big(busy ? `Waiting for ${NAME[busy]}` : `Download ${NAME[id]}`, get, busy ? '' : 'down', busy) : u.looking ? big('Looking for it', get, '', true) : big('Try again', launcher.look),
          o ? el('div.sums', {}, el('span', {}, `${size(o.size)} to download, ${size(o.space)} of free space needed`), el('span', { title: now.config.library }, now.config.library), link('Change', library))
            : el('p.why', {}, u.looking ? '' : u.trouble === 'offline' ? "There's no internet, so it can't be downloaded yet." : "It isn't ready to download yet.")],
        failed: () => [el('h1.bad', {}, "That didn't work"), el('p', {}, `${title} Nothing on your PC was changed.`), big('Try again', get),
          el('div.sums', {}, el('span', { title: now.config.library }, now.config.library), link('Change', library))],
      }[kind] || (() => [head(), rail(), counts(), el('div.row', {}, ...(kind === 'half' ? [el('button.main', { onclick: act(get) }, 'Resume'), quit] : step === 0 ? [el('button.main.quiet', { onclick: act(launcher.pause) }, 'Pause'), quit] : []),
        id === 'game' && !now.hasSettings ? link('Choose how to play', () => show('first')) : null)]))());
    }
  }
  if (away) {
    // (what has come so far is in colour, up to a gold line)
    const live = document.querySelector('.live'), front = document.querySelector('.front');
    live.style.clipPath = `inset(0 ${100 - part * 100}% 0 0)`; front.style.left = `${part * 100}%`; front.hidden = !part || part === 1;
  }
  const tracks = box.querySelectorAll('.track i');
  if (tracks.length) {
    // (the first length is the download, the second the check)
    tracks[0].style.width = `${part * 100}%`; tracks[1].style.width = step > 1 ? '100%' : '0%';
    box.querySelector('.rail').classList.toggle('faded', !!half);
    box.querySelector('.rail').setAttribute('aria-valuenow', Math.round(part * 100));
    box.querySelector('strong').textContent = step === 0 ? `${Math.floor(part * 100)}%` : '';
    const words = step === 0 ? [ofSize(job ? job.done : o.part, job ? job.total : o.size), job?.rate ? `${(job.rate / 1e6).toFixed(job.rate < 1e7 ? 1 : 0)} MB a second` : '', half ? 'It carries on from here' : left(job)]
      : [step === 1 ? 'Every download is checked before it goes in' : step === 2 ? (a.here ? 'Your old version is kept until this one is in' : 'Nearly there') : u.done?.updated ? `Updated to ${u.done.version}` : u.done?.again ? `Repaired, version ${u.done.version}` : `Version ${u.done?.version}`, '', ''];
    box.querySelectorAll('.counts span').forEach((e, i) => { if (e.textContent !== words[i]) e.textContent = words[i]; });
  }
  return away ? 'away' : !!kind;
}

// ---- the project's pages, and its stars
let starKey = '';
function drawStars() {
  if (starKey === String(now.stars)) return;
  const more = starKey && now.stars > +starKey;
  starKey = String(now.stars);
  $('star').replaceChildren(
    attr(el('button', { onclick: () => launcher.page('github') }, icon('github', 'i'), 'Star on GitHub', el(`b${more ? '.new' : ''}`, {}, icon('star', 'i'), now.stars ? now.stars.toLocaleString('en') : null)), { 'aria-label': `Star the project on GitHub${now.stars ? `: ${now.stars} stars` : ''}` }),
    attr(el('button', { onclick: () => launcher.page('coderook') }, icon('coderook', 'i'), 'CodeRook'), { 'aria-label': 'The project on CodeRook' }));
}

// The bar is made again only when its button or links change; a tick of the
// download changes the words and the width, so the keyboard keeps its place
let footKey = '';
// The launcher's own part of the bar, apart from the program's button
function own() {
  const u = now.updates, l = u.offers.launcher, job = u.job?.id === 'launcher' ? u.job : null;
  if (job) return { line: job.step === 'downloading' ? `Updating the launcher, ${Math.floor((job.done / job.total) * 100) || 0}%` : 'Updating the launcher' };
  if (l?.waiting) return { line: `Launcher ${l.waiting} is out`, update: true };
  return { line: u.looking ? 'Looking for updates' : `Launcher ${now.version}`, look: !u.looking && !u.job };
}
function foot(again = true) {
  const id = place === 'lab' && screen !== 'mods' ? 'lab' : 'game', quiz = ['first', 'ask', 'done'].includes(screen), mine = own();
  let s = saying(id);
  drawStars();
  // (what's going on is said once: on its own page, above; and a program that
  // isn't here has its button there too)
  const said = (screen === 'home' || screen === 'lab') && work(id, again);
  if (said) s = { line: '', links: said === 'away' ? [] : (s.links || []).filter((l) => l !== news && l[0] !== 'Why?'), button: said === 'away' ? null : s.button };
  if (screen === 'mods' && now.getting) s = { line: `${now.getting.name}: ${now.getting.total ? ofSize(now.getting.done, now.getting.total) : 'starting'}`, bar: now.getting.total ? now.getting.done / now.getting.total : 0, links: [['Cancel', () => launcher.modStop()]], button: s.button };
  const b = quiz ? null : s.button;
  const key = JSON.stringify([screen, b?.text, b?.off, s.bar != null, s.bad, (s.links || []).map((l) => l[0]), waitingFor(), mine.update, mine.look]);
  if (again || key !== footKey) {
    footKey = key;
    const tab = (name, text, dot) => { const t = el('button.tab', { onclick: () => show(name) }, text, dot ? attr(el('i.dot', {}), { title: 'There is an update' }) : null); if (name === tabOf()) t.setAttribute('aria-current', 'page'); return t; };
    const w = waitingFor();
    $('foot').replaceChildren(tab('home', 'Zoo Tycoon', w.game), tab('lab', 'ZT1 Lab', w.lab), tab('mods', 'Mods'), tab('settings', 'Settings'),
      el('div.state', {}, el('div.says', {}, attr(el(`span.line${s.bad ? '.bad' : ''}`, {}), { role: 'status' }), ...(s.links || []).map(([t, fn]) => link(t, fn))),
        s.bar != null ? attr(el(`div.progress${s.faded ? '.faded' : ''}`, {}, el('i', {})), { role: 'progressbar', 'aria-valuemin': 0, 'aria-valuemax': 100 }) : null),
      b ? el(`button.main${b.quiet ? '.quiet' : ''}`, { disabled: !!b.off, onclick: act(b.run || (() => {})) }, b.text) : '',
      el('div.own', {}, attr(el('span', {}), { role: 'status' }), mine.update ? el('button.small.go', { onclick: act(launcher.updateLauncher) }, 'Update Launcher') : mine.look ? link('Check for updates', act(launcher.look)) : null));
  }
  const line = document.querySelector('#foot .line'), about = document.querySelector('.own span');
  if (line.textContent !== s.line) line.textContent = line.title = s.line;
  if (about.textContent !== mine.line) about.textContent = mine.line;
  const bar = document.querySelector('#foot .progress');
  if (bar) { bar.firstChild.style.width = `${Math.min(100, s.bar * 100)}%`; bar.setAttribute('aria-valuenow', Math.round(s.bar * 100)); }
}
const waitingFor = () => Object.fromEntries(Object.entries(now.updates.offers).map(([k, o]) => [k, !!o?.waiting]));
const tabOf = () => (['mods', 'settings', 'lab'].includes(screen) ? screen : screen === 'news' ? place : 'home');

// ---- What's new: each release's page, as GitHub and CodeRook show one
// The notes are Markdown; only text, bold, slanted, code and links to the
// project's own sites come out of it, always as text
function words(text) {
  const out = [], find = /\*\*(.+?)\*\*|__(.+?)__|`([^`]+)`|\*([^*\s][^*]*)\*|\[([^\]]+)\]\((https:[^)\s]+)\)|(https:\/\/[^\s)]+)/g;
  let from = 0;
  for (const m of text.matchAll(find)) {
    if (m.index > from) out.push(text.slice(from, m.index));
    from = m.index + m[0].length;
    if (m[1] || m[2]) out.push(el('strong', {}, ...words(m[1] || m[2])));
    else if (m[3]) out.push(el('code', {}, m[3]));
    else if (m[4]) out.push(el('em', {}, m[4]));
    else out.push(link(m[5] || m[7], () => launcher.link(m[6] || m[7])));
  }
  if (from < text.length) out.push(text.slice(from));
  return out;
}
function markdown(text) {
  const out = [], lists = []; // (lists: [indent, element] from the outside in)
  let para = null, quote = null;
  const put = (e) => { (quote || { append: (x) => out.push(x) }).append(e); };
  for (const raw of text.replace(/<!--[\s\S]*?-->/g, '').split(/\r?\n/)) {
    const q = /^\s*>\s?(.*)/.exec(raw), line = q ? q[1] : raw, t = line.trim();
    if (!q && quote) { quote = null; para = null; lists.length = 0; }
    if (q && !quote) { para = null; lists.length = 0; const b = el('blockquote', {}); out.push(b); quote = b; }
    const h = /^(#{1,6})\s+(.+?)\s*#*$/.exec(t), li = /^(\s*)(?:[-*+]|(\d+)[.)])\s+(.*)/.exec(line);
    if (!t) { para = null; continue; }
    if (h) { para = null; lists.length = 0; put(el(['h1', 'h2', 'h3'][Math.min(h[1].length, 3) - 1], {}, ...words(h[2]))); continue; }
    if (/^([-*_])(\s*\1){2,}$/.test(t)) { para = null; lists.length = 0; put(el('hr', {})); continue; }
    if (li) {
      para = null;
      while (lists.length && lists.at(-1)[0] > li[1].length) lists.pop();
      if (!lists.length || lists.at(-1)[0] < li[1].length) {
        const l = el(li[2] ? 'ol' : 'ul', {});
        if (lists.length) lists.at(-1)[1].lastChild.append(l); else put(l);
        lists.push([li[1].length, l]);
      }
      lists.at(-1)[1].append(el('li', {}, ...words(li[3])));
    } else if (lists.length && /^\s/.test(line)) lists.at(-1)[1].lastChild.append(' ', ...words(t));
    else {
      lists.length = 0;
      const label = /^\*\*([^*]+)\*\*:?$/.exec(t);
      if (label) { para = null; put(el('h4', {}, label[1])); } else if (para) para.append(el('br', {}), ...words(t)); else put(para = el('p', {}, ...words(t)));
    }
  }
  return out;
}
let releases = null, reading = '';
const day = (d) => (d ? new Date(`${d}T12:00:00`).toLocaleDateString('en-GB', { day: 'numeric', month: 'long', year: 'numeric' }) : '');
async function getNews() { const was = JSON.stringify(releases); releases = await launcher.news(); if (screen === 'news' && was !== JSON.stringify(releases)) show('news'); }
screens.news = () => {
  if (!releases) getNews();
  const id = place === 'lab' ? 'lab' : 'game', have = now.apps[id].version, all = releases || [], waits = now.updates.offers[id]?.waiting, r = all.find((x) => x.version === (reading || waits)) || all[0]; // (what's being offered, if something is)
  const versions = all.map((x, i) => attr(el('button.version', { onclick: () => { reading = x.version; show('news'); } }, el('b', {}, x.version), i ? null : el('i', {}, 'Latest'), x.version === have ? el('i.have', {}, 'You have this') : x.version === now.version ? el('i.have', {}, 'Your launcher') : null), { 'aria-current': x === r }));
  const body = r && attr(el('div.scroll.notes', {}, ...markdown(r.notes)), { tabindex: 0 });
  if (body && id === 'lab') queueMicrotask(() => { const h = [...body.children].find((e) => /^H[1-3]$/.test(e.tagName) && /\bLab\b/.test(e.textContent)); if (h) body.scrollTop = h.offsetTop - 4; });
  return el(`section.place.news${id === 'lab' ? '.lab' : ''}`, {}, id === 'lab' ? split('lab_zoo', 'lab_plan') : split('home_day', 'home_night'),
    el('div.about', {}, el('h1', {}, "What's new"), el('div.versions', {}, ...versions), link('Back', () => { reading = ''; show(place); })),
    el('article.panel.side', {}, ...(r ? [
      el('header', {}, el('h1', {}, r.name || `Version ${r.version}`), el('div.meta', {}, el('span.tag', {}, `v${r.version}`), r === all[0] ? el('span.latest', {}, 'Latest') : null, el('span', {}, day(r.date)), link('GitHub', () => launcher.link(`https://github.com/AlexC1991/zt1-engine/releases/tag/v${r.version}`)))), body]
      : [el('p.empty', {}, releases ? 'Nothing to show without internet.' : 'Getting the notes')])));
};

// ---- Mods: every mod as a square, yours and the online list's; and yours as
// a list. What's picked is beside them
let mods = null, online = null, chosen = '', finding = true, asking = false, search = '', showing = 'all';
async function modWork(fn) { const r = await fn(); if (r?.error) note(r.error); else if (r?.list) mods = r; if (screen === 'mods') drawMods(); return r; }
// What the page knows is thrown away when the game or the mods folder changes,
// and pictures and sizes also when the game closes (its own menu may have changed them)
let modsFrom = '', modsOpen = false, held = false;
function modsMoved() {
  const from = JSON.stringify([now.apps.game.here, now.apps.game.version, now.zooTycoon, now.modsFolder]), open = now.apps.game.open;
  const fresh = from !== modsFrom, turned = open !== modsOpen;
  if (fresh || (turned && !open)) { faces.clear(); sizes.clear(); }
  if (fresh) online = null;
  modsFrom = from; modsOpen = open;
  return fresh || turned;
}
const keyed = (b, key) => { b.dataset.key = key; return b; };

// A mod's picture, put in wherever it's shown once it's been read; the game's
// own small art is shown at whole sizes, so it stays sharp
const faces = new Map(), sizes = new Map();
function fillFace(f, face) {
  if (!face?.src) return;
  const img = el('img', { alt: '', src: face.src });
  f.replaceChildren(img);
  f.classList.toggle('sprite', !!face.sprite);
  // (a tall picture in a wide place: all of it)
  if (!face.sprite) img.decode().then(() => { if (img.naturalWidth / img.naturalHeight < (f.clientWidth / f.clientHeight) * .85) f.classList.add('tall'); }, () => {});
  if (face.sprite) img.decode().then(() => {
    const k = Math.min(4, Math.floor(Math.min((f.clientWidth * .86) / img.naturalWidth, (f.clientHeight * .86) / img.naturalHeight)));
    if (k >= 1) { img.style.width = `${img.naturalWidth * k}px`; img.style.height = `${img.naturalHeight * k}px`; } else img.classList.add('fit');
  }, () => {});
}
function face(e) {
  const f = el('span.face', {}, icon('mod', 'i')), b64 = e.net?.picture;
  f.dataset.face = e.key;
  if (!faces.has(e.key)) {
    faces.set(e.key, null);
    const theirs = typeof b64 === 'string' && /^[A-Za-z0-9+/=]+$/.test(b64) ? { src: `data:image/png;base64,${b64}`, sprite: false } : null;
    if (theirs || !e.mine) faces.set(e.key, theirs);
    else launcher.modPicture(e.mine.folder).then((p) => { faces.set(e.key, p); document.querySelectorAll('[data-face]').forEach((x) => { if (x.dataset.face === e.key) fillFace(x, p); }); });
  }
  requestAnimationFrame(() => fillFace(f, faces.get(e.key)));
  return f;
}
function weight(e) {
  const s = el('span.weight', {}, sizes.get(e.key) ? size(sizes.get(e.key)) : '');
  s.dataset.weight = e.key;
  if (!sizes.has(e.key)) { sizes.set(e.key, 0); launcher.modSize(e.mine.folder).then((n) => { sizes.set(e.key, n); document.querySelectorAll('[data-weight]').forEach((x) => { if (x.dataset.weight === e.key) x.textContent = size(n); }); }); }
  return s;
}

// Yours and the online list's as one: { key, name, author, version, about,
// mine, net, here, part, update }
function newer(a, b) {
  const n = (v) => String(v).split(/[^0-9]+/).filter(Boolean).map(Number), x = n(a), y = n(b);
  for (let i = 0; i < Math.max(x.length, y.length); i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) > (y[i] || 0);
  return false;
}
const old = (e, p) => { const v = partOf(e, p); return !!v && v !== '?' && !!e.net.version && newer(e.net.version, v); };
const partOf = (e, p) => (e.mine ? e.mine.parts[p.id] || (e.net.parts.length === 1 ? e.mine.version || '?' : '') : '');
function everyMod() {
  const out = new Map(), key = (s) => s.toLowerCase(), left = [];
  for (const m of mods.list) out.set(key(m.folder), { key: key(m.folder), mine: m, net: null });
  // (by folder, where a download goes; then a copy that was added by hand)
  for (const n of online?.mods || []) { const e = out.get(key(n.folder || n.id)); if (e) e.net = n; else left.push(n); }
  for (const n of left) {
    const e = [...out.values()].find((x) => x.mine && !x.net && x.mine.id === n.id);
    if (e) Object.assign(e, { net: n, apart: true }); else out.set(key(n.folder || n.id), { key: key(n.folder || n.id), mine: null, net: n });
  }
  return [...out.values()].map((e) => {
    const m = e.mine || e.net, got = e.net ? e.net.parts.filter((p) => partOf(e, p)) : [];
    return { ...e, name: m.name, author: m.author, version: m.version, about: m.about || e.net?.about || '', here: !!e.mine, some: !!e.mine && !!e.net && got.length > 0 && got.length < e.net.parts.length,
      later: got.some((p) => old(e, p)), update: !e.apart && got.some((p) => old(e, p)), busy: !!now.getting && now.getting.mod === e.net?.id, size: (e.net?.parts || []).reduce((n, p) => n + (p.size || 0), 0) };
  }).sort((a, b) => a.name.localeCompare(b.name));
}
const get = (e, p) => modWork(() => launcher.modGet({ mod: e.net.id, part: p.id, name: e.name })).then(() => { faces.delete(e.key); sizes.delete(e.key); if (screen === 'mods') drawMods(); });
const canGet = () => !now.getting && !now.apps.game.open;
const flipMod = (e, where) => attr(keyed(el('button.switch', { disabled: now.apps.game.open, onclick: () => modWork(() => launcher.modSwitch({ folder: e.mine.folder, on: !e.mine.on })) }), `${where}${e.key}`), { role: 'switch', 'aria-checked': e.mine.on, 'aria-label': `${e.name} in your zoo` });
const lost = (e) => e.mine?.needs.find((n) => !mods.list.some((x) => x.id === n || x.folder === n));

screens.mods = () => {
  // (read again each time: the game may be new, or the folder changed)
  launcher.mods().then((r) => { const was = JSON.stringify(mods); mods = r; if (screen === 'mods' && was !== JSON.stringify(r)) drawMods(); });
  modsMoved();
  if (!online || online.error) getOnline();
  const tab = (on, text) => attr(keyed(el('button.word', { onclick: () => { finding = on; showing = 'all'; asking = false; drawMods(); } }, text), `tab${on}`), { 'aria-pressed': on === finding });
  return el('section.place.mods', {}, split('home_day', 'home_night'),
    el('div.head', {}, el('h1', {}, 'Mods'), el('div.pick1', {}, tab(true, 'All mods'), tab(false, 'Your mods')),
      attr(el('input.search', { type: 'search', value: search, placeholder: 'Search', oninput: (e) => { search = e.target.value; drawMods(); } }), { 'aria-label': 'Search mods', spellcheck: 'false' }),
      el('button.small', { onclick: () => modWork(() => launcher.modAdd()).then(added) }, 'Add a mod'), el('button.small', { onclick: () => launcher.show('mods') }, 'Open folder')),
    el('div.inner', {}, ...(mods ? modParts() : [])));
};
const added = (r) => { if (r?.added) { chosen = r.added.toLowerCase(); search = ''; showing = 'all'; show('mods'); } };
let shown = '';
function drawMods(at = document.activeElement?.dataset?.key) {
  const inner = document.querySelector('.mods .inner');
  if (!inner || !mods) return;
  const top = inner.querySelector('.modlist')?.scrollTop || 0, read = inner.querySelector('.details .scroll')?.scrollTop || 0, was = shown;
  inner.replaceChildren(...modParts());
  shown = chosen;
  inner.querySelector('.modlist').scrollTop = top;
  if (was === chosen && inner.querySelector('.details .scroll')) inner.querySelector('.details .scroll').scrollTop = read;
  if (at) [...document.querySelectorAll('.mods [data-key]')].find((b) => b.dataset.key === at)?.focus({ preventScroll: true });
}
// (a mod coming down: only its bars and figures change, so nothing is pulled
// from under a click or a slider)
const pctOf = (g) => (g?.total ? Math.min(100, Math.round((g.done / g.total) * 100)) : 0);
function modsTick() {
  const g = now.getting, bar = document.querySelector('.details .progress i'), line = document.querySelector('.details .count'), fill = document.querySelector('.tile .fill');
  if (bar) { bar.style.width = `${pctOf(g)}%`; line.textContent = g.total ? ofSize(g.done, g.total) : 'Starting'; }
  if (fill) { fill.style.width = `${pctOf(g)}%`; fill.parentNode.querySelector('.label span').textContent = `Downloading ${pctOf(g)}%`; }
}
function tile(e) {
  const pct = e.busy ? pctOf(now.getting) : 0;
  const says = e.busy ? `Downloading ${pct}%` : e.update ? 'Update' : e.some ? 'Partly installed' : e.here ? (e.mine.on ? 'Installed, on' : 'Installed') : `Not installed, ${size(e.size)}`;
  const t = attr(keyed(el(`button.tile${e.here ? '.here' : ''}${e.update ? '.new' : ''}`, { onclick: () => { chosen = e.key; asking = false; drawMods(); } }, face(e),
    icon(e.here && !e.update ? 'tick' : 'down', 'i.mark'), el('span.label', {}, el('b', {}, e.name), el('span', {}, says))), `tile${e.key}`), { 'aria-pressed': e.key === chosen, title: e.name });
  if (e.busy) { const bar = el('i.fill', {}); bar.style.width = `${pct}%`; t.append(bar); }
  return t;
}
function row(e) {
  const need = lost(e), sub = need ? [`Needs ${need}, which you don't have`] : [e.mine.bundled ? 'Comes with the game' : e.author ? `by ${e.author}` : '', e.version ? `Version ${e.version}` : ''].filter(Boolean);
  return el(`div.mod${e.key === chosen ? '.now' : ''}${e.mine.on ? '' : '.off'}`, {}, attr(keyed(el('button.pick', { onclick: () => { chosen = e.key; asking = false; drawMods(); } }, face(e), el('span.words2', {}, el('b', {}, e.name), el(`span${need ? '.bad' : ''}`, {}, sub.join(', ')))), `row${e.key}`), { 'aria-pressed': e.key === chosen }),
    e.update ? keyed(el('button.small.go', { disabled: !canGet(), onclick: () => get(e, e.net.parts.find((p) => old(e, p))) }, 'Update'), `up${e.key}`) : weight(e), flipMod(e, 'sw'));
}
function modParts() {
  const every = everyMod(), want = search.trim().toLowerCase(), pool = finding ? every : every.filter((e) => e.here);
  const kinds = finding ? [['all', 'All', () => true], ['here', 'Installed', (e) => e.here], ['not', 'Not installed', (e) => !e.here]] : [['all', 'All', () => true], ['on', 'On', (e) => e.mine.on], ['off', 'Off', (e) => !e.mine.on]];
  if (pool.some((e) => e.update)) kinds.push(['new', 'Updates', (e) => e.update]);
  if (!kinds.some(([k]) => k === showing)) showing = 'all';
  const rows = pool.filter(kinds.find(([k]) => k === showing)[2]).filter((e) => !want || `${e.name}\n${e.author}\n${e.about}`.toLowerCase().includes(want));
  if (!rows.some((e) => e.key === chosen)) { chosen = rows[0]?.key || ''; asking = false; }
  document.querySelectorAll('.mods .word').forEach((b) => b.setAttribute('aria-pressed', b.dataset.key === `tab${finding}`));
  const pills = el('div.pills', {}, el('div.pick1', {}, ...kinds.map(([k, name, is]) => attr(keyed(el('button.pill', { onclick: () => { showing = k; drawMods(); } }, name, el('i', {}, String(pool.filter(is).length))), `pill${k}`), { 'aria-pressed': k === showing }))),
    now.apps.game.open ? el('span', {}, 'Close Zoo Tycoon to change mods.') : null);
  const list = el(`div.modlist${finding ? '.grid' : ''}`, {}, ...rows.map(finding ? tile : row));
  if (!rows.length) list.append(el('p.empty', {}, want ? `Nothing called "${search.trim()}".` : finding && showing === 'not' && online?.mods?.length ? 'You have every mod there is.' : finding && showing === 'not' ? (online ? "The online mods aren't here yet." : 'Getting the list') : showing === 'on' && pool.length ? 'None of your mods are on.' : showing === 'off' && pool.length ? 'All of your mods are on.' : 'No mods yet. Drop one here, or press Add a mod.'));
  // (why the online ones aren't there, under the ones that are)
  const why = finding && (!online || online.error) ? el('div.why', {}, el('span', {}, online?.error || 'Getting the online mods'), online?.error ? link('Look again', getOnline) : null) : null;
  const e = rows.find((x) => x.key === chosen);
  return [el('div.panel.box', {}, pills, list, why), e ? details(e) : el('div.panel.side', {}, el('p.empty', {}, 'Mods add animals, buildings, maps and new looks to your zoo. Each one can be switched on and off.'))];
}
let asked = 0;
async function getOnline() {
  if (held) return;
  const mine = ++asked;
  if (online?.error) { online = null; if (screen === 'mods') drawMods(); }
  const r = await launcher.modFind();
  if (mine === asked) { online = r; if (screen === 'mods') drawMods(); }
}

function details(e) {
  const m = e.mine, locked = now.apps.game.open, needs = (m?.needs || []).map((n) => mods.list.find((x) => x.id === n || x.folder === n)?.name || n);
  const facts = [e.version ? `Version ${e.version}` : '', e.here ? '' : size(e.size)].filter(Boolean).join(', ');
  const parts = e.net?.parts || [], one = parts.length === 1;
  const state = e.busy ? el('div.do', {}, attr(el('div.progress', {}, (() => { const i = el('i', {}); i.style.width = `${pctOf(now.getting)}%`; return i; })()), { role: 'progressbar', 'aria-label': `Downloading ${e.name}` }), el('div.row', {}, el('span.count', {}, now.getting.total ? ofSize(now.getting.done, now.getting.total) : 'Starting'), keyed(link('Cancel', () => launcher.modStop()), 'stop')))
    : !e.here ? (one ? el('div.do', {}, keyed(el('button.main', { disabled: !canGet(), onclick: () => get(e, parts[0]) }, icon('down', 'i'), 'Download'), 'get')) : null)
      : el('div.do', {}, el('div.use', {}, el('span', {}, m.on ? 'In your zoo' : 'Not in your zoo'), flipMod(e, 'use')), e.update && one ? keyed(el('button.main', { disabled: !canGet(), onclick: () => get(e, parts[0]) }, `Update to ${e.net.version}`), 'get') : null);
  return el('div.panel.side.details', {}, face(e), el('h2', {}, e.name), el('p.by', {}, e.author ? `by ${e.author}` : '', e.author && facts ? el('br', {}) : null, facts, m && facts ? ', ' : null, m ? weight(e) : null), state,
    keyed(attr(el('div.scroll', {}, e.about ? el('p', {}, e.about) : null, needs.length ? el('h3', {}, 'Needs') : null, needs.length ? el('p', {}, needs.join(', ')) : null,
      ...(parts.length > 1 ? [el('h3', {}, 'Parts'), ...parts.map((p) => { const v = partOf(e, p); return el('div.setting', {}, el('span', {}, `${p.name || p.id}, ${size(p.size || 0)}`), v && !(old(e, p) && !e.apart) ? el('span.got', {}, 'Installed') : keyed(el('button.small.go', { disabled: !canGet(), onclick: () => get(e, p) }, v ? 'Update' : 'Download'), `get${p.id}`)); })] : []),
      ...(m?.settings.length ? [el('h3', {}, 'Settings'), ...m.settings.map((s) => setting(m, s, locked))] : []), e.net?.notice ? el('p.soft', {}, e.net.notice) : null,
      e.apart && e.later ? el('p.soft', {}, `Version ${e.net.version} is online. You added this copy yourself, so remove it first to download the new one.`) : null), { tabindex: 0 }), 'about'),
    !m || m.bundled ? null : asking ? el('div.ask-remove', {}, el('p', {}, `Remove ${e.name}? It goes to the Recycle Bin.${m.on ? ' Zoos that use it may lose things.' : ''}`),
      el('div.row', {}, keyed(el('button.small', { onclick: () => { asking = false; modWork(() => launcher.modRemove(m.folder)).then(() => { faces.delete(e.key); sizes.delete(e.key); }); } }, 'Remove'), 'gone'), keyed(el('button.small', { onclick: () => { asking = false; drawMods('remove'); } }, 'Keep'), 'keep')))
      : keyed(el('button.link.remove', { disabled: locked, onclick: () => { asking = true; drawMods('keep'); } }, 'Remove'), 'remove'));
}
// A mod's own settings, as the game shows them: a switch, a choice, a slider
function setting(m, s, locked) {
  const set = (value) => modWork(() => launcher.modSet({ folder: m.folder, name: s.name, value })), key = `${m.folder}/${s.name}`;
  let c;
  if (s.type === 'toggle') c = attr(el('button.switch', { disabled: locked, onclick: () => set(s.value ? 0 : 1) }), { role: 'switch', 'aria-checked': !!s.value });
  else if (s.type === 'choice') c = el('select', { disabled: locked, onchange: (e) => set(+e.target.value) }, ...s.choices.map((t, i) => el('option', { value: i, selected: i === s.value }, t)));
  else c = el('input', { type: 'range', min: s.min, max: s.max, step: (s.max - s.min) / 100 || 1, value: s.value, disabled: locked, onchange: (e) => set(+e.target.value) });
  if (s.type === 'slider') c.value = s.value;
  return el('div.setting', { title: s.about }, el('span', {}, s.label), attr(keyed(c, key), { 'aria-label': s.label }));
}
addEventListener('dragover', (e) => e.preventDefault());
addEventListener('drop', (e) => {
  e.preventDefault();
  const file = e.dataTransfer.files[0];
  if (file && screen === 'mods' && !now.apps.game.open) modWork(() => launcher.modDrop(file)).then(added);
});

// ---- Settings
let removing = '';
// What they show that can change by itself (not how far a download is, which
// would pull a button from under a click)
const settingsKey = () => JSON.stringify([now.apps, now.updates.looking, now.updates.trouble, now.updates.job?.id, Object.values(now.updates.offers).map((o) => [o?.version, o?.waiting]), now.zooTycoon, now.modsFolder, now.config]);
function drawSettings(at = document.activeElement?.dataset?.key) {
  show('settings');
  if (at) [...document.querySelectorAll('.settings [data-key]')].find((b) => b.dataset.key === at)?.focus({ preventScroll: true });
}
screens.settings = () => {
  const c = now.config, u = now.updates, busy = !!u.job && u.job.id !== 'launcher'; // (the launcher's own makes way)
  // (each leaves the keyboard where it was)
  const again = (fn, then) => (e) => { const at = then || e.currentTarget.dataset.key; return act(async () => { const r = await fn(); if (r?.apps) { now = r; if (screen === 'settings') drawSettings(at); } return r; })(e); };
  const row = (label, about, ...controls) => el('div.set', {}, el('div.named', {}, el('b', {}, label), el('span', { title: about }, about)), ...controls);
  const box = (title, ...rows) => el('div.panel.card', {}, el('h2', {}, title), ...rows);
  const small = (text, key, fn, off, then) => keyed(el('button.small', { onclick: again(fn, then), disabled: !!off }, text), key);
  const flip = (name, label) => attr(keyed(el('button.switch', { onclick: again(() => launcher.setting({ name, value: !c[name] })) }), name), { role: 'switch', 'aria-checked': c[name], 'aria-label': label });
  const pick = (name, label, ...choices) => attr(el('div.pick1', {}, ...choices.map(([value, text]) => attr(keyed(el('button', { onclick: again(() => launcher.setting({ name, value })) }, text), `${name}${value}`), { 'aria-pressed': c[name] === value }))), { role: 'group', 'aria-label': label });
  const waits = ['game', 'lab', 'launcher'].filter((id) => u.offers[id]?.waiting), called = { ...NAME, launcher: 'Launcher' };
  const looked = u.looking ? 'Looking now' : u.trouble === 'offline' ? "Couldn't look. No internet." : u.trouble ? 'Nothing to download yet.' : waits.length ? `${waits.map((id) => `${called[id]} ${u.offers[id].waiting}`).join(waits.length > 2 ? ', ' : ' and ')} ${waits.length > 1 ? 'are' : 'is'} out.` : u.looked ? (now.apps.game.here || now.apps.lab.here ? 'You have the latest.' : 'Ready to download.') : 'Not looked yet.';
  const program = (id) => {
    const a = now.apps[id], page = id === 'lab' ? 'lab' : 'home', fetch = async () => { const r = await launcher.install(id); show(page); return r; };
    if (removing === id) return row(`Remove ${NAME[id]}?`, id === 'lab' ? 'Your mods and settings stay. Lab scripts and names you added go to the Recycle Bin.' : 'Your zoos and settings stay.', small('Remove', `gone${id}`, () => { removing = ''; return launcher.remove(id); }, busy || a.open), small('Keep', `keep${id}`, () => { removing = ''; return launcher.state(); }, false, `remove${id}`));
    return row(NAME[id], a.open ? 'Open now' : a.here ? `Version ${a.version || 'unknown'}` : 'Not installed', ...(a.here ? [small('Shortcut', `shortcut${id}`, async () => { const r = await launcher.shortcut(id); if (!r.error) note('A shortcut is on your desktop.', true); return r; }),
      small('Repair', `repair${id}`, fetch, busy || a.open || !u.offers[id]), a.ours ? small('Remove', `remove${id}`, () => { removing = id; return launcher.state(); }, busy || a.open, `keep${id}`) : null] : [small('Download', `get${id}`, fetch, busy || !u.offers[id])]));
  };
  return el('section.settings', {}, el('h1', {}, 'Settings'),
    el('div.cards', {},
      box('Updates',
        row('Look for updates', 'When the launcher opens', flip('check', 'Look for updates')),
        row('Install them by itself', c.auto ? 'They go in without asking' : 'You press Update', flip('auto', 'Install updates by itself')),
        row('Check now', looked, small('Check', 'look', launcher.look, u.looking || !!u.job)),
        row('Earlier versions', 'Every release, on GitHub', small('Open', 'earlier', async () => { await launcher.page('releases'); return null; }))),
      box('The launcher',
        row('Minimize to', c.tray ? 'An icon beside the clock' : 'The taskbar', pick('tray', 'Minimize to', [false, 'Taskbar'], [true, 'Tray'])),
        row('When you play', c.stay ? 'It minimizes, ready for later' : 'It closes, to save memory', pick('stay', 'When you play', [false, 'Close'], [true, 'Minimize'])))),
    el('div.cards', {},
      box('Programs', program('game'), program('lab')),
      box('Folders',
        row('Your Zoo Tycoon', now.zooTycoon || 'Not found', small('Change', 'find', launcher.find)),
        row('Programs', c.library, small('Change', 'library', launcher.library, !!u.job)),
        row('Mods', now.modsFolder, small('Open', 'openmods', () => launcher.show('mods')), small('Change', 'modfolder', async () => { const r = await launcher.modFolder(); if (r?.error) return r; mods = r; return launcher.state(); }, now.apps.game.open)),
        row('Saved zoos', now.saves, small('Open', 'opensaves', () => launcher.show('saves'))))));
};
