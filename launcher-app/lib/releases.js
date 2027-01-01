// What was new in each version: the releases' own notes from GitHub, kept so
// they can be read with no internet. The newest signed list has the newest
// one's too. (Text only: renderer/pages.js draws it, never as HTML)
'use strict';
const fs = require('fs');
const path = require('path');
const ASK = 'https://api.github.com/repos/AlexC1991/zt1-engine/releases?per_page=50';
const clean = (r) => ({ version: String(r.version).slice(0, 20), name: String(r.name || '').slice(0, 80), date: String(r.date || '').slice(0, 10), notes: String(r.notes || '').slice(0, 100000) });

class Releases {
  constructor({ dataDir, fetch: get = fetch }) {
    Object.assign(this, { get, last: 0, all: [], file: path.join(dataDir, 'launcher', 'releases.json') });
    try { this.all = JSON.parse(fs.readFileSync(this.file, 'utf8')).map(clean); } catch { /* none yet */ }
  }
  // newest: the signed list, whose version may not be on GitHub yet
  async list(newest) {
    if (Date.now() - this.last > 10 * 60000) {
      try {
        const r = await this.get(ASK, { headers: { 'User-Agent': 'ZT1-Launcher', Accept: 'application/vnd.github+json' }, signal: AbortSignal.timeout(12000) });
        if (r.status === 200) {
          this.all = (await r.json()).filter((x) => !x.draft && !x.prerelease && /^v\d+(\.\d+){2,3}$/.test(x.tag_name)).map((x) => clean({ version: x.tag_name.slice(1), name: x.name, date: x.published_at, notes: x.body }));
          this.last = Date.now();
          fs.mkdirSync(path.dirname(this.file), { recursive: true }); fs.writeFileSync(this.file, JSON.stringify(this.all));
        }
      } catch { /* the ones kept */ }
    }
    const out = [...this.all];
    if (newest?.notes && !out.some((r) => r.version === newest.version)) out.unshift(clean({ version: newest.version, name: newest.name, date: newest.date, notes: newest.notes }));
    return out;
  }
}
module.exports = { Releases };
