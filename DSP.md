# arsonist: the sound

One engine, twice: `Source/Engine.h` (the plug-in; header-only, no JUCE, plain doubles) and the site's
`public/dsp/arsonist-core.js`, the same lines in the same order. Both are held to four reference vector sets by
`ArsonistTests` and the site's `tools/arsonist/engine-test.mjs`, agreeing to `<= 1e-8` (measured `<= 5e-12` on x86_64):

- `Tests/vectors.json`: core drive / tone / output cases (written by the plug-in)
- `Tests/vectors-v3/vectors-v3.json`: feedback, fuel (Fat) and mix cases
- `Tests/vectors-type/vectors-type.json`: all seven clipper curves and live type crossfades
- `Tests/vectors-v4/vectors-v4.json`: 0.4.0 feedback, fat, tone, trash (including deterministic Mulberry32 PRNG) and sweeps

## Parameters (frozen IDs)

| id | index | version | range | default | what it does |
| --- | --- | --- | --- | --- | --- |
| `drive` | 0 | 1 | 0 .. 100 % | 25 | drive into the 8x oversampled clipper (`+3 dB` at 0, `+42 dB` at 100) with subtle tube rail sag & dynamic cathode bias |
| `tone` | 1 | 1 | 0 .. 100 % | 50 | coupled pre-clipper voicing, damped speaker LPF, post-AGC Baxandall complementary tilt and dynamic cab/presence bells |
| `output` | 2 | 1 | -24 .. +12 dB | 0 | plain output trim after mix |
| `feedback` | 3 | 2 | 0 .. 100 % | 0 | closed-loop pitch-tracked resonant saturator feedback with hard-limited loop and input-excited bloom gate |
| `fuel` | 4 | 2 | 0 .. 100 % | 0 | shown as **Fat**: pre-thump, transformer flux hysteresis, 8x Class-A Triode ADAA, mono-safe sub/chest/air weight, parallel NY crush & mono-safe width |
| `mix` | 5 | 2 | 0 .. 100 % | 100 | latency-aligned (32 samples) wet/dry blend |
| `type` | 6 | 3 | 0 .. 6 (choice) | 0 (`soft`) | curve shape: `soft`, `tube`, `hard`, `fuzz`, `fold`, `rectify`, `crush` |
| `trash` | 7 | 4 | 0 .. 100 % | 0 | 0.4.0. Analog degradation post-AGC: tape wow/flutter, dying-battery sag & velcro sputter, cone rattle, wear EQ, dropouts, signal-gated hiss & crackle |

Continuous parameters snap to `0.1`; `type` is an integer choice `0..6`. `ParameterID` versions (`1, 1, 1, 2, 2, 2, 3, 4`)
preserve AU parameter ordering across releases. State is version `4` (`<ARSONIST>`); v1, v2 and v3 sessions and A/B slots
migrate cleanly with `trash = 0`.

Neutral stages are skipped by branch (never multiplied by zero): when `feedback == 0`, `fuel == 0`, `trash == 0` and
`mix == 100`, only the core drive + tone + loudness-match + ceiling path runs. Smoothed control parameters (`b`, `f`,
`mx`, `tr`) glide over 30 ms on the engine's internal 16-sample control clock and snap within `1e-5` so inactive stages
switch off cleanly. Filter states below `1e-30` are flushed every tick. Output is bit-identical across arbitrary host
block sizes.

## Signal path (0.4.0)

Per channel, at the host sample rate unless noted. Normalized parameters `d = drive/100`, `t = tone/100`,
`b = feedback/100`, `f = fuel/100`, `mx = mix/100`, `tr = trash/100`. Notation: `pole(hz) = g / (1 + g)` with
`g = tan(pi * min(hz, 0.45 * fs) / fs)`, `db(v) = 10^(v/20)`.

1. **Input guard & latency-aligned dry delay.** NaN becomes 0; values outside `[-64, +64]` clamp. Dry samples enter a
   32-sample ring buffer matching the 8x polyphase resampling latency exactly at every sample rate.
