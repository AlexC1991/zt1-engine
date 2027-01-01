// switches.json and starter-zoo.ini, made from the game's own source
// (src/Features.hpp, src/Paths.cpp): run again when either changes.
'use strict';
const fs = require('fs');
const path = require('path');
const src = path.join(__dirname, '..', '..', 'src');

function fromSource() {
  const features = fs.readFileSync(path.join(src, 'Features.hpp'), 'utf8');
  const values = Object.fromEntries([...features.matchAll(/^inline bool (\w+) = (true|false);/gm)].map((m) => [m[1], m[2] === 'true']));
  const switches = {};
  for (const m of features.slice(features.indexOf('&all()')).matchAll(/\{"(\w+)",\s*"(?:[^"\\]|\\.)*",\s*&(\w+)\}/g)) switches[m[1]] = values[m[2]];
  const paths = fs.readFileSync(path.join(src, 'Paths.cpp'), 'utf8');
  const at = paths.indexOf('kDefaultZooIni =');
  const starter = [...paths.slice(at, paths.indexOf(';\n', paths.indexOf('msaa=0', at)) + 1 || undefined).split(/msaa=0\\r\\n"/)[0].concat('msaa=0\\r\\n"').matchAll(/"((?:[^"\\]|\\.)*)"/g)]
    .map((m) => m[1]).join('').replace(/\\r/g, '').replace(/\\n/g, '\n');
  return { switches, starter };
}
module.exports = { fromSource };
if (require.main === module) {
  const { switches, starter } = fromSource();
  fs.writeFileSync(path.join(__dirname, 'switches.json'), JSON.stringify(switches, null, 2) + '\n');
  fs.writeFileSync(path.join(__dirname, 'starter-zoo.ini'), starter);
  console.log(`${Object.keys(switches).length} switches; starter zoo.ini ${starter.split('\n').length} lines`);
}
