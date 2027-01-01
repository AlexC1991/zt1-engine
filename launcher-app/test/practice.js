// With --try and --feed: a stand-in for the online mod list, from the feed's
// mods.json and mods/<folder>, so the Mods page can be tried without the server
'use strict';
const fs = require('fs');
const path = require('path');
module.exports = (feed) => {
  const file = path.join(feed, 'mods.json');
  if (!fs.existsSync(file)) return null;
  const list = () => JSON.parse(fs.readFileSync(file, 'utf8')).mods;
  return {
    list,
    async get(v, { say, stopper, to, done }) {
      const m = list().find((x) => x.id === v?.mod), p = m?.parts.find((x) => x.id === v?.part);
      if (!p) return { error: "It isn't in the list." };
      let stopped = false;
      stopper(() => { stopped = true; });
      for (let i = 0; i <= 20 && !stopped; i++) { say({ mod: m.id, part: p.id, name: m.name, done: (p.size * i) / 20, total: p.size }); await new Promise((r) => setTimeout(r, 120)); }
      say(null);
      if (stopped) return { error: 'Stopped.' };
      const dir = path.join(to, m.folder), about = path.join(dir, 'mod.json');
      fs.cpSync(path.join(feed, 'mods', m.folder), dir, { recursive: true });
      const j = JSON.parse(fs.readFileSync(about, 'utf8')); j.version = m.version; fs.writeFileSync(about, JSON.stringify(j, null, 2));
      fs.mkdirSync(path.join(dir, '.modrepo'), { recursive: true });
      fs.writeFileSync(path.join(dir, '.modrepo', `${p.id}.json`), JSON.stringify({ version: m.version }));
      return done();
    },
  };
};