2. **Pre-clipper shaping (interactive with Drive, Fat, Tone).**
   - One-pole HPF at `clamp((20 + 90 d (1 - 0.85 f)) * (0.72 + 0.73 t), 18, 155)` Hz.
   - When `fuel > 0`: pre-clipper low-end thump shelf (`+6.5 f` dB at 175 Hz) and low-band iron transformer flux-memory
     hysteresis (see **Fat**).
   - One-pole pre-emphasis high shelf at 900 Hz: `5 d (1 - 0.45 f) + 3 (2 t - 1)(0.35 + 0.65 d)` dB.
3. **Tube power-supply rail sag & dynamic cathode bias.**
   A fast/slow envelope follower (`4 ms` attack, `65 ms` release) on the pre-clipper RMS derives a subtle rail dip
   `rail = 1 / (1 + 0.14 d^2 min(2.5, 0.5 satEnv * sqrt(gain)))` (`effGain = gain * rail`) and dynamic cathode bias shift
   `dynBias = 0.28 d tanh(0.65 satEnv * sqrt(gain))` applied to `soft`, `tube`, and `fuzz` (as well as scaling Fat's 8x
   Triode operating point).
4. **8x oversampled clipper with ADAA & Feedback injection.**
   - `pre[q] * effGain + fbInject * fbScale` is zero-stuffed and filtered by a 257-tap Kaiser-windowed sinc (`beta = 8.5`,
     cutoff at host Nyquist, run as eight 32-tap phases).
   - The active curve (`type 0..6`) evaluates via first-order antiderivative anti-aliasing (`(F(u1) - F(u0)) / (u1 - u0)`,
     midpoint fallback for `|du| <= 1e-6`).
   - When `fuel > 0`, Fat's asymmetric 8x Class-A Triode + pure even-order `-tanh^2` ADAA stage adds in parallel at 8x.
   - 8x decimation uses the same 257-tap FIR. Up + down latency is strictly **32 samples** at every sample rate.
5. **12 Hz DC block & closed-loop Feedback tap.**
   A one-pole 12 Hz DC blocker removes clipper bias offset (`ydc[q]`). When `feedback > 0`, `ydc[q]` feeds the closed-loop
   pitch-tracked feedback network (see **Feedback**).
6. **De-emphasis & damped speaker low-pass.**
   - 900 Hz high shelf at `-3.5 d` dB.
   - 12 dB/oct Cytomic SVF low-pass (`950 Hz` at `t = 0`, `7500 Hz` at `0.5`, `18500 Hz` at `1`, opened by `2^(0.75 (1 - d))`
     at low drive, capped at `min(19500, 0.45 fs)`), with overdamped-to-lightly-resonant speaker Q (`0.62` at `t <= 0.15`,
     rising smoothly to `0.84` through mid-sweep, settling back to `0.62` at `t = 1` — zero Gibbs transient overshoot).
7. **Fat post-stage** (skipped when `fuel == 0`). Subsonic protection, mono-safe weight & quadratic bass exciter, chest
   bell, air sheen, parallel NY crush density, asymmetric glue, mono-safe M/S width, and 14 Hz DC block (see **Fat**).
8. **Fat-aware loudness match (AGC) & post-AGC Tone shaping.**
   - Stage 8 compares a 300 ms mean-square follower on the latency-aligned input against the wet signal. To preserve Fat's
     added low-end weight without pumping high frequencies, a 110 Hz high-pass is blended into both detector sidechains by
     `0.72 f` (exact broadband RMS at `f = 0`). During Feedback bloom decay, the reference holds via
     `pInRef = max(pInK, 0.70 * fbAmt * fbGate * pInHoldK)` so AGC does not crush sustaining overtones while keeping
     steady-state loudness unchanged.
   - Gain is bounded to `[-60, +12]` dB (with non-plain curve guard `min(want, max(2/small, sqrt(pInRef)/0.05))`), rising
     over `0.5 ms` and falling over `3 ms`, trimmed by `db(-1.5 d + 0.5 f + toneComp)`.
   - Stage 8b sums the feedback shine tap and applies Tone's post-AGC Baxandall complementary tilt shelves and dynamic
     cab/presence bells (see **Tone**).
