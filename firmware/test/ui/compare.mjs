// OPEN MPK4: checks that the firmware UI (frames.js from the host harness) and the screen lab's renderer draw the
// same pixels. Replays every shot's model sequence through the lab's UI RENDERER section. Exit 1 on any difference.
// Usage: node compare.mjs <frames.js> <screen-lab index.html>
import { readFileSync } from 'node:fs';
const [framesPath, labPath] = process.argv.slice(2);
const lab = readFileSync(labPath, 'utf8');
const code = lab.slice(lab.indexOf('// ================================================================ UI RENDERER (begin)'),
                       lab.indexOf('// ================================================================ UI RENDERER (end)'));
const R = new Function(`${code}; return { uiInit, uiFrame, fb, W, H };`)();
const window = {};
new Function('window', readFileSync(framesPath, 'utf8'))(window);
let bad = 0;
for (const f of window.C_FRAMES) {
  R.uiInit();
  for (const [now, M] of f.seq) R.uiFrame(M, now);
  const c = Buffer.from(f.rgb565, 'base64');
  let n = 0, first = -1;
  for (let i = 0; i < R.W * R.H; i++) if (c.readUInt16LE(2 * i) !== R.fb[i]) { n++; if (first < 0) first = i; }
  if (n) { bad++; console.log(`${f.name}: ${n} pixels differ (first at x ${first % R.W}, y ${Math.floor(first / R.W)})`); }
}
console.log(`${window.C_FRAMES.length} shots compared, ${bad ? bad + ' differ' : 'all identical'} (C vs screen lab)`);
process.exit(bad ? 1 : 0);
