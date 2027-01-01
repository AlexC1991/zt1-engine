// The project's stars on GitHub, asked for when the launcher opens, every ten
// minutes, and when it comes back to the front (somebody may just have given
// one). Public, and nothing about the player is sent. CodeRook shows no count.
'use strict';
const fs = require('fs');
const path = require('path');
const ASK = 'https://api.github.com/repos/AlexC1991/zt1-engine';

class Stars {
  constructor({ dataDir, changed = () => {}, fetch: get = fetch }) {
    Object.assign(this, { changed, get, last: 0, file: path.join(dataDir, 'launcher', 'stars.json') });
    try { this.count = Number(JSON.parse(fs.readFileSync(this.file, 'utf8')).count) || 0; } catch { this.count = 0; }
  }
  async look(apart = 60000) {
    if (Date.now() - this.last < apart) return; // (GitHub answers sixty an hour)
    this.last = Date.now();
    try {
      const r = await this.get(ASK, { headers: { 'User-Agent': 'ZT1-Launcher', Accept: 'application/vnd.github+json' }, signal: AbortSignal.timeout(15000) });
      const n = r.status === 200 ? (await r.json()).stargazers_count : NaN;
      if (!Number.isSafeInteger(n) || n < 0 || n === this.count) return;
      this.count = n; this.changed();
      fs.mkdirSync(path.dirname(this.file), { recursive: true }); fs.writeFileSync(this.file, JSON.stringify({ count: n }));
    } catch { /* the last one known stays */ }
  }
}
module.exports = { Stars };