9. **Trash** (skipped strictly when `trash == 0`). Post-AGC analog degradation driven by a deterministic Mulberry32 PRNG
   (see **Trash**).
10. **Safety ceiling, Mix & Output trim.**
    - $C^1$ transparent soft safety ceiling (`softCeil`): exact identity for `|y| <= 0.88`, smooth `0.88 + 0.26 tanh((|y| - 0.88) / 0.26)`
      above (asymptotic ceiling `1.14`, `+1.1 dBFS`).
    - Latency-aligned wet/dry blend: `dry = (1 - mx)(1 + 0.3 mx)`, `wet = mx (1 + 0.3 (1 - mx))`. At `mix = 0`, the output
      is the dry input 32 samples late times `output` gain (exact).
    - Plain `output` trim (`-24 .. +12 dB`) and protective `[-4.0, +4.0]` guard.

## Feedback (0.4.0)

Rebuilt from 0.2.0's feed-forward synthetic tone into a true **closed-loop pitch-tracked resonant saturator**:

- **Continuous Hjorth spectral centroid tracker.** From the mono sum of the latency-aligned input, a 70–1400 Hz bandpass
  yields `z` and first difference `dz`. Smoothed powers `pCentZ`, `pCentD` (`25 ms`) estimate frequency smoothly with zero
  threshold discontinuities via `fEst = clamp((fs / (2 pi)) * sqrt(pCentD / (pCentZ + 1e-30)), 70, 1400)`. Target resonance
  locks an exact musical octave up: `fTarget = clamp(2 fEst, 180, 2200)` Hz, gliding over `45 ms` into `fcFb`.
- **Resonant saturator loop.** Post-clipper `ydc[q]` (with 12% stereo cross-feed in stereo for cohesive acoustic body)
  passes through a `120–4200 Hz` loop band-limiter, an asymmetric harmonic exciter `tanh(1.65 s + 0.24) - tanh(0.24)`,
  a sample-rate-invariant 2-cycle fractional comb delay (`2 fs / fcFb - (latency + 1)` samples, `+0.27 ms` right-channel
  micro-offset for stereo bloom, `8192`-sample ring supporting up to `384 kHz`), and a zero-phase-at-`fcFb` Cytomic SVF
  bandpass (`Q = 2.8 + 5.7 b`).
- **Hard-limited loop stability & bloom gate.** Loop injection `fbInject = fbGate * gLoop * fbCeil * tanh(r / fbKnee)`
  is normalized across clipper types (`fbScale = 1 / clamp(srel[0], 0.25, 2.0)`) and uses a level-tracking ceiling
  `fbCeil = clamp(sqrt(pInHold) * effGain * 2.2, 0.06, 1.85)` (`fbKnee = 0.62 * fbCeil`), keeping loop gain musical at
  every input level without startup spikes or unbounded runaway. `fbGate` rises rapidly when input exceeds `-58 dBFS`,
  holds through `bloomHold` (`tau = 0.20 + 0.45 b` s) so notes bloom dramatically into silence, and gates off smoothly
  (`tau = 0.14 s`) so feedback falls below `-60 dBFS` within `2.5 s` and reaches exact zero by `3.5 s`.
- **Overtone shine tap.** A lightly saturated tap from the resonant bandpass (`fbShine`) blends into Stage 8b scaled by
  `fbGate * (0.14 b + 0.24 b^2) * sqrt(pInHold) * trim`, reinforcing singing harmonic overtones without pushing loop gain
  unstable.

## Fat (`fuel`, 0.4.0)

Rebuilt for overt analog weight, even-order warmth, open clarity, and parallel density without low-pass muffling or DC
drift:

