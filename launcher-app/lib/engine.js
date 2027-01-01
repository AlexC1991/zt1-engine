// What the launcher asks the game itself to do, without its window: bring a
// mod in (--import-mod) and the online mod list (--mod-repo). The game has
// the checks and its own key; the launcher only shows what it answers.
'use strict';
const fs = require('fs');
const { spawn } = require('child_process');

// Whether this copy has a command: one that doesn't would open the game
const seen = new Map();
function knows(exe, command) {
  try {
    const key = `${exe}|${fs.statSync(exe).mtimeMs}|${command}`;
    if (!seen.has(key)) seen.set(key, fs.readFileSync(exe).includes(Buffer.from(command)));
    return seen.get(key);
  } catch { return false; }
}
// Its answers, a line of JSON each; the last is what came of it
function ask(exe, args, { env, signal, each = () => {} } = {}) {
  return new Promise((done) => {
    let rest = '', last = null;
    const child = spawn(exe, args, { windowsHide: true, stdio: ['ignore', 'pipe', 'ignore'], env: { ...process.env, ELECTRON_RUN_AS_NODE: undefined, SDL_AUDIODRIVER: 'dummy', ...env }, signal });
    const line = (l) => { if (l.startsWith('{')) try { last = JSON.parse(l); each(last); } catch { /* not ours */ } };
    child.stdout.setEncoding('utf8').on('data', (t) => { const lines = (rest + t).split(/\r?\n/); rest = lines.pop(); lines.forEach(line); });
    child.on('error', () => done(null));
    child.on('close', () => { line(rest); done(last); });
  });
}
module.exports = { knows, ask };
