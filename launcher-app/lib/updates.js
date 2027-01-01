// What's being downloaded or put in, one thing at a time, and what the
// launcher says about it. packages.js does the work.
'use strict';
const fs = require('fs');
const path = require('path');
const { Trouble, OFFLINE, newer, openList } = require('./packages');

class Updates {
  // app(id): { exe, version, ours }; changed(): something to draw again
  constructor({ packages, dataDir, app, version, config, changed = () => {} }) {
    Object.assign(this, { packages, app, version, config, changed, looking: false, looked: 0, trouble: '', job: null, errors: {}, done: null, stop: null, asking: null, setup: '' });
    this.file = path.join(dataDir, 'launcher', 'list.json');
    // (the last list, so What's new can be read with no internet)
    try { packages.list = { ...openList(fs.readFileSync(this.file, 'utf8'), packages.key), base: packages.sources[0] }; this.old = true; } catch { /* none yet */ }
  }
  get list() { return this.packages.list; }
  waiting(id) {
    const p = this.list?.packages?.[id];
    if (!p) return '';
    if (id === 'launcher') return newer(p.version, this.version) ? p.version : '';
    const a = this.app(id);
    return a.exe && (!a.version || newer(p.version, a.version)) ? p.version : '';
  }
  state() {
    const offer = (id) => { const p = this.list?.packages?.[id]; return p ? { version: p.version, size: p.size, space: p.size + p.unpacked, waiting: this.waiting(id), part: this.packages.part(id) } : null; };
    return {
      looking: this.looking, looked: this.looked, trouble: this.trouble, job: this.job, errors: this.errors, done: this.done, notes: this.list?.notes || '', release: this.list?.version || '',
      offers: { game: offer('game'), lab: offer('lab'), launcher: offer('launcher') },
    };
  }
  // The newest list. Asked for twice, it's the same asking
  fetch() {
    return (this.asking ||= (async () => {
      this.looking = true; this.trouble = ''; this.changed();
      try {
        await this.packages.look();
        this.old = false; this.looked = Date.now();
        try { fs.mkdirSync(path.dirname(this.file), { recursive: true }); fs.writeFileSync(this.file, this.list.raw); } catch { /* only for reading later */ }
        this.ready();
        if (!this.waiting('launcher')) { this.setup = ''; this.packages.drop('launcher'); } // (its setup, once it's in)
      } catch (e) { this.trouble = e.kind || 'offline'; }
      this.looking = false; this.asking = null; this.changed();
    })());
  }
  // The launcher's setup that came down, unless there's a newer one or it's gone
  ready() { if (this.setup && (path.basename(this.setup) !== this.list?.packages?.launcher?.file || !fs.existsSync(this.setup))) this.setup = ''; return this.setup; }
  async look() {
    if (this.job) return;
    await this.fetch();
    if (this.trouble) return;
    if (!this.job) this.errors = {};
    await this.rest();
  }
  // What goes in by itself: a new launcher comes down, and goes in when it's
  // restarted; the others only when the player said so, never a first install.
  // One the player paused stops it, and one that didn't go in waits for the
  // next look
  async rest() {
    if (this.waiting('launcher') && !this.ready() && !this.errors.launcher && await this.install('launcher') === 'paused') return;
    if (this.config.all.auto) for (const id of ['game', 'lab']) if (this.waiting(id) && !this.errors[id] && await this.install(id) === 'paused') return;
  }
  // What the player asked for. It goes before the launcher's own download,
  // which carries on after it; another program's is waited for
  blocked(id) { return this.job && this.job.id !== 'launcher' && this.job.id !== id ? `Wait for ${{ game: 'Zoo Tycoon', lab: 'the ZT1 Lab' }[this.job.id]} to finish first.` : ''; }
  async get(id) {
    if (this.job?.id === 'launcher') { this.pause(); await this.over('launcher'); }
    if (this.job) return;
    if (await this.install(id) !== 'paused') await this.rest();
  }
  async getLauncher() { await this.over('launcher'); if (!this.ready()) await this.install('launcher'); return this.ready(); }
  async over(id) { while (this.job?.id === id) await new Promise((r) => setTimeout(r, 50)); }
  // 'done', 'failed' or 'paused' ('' when there's something else on)
  async install(id) {
    if (this.job) return '';
    delete this.errors[id]; if (id !== 'launcher') this.done = null;
    const was = this.app(id).version, p = this.list?.packages?.[id], stop = this.stop = new AbortController();
    let how = 'done';
    this.job = { id, step: 'downloading', done: this.packages.part(id), total: p?.size || 0, rate: 0 };
    this.changed();
    try {
      // (a list from last time, or from hours ago, can name a file that's gone)
      if (!this.list || this.old || Date.now() - this.looked > 3600000) {
        await Promise.race([this.fetch(), new Promise((ok) => stop.signal.addEventListener('abort', ok))]);
        if (stop.signal.aborted) throw new Trouble('Paused.', 'paused');
        if (this.trouble) throw new Trouble(OFFLINE, 'offline');
        this.job = { ...this.job, done: this.packages.part(id), total: this.list.packages[id]?.size || 0 };
      }
      const got = await this.packages.install(id, (s) => { this.job = { ...this.job, ...s }; this.changed(); }, stop.signal);
      if (id === 'launcher') this.setup = got; else this.done = { id, version: got, updated: !!was && was !== got, again: was === got };
    } catch (e) {
      how = e.kind === 'paused' ? 'paused' : 'failed';
      if (how === 'failed') { this.errors[id] = e instanceof Trouble ? e.message : "It couldn't be put in place."; this.old = true; }
    }
    this.job = null; this.stop = null; this.changed();
    return how;
  }
  // Pausing keeps what has come so far; it carries on from there, later too
  pause() { if (this.job?.step === 'downloading') this.stop?.abort(); }
  async cancel(id) {
    if (this.job && this.job.id === id) { if (this.job.step !== 'downloading') return; this.stop.abort(); await this.over(id); }
    this.packages.drop(id); this.changed();
  }
}
module.exports = { Updates };