1. **Pre-clipper thump & iron transformer hysteresis.** `+6.5 f` dB low shelf at 175 Hz plus a low-band (`260 Hz` L /
   `285 Hz` R) flux-memory saturator `flux = alpha * flux + (1 - alpha) * lp` (`alpha = exp(-1/(0.0025 fs))`),
   `yXf = (tanh(1.75 (lp + 0.38 flux) + 0.42) - tanh(0.42)) / 1.75`, blended at `0.55 f`.
2. **8x Class-A asymmetric Triode + pure even-order ADAA.** Operating-point scaled (`triScale = 1.65 / (1 + 1.15 satEnv * effGain)`)
   to prevent symmetric rail pinning, evaluating `fatTriCurve(w0, bTri) = triCurve(w0 + bTri) - 2.80 tanh(w0)^2` (with
   `triPos = 2.1`, `triNeg = 0.85`, stereo tolerance `bTri = 0.48` L / `0.52` R) via its closed-form continuous
   antiderivative `triAd(w0 + bTri) - 2.80 (w0 - tanh(w0))` at `0.62 f`.
3. **Subsonic guard, mono-safe weight & quadratic bass exciter.** 28 Hz HPF protects headroom. A 2-pole 135 Hz mono sum
   (`loM`) combines with soft-saturated 135 Hz dry sub (`weight = 0.52 f loM + 0.34 f drySoft / max(0.50, agc)`) and a
   band-limited (`110–650 Hz`) quadratic even-harmonic bass exciter (`-0.55 f hBass`, phase-aligned in polarity with the
   8x triode even harmonic).
4. **Chest warmth & HG-2 Air sheen.** Cytomic SVF bell at `230 Hz` (`Q = 0.85`, `+2.4 f` dB) plus a `4.5 kHz` air shelf
   (`+2.2 f` dB) keep the top end open and luminous instead of muffled.
5. **Parallel NY density crush & asymmetric glue.** Fast/slow (`3 ms / 25 ms` vs `250 ms`) envelope ratio (`^-0.76`, clamped
   `[0.12, 2.6]`) drives a parallel soft-saturated bus summed at `0.65 f` into gentle asymmetric bus glue
   `fatGlue = 1 + 0.35 f`, `gBias = 0.08 f`.
6. **Mono-safe stereo dimension & 14 Hz DC block.** In stereo, an elliptical 150 Hz filter tightens sub side energy
   (`-85% f`) while opening high side (`+35% f`) and adding a 900 Hz first-order all-pass micro-spread (`0.14 f`, >320 Hz).
   A 14 Hz DC blocker holds residual DC under `0.0005` (measured `2.5e-5`).

## Tone (0.4.0)

A coupled hardware-style voicing network spanning pre-clipper, speaker roll-off, and post-AGC Baxandall tilt + presence:

- **Pre-clipper interaction (Stage 2).** `tone` shifts both the pre-HPF (`0.72x` warmer at `t = 0` to `1.45x` tighter at
  `t = 1`) and the 900 Hz pre-emphasis (`-3` to `+3` dB scaled by `0.35 + 0.65 d`), changing which frequencies clip first.
- **Damped speaker low-pass (Stage 6, pre-AGC).** `950 Hz` (`t = 0`) -> `7500 Hz` (`t = 0.5`) -> `18500 Hz` (`t = 1`),
  opened at low drive, with damped Q (`0.62 .. 0.84`) eliminating Gibbs transient spikes at dark settings.
