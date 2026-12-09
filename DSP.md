# arsonist: the sound

One engine, twice: `Source/Engine.h` (the plug-in; header-only, no JUCE, doubles) and the site's
`public/dsp/arsonist-core.js`, the same lines in the same order. Both are held to `Tests/vectors.json`
(`ArsonistTests`, and the site's `tools/arsonist/engine-test.mjs`): they agree to 5e-9.

## Parameters (frozen IDs)

| id | range | default | what it does |
| --- | --- | --- | --- |
| `drive` | 0 .. 100 % | 25 | how hard the signal is pushed into the clipper: +3 dB at 0, +42 dB at 100 |
| `tone` | 0 .. 100 % | 50 | dark to bright: a tilt around 1.5 kHz and the low-pass after the clipper |
| `output` | -24 .. +12 dB | 0 | a plain gain after everything |

All three snap to 0.1. There is no mix.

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
recomputed) and the four gains follow per sample over 2 ms. The clock belongs to the engine, not the block, so the
output is bit-identical however the host cuts its blocks. Filter states under 1e-30 are flushed at each step.

## The picture's feed

Computed in the engine from the input (so the site and the plug-in show the same), refreshed every 16 samples:

- `env`: the input's RMS over 30 ms, linear.
- `energy`: `env` against its own recent top (a peak that falls with a 4 s time constant, floor -60 dBFS), 0 .. 1.
- `hit`: onsets, 0 .. 1. The 4 ms mean square against the 80 ms one: 3 dB above it is 0, 9 dB is 1, nothing below
  -60 dBFS; held and let go with a 90 ms time constant.
- `peak`: the output's largest sample since it was last taken.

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
