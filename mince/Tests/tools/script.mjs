// What the browser's engine and the plug-in's are both put through, so that one can be held to the other: every factory
// pattern for four seconds, then stretches of random but repeatable abuse. Tests/MinceTests.cpp runs the same script, number for
// number (its Rand, Sound, abuse and presetRun are these). A result is one number for every WINDOW samples: both channels, each
// sample times a weight, summed; then one for the pictures.
export const WINDOW = 2048, SECONDS = 4, ABUSES = 36;

export class Rand {
  constructor(seed) { this.s = seed >>> 0; }
  next() { this.s = (Math.imul(this.s, 1664525) + 1013904223) >>> 0; return this.s; }
  unit() { return this.next() / 4294967296; }
  below(n) { return Math.floor(this.unit() * n); }
}
export class Sound { // hits of noise over a saw, from nothing but sums and products
  constructor(seed, fs) { this.r = new Rand(seed); this.hit = Math.floor(fs / 8); this.step = 110 / fs; this.i = 0; this.env = 0; this.phase = 0; this.was = 0; }
  next() {
    this.env = this.i++ % this.hit === 0 ? 1 : this.env * 0.9995; this.phase += this.step; if (this.phase >= 1) this.phase -= 1;
    const noise = 2 * this.r.unit() - 1, saw = 2 * this.phase - 1; this.L = Math.fround(0.6 * this.env * noise + 0.3 * saw); this.R = Math.fround(0.6 * this.env * this.was - 0.2 * saw); this.was = noise;
  }
}
export class Tally {
  constructor() { this.r = new Rand(99); this.out = []; this.sum = 0; this.n = 0; }
  add(v) { this.sum += v * (this.r.next() / 4294967296 - 0.5); }
  tick() { if (++this.n === WINDOW) { this.end(); } }
  end() { this.out.push(this.sum); this.sum = 0; this.n = 0; }
}
const L = new Float64Array(1024), R = new Float64Array(1024), O = new Float64Array(1024), P = new Float64Array(1024);
function render(engine, sound, tally, count, host) {
  for (let i = 0; i < count; ++i) { sound.next(); L[i] = sound.L; R[i] = sound.R; }
  engine.process(L, R, O, P, count, host);
  for (let i = 0; i < count; ++i) { tally.add(O[i]); tally.add(P[i]); tally.tick(); }
}
function finish(engine, tally) { if (tally.n) tally.end(); for (const v of engine.pic) tally.add(v); tally.end(); return tally.out; }

export function presetRun(core, preset, p) {
  const fs = 48000, bpm = 118 + 2 * p, e = new core.Mince(fs), sound = new Sound(5, fs), tally = new Tally();
  e.setState({ patterns: Array.from({ length: 8 }, (_, k) => preset.patterns[k] || []), rate: preset.rate, swing: preset.swing, mix: preset.mix / 100, seed: 1 }); e.setPattern(p, true);
  for (let n = 0; n < SECONDS * fs; n += 480) render(e, sound, tally, 480, { bpm, ppq: n / fs * bpm / 60, playing: true });
  return finish(e, tally);
}
export function abuse(core, c) {
  const { lanes, LANES } = core, r = new Rand(1000 + c), fs = [44100, 48000, 96000][c % 3], e = new core.Mince(fs), sound = new Sound(c, fs), tally = new Tally();
  const values = (l) => lanes[l].knobs.map((k, i) => (i === lanes[l].knobs.length - 1 ? (r.below(3) ? 100 : r.below(101)) : k.min + r.below(k.max - k.min + 1)));
  const patterns = Array.from({ length: 8 }, () => []);
  for (let p = 0; p < 2; ++p) for (let l = 0; l < LANES; ++l) for (let at = r.below(6); at < 16;) { const len = Math.min(16 - at, 1 + r.below(6)); patterns[p].push({ l, at, len, v: values(l) }); at += len + r.below(6); }
  let bpm = 70 + r.below(110), rate = r.below(3), swing = 50 + r.below(26), mix = c % 4 === 3 ? 0.5 : 1, ppq = 0, playing = true; const on = new Array(LANES).fill(1), seed = r.below(1000);
  const send = () => e.setState({ patterns, rate, swing, mix, on, seed }); send();
  for (let n = 0; n < SECONDS * fs;) {
    const count = 1 + r.below(700);
    if (r.below(60) === 0) ppq = r.below(64) / 4 - 4;
    if (r.below(80) === 0) playing = !playing;
    if (r.below(40) === 0) { const p = r.below(2), i = r.below(patterns[p].length); patterns[p][i] = { ...patterns[p][i], v: values(patterns[p][i].l) }; send(); }
    if (r.below(50) === 0) { const l = r.below(LANES); if (r.below(3)) e.setHold(l, values(l)); else for (let k = 0; k < LANES; ++k) e.setHold(k, null); }
    if (r.below(90) === 0) { const p = r.below(2); e.setPattern(p, r.below(2) === 0); }
    if (r.below(70) === 0) bpm = 60 + r.below(140);
    if (r.below(100) === 0) { swing = 50 + r.below(26); rate = r.below(3); send(); }
    if (r.below(60) === 0) { const l = r.below(LANES); on[l] = 1 - on[l]; send(); }
    if (r.below(120) === 0) { mix = r.below(5) / 4; send(); }
    if (r.below(200) === 0) e.reset();
    render(e, sound, tally, count, { bpm, ppq, playing }); n += count; ppq += count * bpm / (60 * fs);
  }
  return finish(e, tally);
}

