// zoo.ini, read and written as the engine does (src/Settings.cpp): a key's
// line replaced, or added at the end of its section, every other line kept.
'use strict';
const lower = (s) => s.trim().toLowerCase();

function get(text, section, key, fallback = '') {
  let here = false;
  for (const line of text.split(/\r?\n/)) {
    const t = line.trim();
    if (t.startsWith('[')) { here = lower(t) === `[${lower(section)}]`; continue; }
    const eq = t.indexOf('=');
    if (here && eq > 0 && lower(t.slice(0, eq)) === lower(key)) return t.slice(eq + 1).trim() || fallback;
  }
  return fallback;
}

function set(text, section, key, value) {
  const lines = text.split(/\r?\n/);
  while (lines.length && !lines[lines.length - 1].trim()) lines.pop();
  let start = -1, end = lines.length;
  for (let i = 0; i < lines.length; i++) {
    const t = lines[i].trim();
    if (t.startsWith('[')) {
      if (start >= 0) { end = i; break; }
      if (lower(t) === `[${lower(section)}]`) start = i;
    } else if (start >= 0) {
      const eq = t.indexOf('=');
      if (eq > 0 && lower(t.slice(0, eq)) === lower(key)) {
        lines[i] = `${key}=${value}`;
        return lines.join('\r\n') + '\r\n';
      }
    }
  }
  if (start < 0) {
    if (lines.length) lines.push('');
    lines.push(`[${section}]`, `${key}=${value}`);
  } else {
    while (end > start + 1 && !lines[end - 1].trim()) end--;
    lines.splice(end, 0, `${key}=${value}`);
  }
  return lines.join('\r\n') + '\r\n';
}
module.exports = { get, set };
