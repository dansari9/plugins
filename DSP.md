# arsonist: the sound

One engine, twice: `Source/Engine.h` (the plug-in; header-only, no JUCE, doubles) and the site's
`public/dsp/arsonist-core.js`, the same lines in the same order. Both are held to `Tests/vectors.json` (0.1.0's six
cases, written by the plug-in), `Tests/vectors-v3/vectors-v3.json` (0.2.0's ten cases with feedback, fuel and mix) and
`Tests/vectors-type/vectors-type.json` (0.3.0's cases across all seven curves and type changes), by `ArsonistTests` and
the site's `tools/arsonist/engine-test.mjs`: they agree to 5e-9 on all three.

0.2.0 added feedback, fuel and mix. At feedback 0, fuel 0, mix 100 the output is **0.1.0's**: the neutral stages are
skipped, and what is left is the same arithmetic. `ArsonistTests` runs 0.1.0's engine as released
(`Tests/legacy/Engine-0.1.0.h`) beside this one over three sample rates, mono and stereo, with drive, tone and output
moving (270 000 samples). Built without fused multiply-adds (x86_64 baseline) no sample differs in a single bit. Where
the compiler fuses them (arm64, x86-64-v3) the two sources are fused differently, for one the high-pass corner
(`20 + 90 d` is one fused operation in 0.1.0; `20 + 90 d (1 - 0.7 f)` rounds twice here), and the outputs part in
their last bits: about 1e-13 on a signal that peaks at 1.2, 290 dB under it. The test prints the count and the size and
holds the difference under 1e-9 per sample and 180 dB under the signal.

## Parameters (frozen IDs)

| id | range | default | what it does |
| --- | --- | --- | --- |
| `drive` | 0 .. 100 % | 25 | how hard the signal is pushed into the clipper: +3 dB at 0, +42 dB at 100 |
| `tone` | 0 .. 100 % | 50 | dark to bright: a tilt around 1.5 kHz and the low-pass after the clipper |
| `output` | -24 .. +12 dB | 0 | a plain gain after everything |
| `feedback` | 0 .. 100 % | 0 | 0.2.0. A feedbacker's tone: an octave over the note being played, swelling in while it sounds |
| `fuel` | 0 .. 100 % | 0 | 0.2.0. Fattens: lows into the clipper, a second heavier clipper, sustain |
| `mix` | 0 .. 100 % | 100 | 0.2.0. The input (as late as the output) against everything else |
| `type` | 0 .. 6 (choice) | 0 (`soft`) | 0.3.0. Curve shape: `soft`, `tube`, `hard`, `fuzz`, `fold`, `rectify`, `crush` |

The first six snap to 0.1; `type` is an integer choice 0..6. The first three are ParameterID version 1, the 0.2.0 ones
version 2, and `type` version 3 (an AU host orders by it, so old parameters keep their places); in every list they come
in this order. On the page the controls read type, drive, feedback, fat, tone, mix, output (since 0.2.1 the `fuel`
parameter is shown as "fat", on the page and to the host).

## Signal path

Per channel, at the host's rate unless noted. `d` = drive / 100, `t` = tone / 100, both smoothed.

1. **Guard.** NaN becomes 0, anything past +-64 is held there.
2. **Pre high-pass**, one pole, 20 Hz at `d` = 0 rising to 110 Hz at 1: the more gain, the less sub goes into the
   clipper, so heavy settings stay tight instead of farting out.
3. **Pre-emphasis**, a one-pole high shelf at 700 Hz, 0 .. +5 dB with `d`: the upper mids clip first.
4. **Drive gain**, `3 + 39 d^1.3` dB.
5. **8x up**: zero-stuffing and a 257-tap Kaiser-windowed sinc (beta 8.5, cutoff at the host's Nyquist), run as eight
   32-tap phases.
6. **The clipper**, at 8x: `y = (1 - m) tanh(u) + m clip(u) - offset`, with `u = x + 0.2`. The bias of 0.2 makes it
   asymmetric: at low drive the signal sits on the bent part of the curve and picks up mostly second harmonic (warm);
   at high drive the bias is small beside the signal and the wave squares off (odd harmonics). `m = d^2 / 2` blends
   from pure tanh towards a hard clip, which adds edge at the top of the range. `offset` is the curve's value at
   rest, so silence stays silence.
   It is evaluated with **first-order antiderivative anti-aliasing**: each output is the mean of the curve between
   two successive inputs, `(F(u1) - F(u0)) / (u1 - u0)`, from the closed forms `ln cosh u` and `u^2 / 2 | |u| - 1/2`
   (the two parts kept apart so `m` may move), falling back to the curve at the midpoint when the inputs are within
   1e-6. That takes most of what 8x alone would still fold back.
7. **8x down** with the same filter. Up and down together delay by exactly **32 samples at every sample rate**: the
   reported latency. (The antialiasing adds a sixteenth of a sample, the tone low-pass a fraction more; neither is reported.)
8. **DC block**, one pole at 12 Hz.
9. **De-emphasis**, the shelf of step 3 at 0 .. -3.5 dB: most of the pre-emphasis is taken back, 1.5 dB of presence stays.
10. **Tone tilt**, a one-pole high shelf at 1.5 kHz, -5 dB at `t` = 0 to +5 dB at 1.
11. **Tone low-pass**, 12 dB / octave (Butterworth, state-variable): 1.4 kHz at `t` = 0, 9 kHz at 0.5, 20 kHz at 1,
    and opened by up to 0.8 octave as drive comes down (a nearly clean signal needs no fizz filter), never above
    20 kHz or 0.45 of the sample rate.
12. **Loudness match.** Two 300 ms mean-square followers, one on the input (delayed by the latency), one on the
    signal after step 11, both channels pooled so the image holds. The gain is their ratio's square root, so the
    output's RMS is the input's whatever the drive, the tone or the level coming in; then a trim of `-2 d` dB, since
    a clipped signal sounds louder than its RMS says. Because both followers have the same time constant the ratio
    is right from the first sample of a sound, and the slow dynamics of the input come back out (a tail still dies
    away at full drive). The gain is limited to -60 .. +12 dB, rises with a 0.5 ms time constant and falls with 3 ms.
    At rest it sits at the gain a signal too small to bend would need (1 / (drive gain x the curve's slope at rest)),
    so nothing starts loud out of silence.
13. **Output gain.**

Parameters glide over 30 ms (a step every 16 samples of the engine's own clock, where the filter coefficients are
recomputed) and the gains follow per sample over 2 ms. The clock belongs to the engine, not the block, so the
output is bit-identical however the host cuts its blocks. Filter states under 1e-30 are flushed at each step.

## 0.2.0: feedback, fuel, mix

Notation: `pole(hz) = g / (1 + g)`, `g = tan(pi min(hz, 0.45 fs) / fs)`; `db(v) = 10^(v/20)`; `b`, `f`, `m` are
feedback, fuel and mix / 100, smoothed like the others (30 ms), and then **snapped** to their target once within
1e-5 of it, so the neutral values are reached exactly and their stages switch off (each one is skipped by a branch,
never multiplied by zero: that is what keeps the neutral case 0.1.0's arithmetic).

**fuel** works before the loudness match, so the match holds the level whatever it does:

- three lines of the path above change: the pre high-pass is `20 + 90 d (1 - 0.7 f)` Hz (the sub is let in), the
  pre-emphasis `5 d (1 - 0.6 f)` dB, the de-emphasis `-3.5 d - 4 f` dB (darker);
- after the pre high-pass, a one-pole low shelf under 200 Hz, `+9 f` dB: the lows go into the clipper;
- beside the clipper of step 6, at 8x, a second one: `tanh(4 (u - 0.2))` (12 dB hotter, no bias, so odd
  harmonics), with the same first-order antiderivative anti-aliasing, added at `0.5 f`;
- the body: the dry input (delayed by the latency) through two one-pole low-passes at 160 Hz, added to the signal
  after the tone low-pass at `0.7 f / (the match's gain)`, i.e. at the level the match will give the rest;
- a sustain compressor on the result, both channels alike: the 10 ms mean square against the 300 ms one, limited to
  1/64 .. 64, to the power `-0.25 f` as a gain (at most 2:1 around the running level).

**feedback** is a feedbacker beside the distortion, feed-forward, so it cannot run away by construction. From the
mono sum of the late dry input:

1. one-pole high-pass at 70 Hz, two-pole low-pass at 700 Hz (Butterworth): `z`;
2. the note's pitch from `z`'s zero crossings: a Schmitt trigger at +-0.3 of `z`'s 30 ms RMS; each upward crossing
   gives `hz = fs / samples since the last`; if it lies in 55 .. 1100 Hz the estimate moves 0.3 of the way to it;
3. the octave: `|z| + 0.25 z` (a full-wave rectifier, and a quarter of the note itself);
4. a resonator (state-variable band-pass, Q 10) at twice the estimate, held to 110 .. 2200 Hz, gliding over 40 ms;
5. brought to one level: divided by its own 30 ms RMS (plus 0.05 of the held level, so a tail does not blow up
   noise), then `tanh(0.7 x) / 0.7`;
6. added after the loudness match at `share x level x room`, `share = b x swell`:
   - `level`: the input's 300 ms RMS (the one the match keeps), held with a 4 s fall;
   - `swell` (0..1) rises while something sounds (time constant `0.9 - 0.55 b` s), is knocked back by every onset
     (`exp(-onset x 16 / (0.3 fs))` per step), and falls in 0.25 s once the input is 26 dB under the held level or
     under -70 dBFS;
   - `room = 1 / sqrt(1 + 0.5 share^2)`: everything else gives way as the tone comes in (the distortion's gain is
     multiplied by it too), so a held note keeps its loudness.
   The tone also takes the drive trim and the output gain.

**mix**: the input delayed by the engine's 32 samples (so nothing combs) against the whole wet signal, tone included:
`dry gain = (1 - m)(1 + 0.3 m)`, `wet gain = m (1 + 0.3 (1 - m))` (1 and 0 at the ends, 0.575 each in the middle,
between equal-gain and equal-power). Output gain applies to both. Mix 0 is the input, 32 samples late, times output
(tested exactly).

Order at the output: `((wet x agc x trim x out x room) + tone) x wet gain + late dry x dry gain x out`.

Measured (site, `tools/arsonist/measure-v3.mjs`; 44.1 kHz, tone 50, output 0; RMS after 1 s against the same drive at
the neutral values):

| source | feedback 50 / 100 | fuel 50 / 100 | mix 0 / 50 | all three 100 |
| --- | --- | --- | --- | --- |
| pink noise -12 dBFS, drive 0 / 50 / 100 | -0.3 / -0.9 dB at every drive | 0.0 / 0.0 | 0.0, +1.0, +2.0 / +0.5, +0.7, +1.1 | -0.9 |
| snap drums | -0.2 / -0.9 .. -1.0 | +0.6, +0.3, 0.0 / +0.9, +0.4, 0.0 | 0.0, +0.6, +1.4 / +0.9, +0.4, -0.1 | -0.3, -0.8, -1.2 |
| crumb loop | 0.0 / -0.1 | +0.1 / +0.2 | 0.0, +0.8, +1.9 / +1.1 | -0.2 .. -0.4 |
| plucked notes | +0.4 .. +0.9 / +0.8 .. +1.6 | 0.0 .. +0.2 | 0.0, +0.7, +1.8 / +1.2 .. +1.6 | +0.3 .. +1.1 |

The largest move against the neutral setting is 2.0 dB (mix 0 at drive 100: the dry input, which is the drive trim
undone). A 220 Hz sine at -12 dBFS with everything at 100 holds -13.9 dBFS from the second second to the twentieth;
cut to silence, the output is exact zeros within two seconds. On a plucked A2 the strongest added partial is the
octave (219.4 Hz); at feedback 100 the output at 5 s is 11 dB louder than without (the tone holding as the string
dies). Fuel 0 -> 100 at drive 40 on pink noise: 20-80 Hz +7 dB,
80-250 Hz +3 dB, 1-4 kHz -8 dB, 4-16 kHz -9 dB at the same total level; a drum loop's crest factor 9.5 -> 7.1 dB.
`ArsonistTests` repeats the level, no-runaway, octave, weight, robustness and smoothing checks natively.

Port note: the pitch tracker takes decisions (threshold crossings), so a last-bit difference in a libm could in
principle move a crossing by a sample. x86_64 gcc and node agree to 5e-9 on every case; if a feedback case alone
misses its vector on another machine, compare the pitch estimate over time first.

## 0.3.0: type

`type` (index 6, choice 0..6) replaces step 6's curve at 8x oversampling while leaving the rest of the chain untouched.
At type 0 (`soft`) the engine runs 0.2.1's own code path (`plain`): every sample is bit for bit 0.2.1's (`testType0`
checks `Tests/legacy/Engine-0.2.1.h` across three rates, mono and stereo, with all six continuous parameters moving).

| k | id | name | group | curve |
| --- | --- | --- | --- | --- |
| 0 | `soft` | soft | smooth | 0.2.1: asymmetric tanh / hard-clip blend |
| 1 | `tube` | tube | smooth | soft both ways, 1.67x headroom below, resting off centre (`0.25 sqrt(tg)`) |
| 2 | `hard` | hard | sharp | centred hard clip, +6 dB drive gain |
| 3 | `fuzz` | fuzz | sharp | soft rail above, hard floor at -0.5 below, bias climbing the rail (`0.04 tg`) |
| 4 | `fold` | fold | strange | sine wavefolder (`1.25 sqrt(g)`) |
| 5 | `rect` | rectify | strange | lower half folded up at 0.6x (`2.5 g^0.45`) |
| 6 | `crush` | crush | strange | mid-tread quantiser with ceiling; steps coarsen as drive rises |

Each curve has a closed-form continuous antiderivative for first-order ADAA and its own drive-gain law (`lawGain`), rest
bias (`lawBias`), output scale (`lawOut`), auxiliary setting (`lawAux`) and nominal small-signal gain (`lawSmall`).
`fat`'s second clipper (`tanh(4 (u - 0.2))` at `0.5 f`) stays the same for every type. Off the plain path the loudness
match's target is guarded (`min(want, max(2 / small, sqrt(pIn) / 0.05))`) so curves that gate or hit nulls in quiet
passages cannot boost silence. A type change runs a 30 ms move at 8x: 4.5 ms measuring the new curve's 4 kHz low-passed
variance against the old curve's, then a raised-cosine crossfade scaled to match levels, followed by handing that makeup
scale back to the loudness match over 40 ms without moving the output. Latency stays 32 samples for every type.

## The picture's feed

Computed in the engine from the input (so the site and the plug-in show the same), refreshed every 16 samples:

- `env`: the input's RMS over 30 ms, linear.
- `energy`: `env` against its own recent top (a peak that falls with a 4 s time constant, floor -60 dBFS), 0 .. 1.
- `hit`: onsets, 0 .. 1. The 4 ms mean square against the 80 ms one: 3 dB above it is 0, 9 dB is 1, nothing below
  -60 dBFS; held and let go with a 90 ms time constant.
- `peak`: the output's largest sample since it was last taken.
- `swell` (0.2.0): how far the feedback tone has come in, `min(1, swell x the tone's RMS / 0.7)`, 0 when feedback
  is off. The spark column over the flue glows with it (eased over 120 ms) while audio runs; with nothing playing, or
  bypassed, the column breathes on its own 2.6 s sine.

## Measured (44.1 kHz, output 0 dB, tone 50; `tools/arsonist/measure.mjs` in the site repo)

Change of the output's RMS against the input's (after one second of settling), and true peak (4x interpolated):

| source | input RMS | drive 0 | 25 | 50 | 75 | 100 | true peak at 0 / 50 / 100 (input's) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| pink noise | -12.0 dBFS | +0.01 | -0.49 | -0.99 | -1.49 | -1.99 dB | -0.4 / -6.3 / -8.3 dBFS (+1.5) |
| pink noise | -18.0 | +0.01 | -0.49 | -0.99 | -1.49 | -1.99 | -5.5 / -10.9 / -14.2 (-4.5) |
| pink noise | -30.0 | +0.01 | -0.49 | -0.99 | -1.49 | -1.99 | -17.5 / -19.6 / -26.0 (-16.5) |
| snap drums | -15.5 | 0.00 | -0.48 | -0.64 | -0.96 | -1.40 | +0.7 / -2.8 / -4.1 (-1.9) |
| crumb loop | -16.9 | +0.04 | -0.41 | -0.84 | -1.39 | -1.92 | -1.3 / -4.3 / -5.9 (-2.0) |
| vibrate loop | -16.3 | +0.03 | -0.43 | -0.93 | -1.49 | -2.01 | -3.5 / -10.0 / -12.1 (-3.2) |

With tone at 0 or 100 the same figures stay within 0.1 dB of these. Peaks fall as drive rises; at low drive they sit
near the input's (on the drum loop 2.6 dB over, at drive 0: the clipper rounds the hits and the match gives the level
back). There is no limiter: a full-scale input can leave a little over full scale at low drive, as any gain stage can.

Harmonics of a 1 kHz sine at -12 dBFS: drive 0 gives 3.4 % THD (second -30 dBc, third -41), 25 gives 7 % (second
-24, third -28), 50 gives 23 %, 75 and 100 give 35 % (third -11, fifth -16, evens under -35).

Aliasing, sine at -6 dBFS, 44.1 kHz:

| sine | drive | harmonics | worst component that is not a harmonic |
| --- | --- | --- | --- |
| 5 kHz | 100 | third -24.6 dBc | -72.4 dBc (7.8 kHz) |
| 5 kHz | 60 | third -19.7 | -85.4 |
| 3.123 kHz | 100 | third -13.3, fifth -31.7 | -79.4 |
| 1 kHz | 100 | third -11.0, fifth -16.1 | -93.7 |

Cost: the plug-in runs 9.6 s of stereo at 44.1 kHz in 0.4 s on the build machine (about 4 % of a core); the site's
engine takes about 9 %.