- **Post-AGC Baxandall tilt & dynamic character bells (Stage 8b).** Placed post-AGC so broadband RMS normalization cannot
  fight upper-mid presence at high drive or over-boost bass at dark settings, balanced by `toneComp` (`-2.6 (1 - 2 t)` dB
  below `0.5`, `-1.7 (2 t - 1)` dB above `0.5`):
  - Low shelf (`380 Hz`): `+2.5 dB` at `t = 0`, `0 dB` at `0.5`, `-4.8 dB` at `t = 1`.
  - High shelf (`3200 Hz`): `-4.5 dB` at `t = 0`, `0 dB` at `0.5`, `+2.6 dB` at `t = 1`.
  - Dynamic SVF character bells: `250 Hz` (`Q = 0.85`, `+2.5 dB` at `t = 0`) mahogany cabinet warmth below 50%; `2400 Hz`
    (`Q = 1.0`, `+5.4 dB` at `t = 1`) upper-mid presence articulation above 50%. At `t = 0.5` all four post-AGC filters sit
    at exact `0 dB`.

## Trash (0.4.0)

Strictly skipped when `tr == 0 && trAmt == 0`. Runs post-AGC (Stage 9) on a **deterministic, branch-free Mulberry32 PRNG**
seeded to `0xA4501731u` on construction and `reset()` (`6` draws per 16-sample control tick + `2` draws per channel per
sample, bit-identical in C++ `uint32_t` and JS `Math.imul`/`>>> 0`):

- **9a. Tape transport wow & flutter.** Dual continuous sine + smoothed random drift (`0.55–1.20 Hz` wow up to `1.83 ms`,
  `6.2–12.0 Hz` flutter up to `0.28 ms`, plus gentle `0.022 ms` R-channel azimuth wander) over a `2048`-sample ring
  (4-point Lagrange for `dS < 1`, 4-point cubic Hermite for `dS >= 1`).
- **9b. Dying-battery voltage sag & smooth velcro crossover sputter.** Current draw envelope (`3 ms / 85 ms`) sags rail
  `vSag` down to `0.34`, driving starved-bias saturation (`sAmt = smoothstep(0.15, 1, tr)`) and a smooth rational
  crossover dead-zone (`s2 / (s2 + thDead^2)`, `vAmt = smoothstep(0.35, 1, tr)`) with makeup gain.
- **9c. Broken speaker cone rattle.** Low-passed (`320 Hz`) excursion past a dropping threshold (`0.24 - 0.16 cAmt`)
  triggers randomized cone-flap excitation through a `950 Hz` (`Q = 2.6`) SVF bandpass resonator (`cAmt = smoothstep(0.25, 1, tr)`).
- **9d. Media wear EQ.** Oxide LPF (`18.5 kHz -> 3.6 kHz`), broken-cab `1.3 kHz` (`Q = 1.2`) bell (`+3.2 tr^1.5` dB), and
  `20 -> 65 Hz` sub HPF.
- **9e. Magnetic tape dropouts & loose-jack scratch.** Poisson tick events (`pDrop = 1.5 tr^2 * tick/fs`) dip gain smoothly
  (`6 ms` attack, `55 ms` release) while crossfading into a `900 Hz` Wallace spacing-loss LPF; rare loose-jack bursts at
  `tr > 0.5` transiently inject extra oxide crackle.
- **9f. Signal-gated tape hiss & damped oxide crackle.** Noise gate `ngSm` follows input presence (`-54 dBFS` threshold,
  `8 ms` attack, `180 ms` release) so silence decays cleanly to exact zero. Hiss (`1.8–9.5 kHz` band-limited, `srNorm = sqrt(48000/fs)`)
  and Poisson crackle impulses damped through a `2.4 kHz` (`Q = 2.2`) SVF bandpass add authentic analog surface noise.
- **9g. Post-Trash 14 Hz DC block.**

## Type (0.3.0, updated in 0.4.0)

`type` (`0..6`) selects the 8x oversampled curve (`soft`, `tube`, `hard`, `fuzz`, `fold`, `rectify`, `crush`), each with a
closed-form continuous antiderivative for first-order ADAA and a 30 ms level-matched raised-cosine crossfade. In 0.4.0:

