// The 0.2.0 / 0.4.0 picture's reference grids (feedback, fuel, mix, swell, trash, fbFreq, dropout, crackle, sag),
// written by the site's renderer (public/js/arsonist/cabin-fx.js) and read by CabinTests:
//   node Arsonist/Tests/golden-fx/make.mjs <site checkout>          writes cabin-fx-*.json beside this file
//   node Arsonist/Tests/golden-fx/make.mjs <site checkout> --wide file.bin [count]
//                                                                    also dumps `count` random fx states (the states are
//                                                                    CabinTests --wide's, same generator) as raw grids
// A grid is glyph (8480 bytes), ink rgb, backing rgb, base64 in the json. -1 telemetry = idle preview.
import { writeFileSync } from 'node:fs';
import { resolve, dirname, join } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const site = process.argv[2];
if (!site) { console.error('usage: node make.mjs <site checkout> [--wide file.bin [count]]'); process.exit(2); }
const { createFxCabin } = await import(pathToFileURL(resolve(site, 'public/js/arsonist/cabin-fx.js')).href);
const here = dirname(fileURLToPath(import.meta.url)), cabin = createFxCabin();
const fxOf = (s) => {
  const fx = { feedback: s.feedback, fuel: s.fuel, mix: s.mix, trash: s.trash };
  if (s.swell >= 0) fx.swell = s.swell;
  if (s.fbFreq >= 0) fx.fbFreq = s.fbFreq;
  if (s.dropout >= 0) fx.dropout = s.dropout;
  if (s.crackle >= 0) fx.crackle = s.crackle;
  if (s.sag >= 0) fx.sag = s.sag;
  return fx;
};
const render = (s) => cabin.frame(s.drive, s.tone, s.output_db, s.env, s.hit, s.t, fxOf(s));

// drive, tone, output dB, env, hit, t, feedback, fuel, mix, swell, trash, fbFreq, dropout, crackle, sag
const states = {
  feedback: [0.6, 0.5, 0, 0.35, 0.2, 3.75, 1, 0, 1, -1, 0, -1, -1, -1, -1],
  fuel: [0.6, 0.5, 0, 0.35, 0.2, 3.75, 0, 1, 1, -1, 0, -1, -1, -1, -1],
  'mix-half': [0.6, 0.5, 0, 0.35, 0.2, 3.75, 0, 0, 0.5, -1, 0, -1, -1, -1, -1],
  combined: [0.6, 0.5, 0, 0.35, 0.2, 3.75, 0.7, 0.7, 1, -1, 0, -1, -1, -1, -1],
  swell: [0.9, 0.2, -6, 0.6, 0.5, 9.3, 1, 0.4, 0.6, 0.8, 0, 0.65, -1, -1, -1],
  late: [0.45, 0.8, 6, 0.1, 0, 71.3, 0.5, 1, 0.85, 0.25, 0, 0.35, -1, -1, -1],
  'trash-idle': [0.55, 0.5, 0, 0.35, 0.2, 3.75, 0, 0, 1, -1, 0.8, -1, -1, -1, -1],
  'trash-live': [0.65, 0.55, 0, 0.4, 0.25, 6.2, 0.85, 0.4, 1, 0.9, 1.0, 0.72, 0.75, 0.85, 0.65],
};
for (const [name, v] of Object.entries(states)) {
  const s = {
    name: 'fx-' + name, drive: v[0], tone: v[1], output_db: v[2], env: v[3], hit: v[4], t: v[5],
    feedback: v[6], fuel: v[7], mix: v[8], swell: v[9],
    trash: v[10], fbFreq: v[11], dropout: v[12], crackle: v[13], sag: v[14],
  };
  const g = render(s), b64 = (a) => Buffer.from(a).toString('base64');
  writeFileSync(join(here, `cabin-fx-${name}.json`), JSON.stringify({ ...s, glyph: b64(g.glyph), ink: b64(g.ink), bg: b64(g.bg) }) + '\n');
  console.log('wrote', `cabin-fx-${name}.json`);
}

const wide = process.argv.indexOf('--wide');
if (wide > 0) {
  // the same 32-bit generator as CabinTests --wide
  let seed = 20261210;
  const rnd = () => (seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0) / 4294967296;
  const count = +(process.argv[wide + 2] || 300), parts = [];
  for (let k = 0; k < count; ++k) {
    const s = {
      drive: rnd(), tone: rnd(), output_db: -24 + 36 * rnd(), env: rnd(), hit: rnd(), t: 40 * rnd(),
      feedback: rnd(), fuel: rnd(), mix: rnd(), swell: rnd(),
      trash: rnd(), fbFreq: rnd(), dropout: rnd(), crackle: rnd(), sag: rnd(),
    };
    const kind = k % 6; // idle, mix=1, no feedback, no fuel, no trash, all live
    if (kind === 0) { s.swell = -1; s.fbFreq = -1; s.dropout = -1; s.crackle = -1; s.sag = -1; }
    if (kind === 1) s.mix = 1;
    if (kind === 2) { s.feedback = 0; s.mix = 1; }
    if (kind === 3) { s.fuel = 0; s.mix = 1; }
    if (kind === 4) { s.trash = 0; s.dropout = 0; s.crackle = 0; s.sag = 0; s.mix = 1; }
    const g = render(s);
    parts.push(Buffer.from(g.glyph), Buffer.from(g.ink), Buffer.from(g.bg));
  }
  writeFileSync(process.argv[wide + 1], Buffer.concat(parts));
  console.log('wrote', count, 'wide states to', process.argv[wide + 1]);
}