// A screen: a preset or a pattern of random blocks, with everything else on it random too.
export const SCREENS = 48;
export function screen(core, presets, c) {
  const { lanes, LANES, STAGES, WIDE } = core, r = new Rand(5000 + c), flag = (n) => r.below(n) === 0;
  const values = (l) => lanes[l].knobs.map((k) => k.min + r.below(k.max - k.min + 1));
  const patterns = Array.from({ length: 8 }, (_, k) => (presets[c % presets.length].patterns[k] || []).slice());
  if (c % 3 === 2) { patterns[0] = []; for (let l = 0; l < LANES; ++l) for (let at = r.below(6); at < 16;) { const len = Math.min(16 - at, 1 + r.below(6)); patterns[0].push({ l, at, len, v: values(l) }); at += len + r.below(6); } }
  const playing = flag(4) ? r.below(8) : 0, list = patterns[playing], brush = lanes.map((_, l) => values(l)), now = flag(4) ? -1 : r.unit();
  const s = {
    patterns, playing, brush, now, queued: flag(3) ? r.below(8) : -1, rate: r.below(3), swing: 50 + r.below(26), mix: r.below(101), on: lanes.map(() => (flag(6) ? 0 : 1)), seed: r.below(1000), preset: presets[c % presets.length].name,
    lane: r.below(LANES), sel: list.length && flag(2) ? r.below(list.length) : -1, ghost: null, rec: flag(2), latch: flag(2), canUndo: flag(2), canRedo: flag(2), bar: r.below(50), loop: r.below(4),
  };
  if (s.sel >= 0) s.lane = list[s.sel].l;
  if (flag(3)) { const l = r.below(LANES); s.ghost = { l, at: r.below(16), len: 1, v: brush[l] }; }
  s.holds = lanes.map((_, l) => (flag(6) ? brush[l] : null)); s.since = lanes.map(() => (flag(3) ? null : flag(3) ? 0 : 16 * r.unit() * Math.max(0, now)));
  const ids = ['prev', 'next', 'swing', 'mix', 'roll', 'clear', 'undo', 'redo', 'rec', 'latch', 'rate-', 'rate+', 'knob' + r.below(5), 'pad' + r.below(8), 'lane' + r.below(LANES), 'on' + r.below(LANES)], hot = [ids[r.below(ids.length)], ids[r.below(ids.length)]];
  s.marked = (id) => hot.includes(id);
  s.heard = new Float32Array(STAGES * WIDE); s.guess = new Float32Array(STAGES * WIDE); s.stale = new Uint8Array(WIDE);
  for (const p of [s.heard, s.guess]) for (let i = 0; i < p.length; ++i) { const v = r.unit(); p[i] = flag(5) ? 0 : v * v * v; }
  for (let i = 0; i < WIDE; ++i) s.stale[i] = flag(3) ? 1 : 0; s.gain = 0.8 + r.unit(); s.turning = flag(2);
  if (c === SCREENS - 1) { s.sel = list.findIndex((b) => b.l === core.STOP && b.v[3]); s.lane = core.STOP; s.turning = true; } // a stop that is dragged says its time, not its way
  return s;
}