- `soft`, `tube`, and `fuzz` receive the Stage 3 dynamic cathode bias shift (`dynBias`).
- `crush` gain law updated to `crushGain = 15.0`, `crushPow = -0.28`, `crushOut = 2.2` so `-12 dBFS` input stays active
  through `drive = 100` (~21.5% THD instead of entering the mid-tread zero dead-zone).

## The picture's feed

Computed in the engine and refreshed every 16 samples (forwarded via lock-free atomics natively and `postMessage` in the
AudioWorklet):

- `env`: 30 ms input RMS (linear).
- `energy`: `env` normalized to its recent 4 s falling peak (floor `-60 dBFS`), `0..1`.
- `hit`: onset detector (`4 ms` vs `80 ms` mean square, 3–9 dB mapped to `0..1`, 90 ms release).
- `peak`: output peak since last readout.
- `swell`: feedback bloom intensity (`0..1`, 0 when feedback is off).
- `fbFreq` (0.4.0): normalized pitch-tracked feedback frequency `(fcFb - 180) / (2200 - 180)`, `0..1`.
- `dropout` (0.4.0): peak magnetic tape dropout depth in Trash (`0..1`).
- `crackle` (0.4.0): instantaneous cone-rattle / oxide-crackle activity (`0..1`).
- `sag` (0.4.0): dying-battery rail sag depth (`0..1`).

## Measured (0.4.0)

- **Native <-> Site parity (`ArsonistTests` & `engine-test.mjs`):**
  - `vectors.json`: `4.89e-12`
  - `vectors-v3.json`: `5.00e-12` (feed `3.23e-12`)
  - `vectors-type.json`: `2.44e-12` (feed `4.80e-13`)
  - `vectors-v4.json`: `1.18e-12` (feed `4.93e-13`)
- **Aliasing (5 kHz sine at -6 dBFS, drive 100, 44.1 kHz):** 3rd harmonic `-29.7 dBc`, worst non-harmonic alias
  **`-74.6 dBc`** at `7800.4 Hz`.
- **Fat (100 Hz sine, drive 50, fuel 0 -> 100):** 2nd harmonic `-21.1 -> -12.1 dBc` (**`+9.05 dB`**), residual DC `2.5e-5`.
  On fullmix (`fat 0 -> 100`): sub `<120 Hz` `+4.0 dB`, air `3.5–14 kHz` `+0.8 dB`, stereo correlation `+0.98`.
- **Tone (pink noise & real stems, drive 50, tone 50 -> 100):** 2.2 kHz upper-midrange rises **`+3.36 dB`** on pink noise
  (`+3.3 .. +4.2 dB` across drums, synth, vocal-synth, fullmix); `tone 0` peak on synth drops from `-0.4 dBFS` (0.3.2
  Gibbs spike) to `-10.3 dBFS` (`click_ratio 1.2`).
- **Feedback (drive 50, feedback 0 -> 100):** difference energy `-0.7 dB` on drums (`+14.5 dB` stronger than 0.3.2's
  `-15.2 dB`) and `+0.1 dB` on fullmix; 20 s sustained input at everything 100 stays bounded (`peak -0.28 dBFS`) and decays
  below `-60 dBFS` within `2.5 s` of silence (`0.0` exact zero by `3.5 s`).
- **Trash (drive 50, trash 0 -> 100):** difference energy `-1.1 .. +2.8 dB` across all four stems, `diff30 -15.7 dB`,
  silence tail `-224.2 dBFS` at `1.5 s` (`4.5e-18` at `2.5 s`), smoothing worst step `0.0139`.
- **84-render VST3 grid (`tools/render.py`):** 0 NaNs, max peak `+0.33 dB`, max DC `0.000302` (vs `0.008010` in 0.3.2),
  max `click_ratio 2.52` (vs `3.46` in 0.3.2), worst realtime factor **`rtf = 0.1182`** (`drums__all-hot`, < `0.15` budget).
- **Tests:** `ArsonistTests` 1103/1103 passed; `CabinTests` all passed; `engine-test.mjs` all passed; `pluginval --strictness-level 10` passed.
