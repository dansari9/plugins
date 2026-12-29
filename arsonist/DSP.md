# arsonist: the sound

**0.4.2 changelog:** Added subtle drive-scaled zero-EQ-boost analog harmonic saturation on both the low end (1x `240 Hz`
flux-memory hysteresis residual with `60 Hz` post-HPF) and high end (8x phase-aligned `2.2–16 kHz` algebraic sheen residual
with `2.2 kHz` post-HPF); renamed factory presets to fit the arson theme and capped the list at 15 presets (5 groups of 3).

**0.4.0 changelog:** Rebuilt Feedback (closed-loop cabinet/harmonic roar), Fat (transformer hysteresis + 8x Class-A
Triode ADAA + mono-safe low/chest/air weight + linear NY crush + stereo width), and Tone (coupled pre-voicing + damped
speaker LPF + Baxandall tilt & cab/presence bells); added Trash (post-AGC analog degradation with Mulberry32 parity,
index 7, ParameterID v4, `stateVersion = 4`; 0.4.1 removed magnetic dropouts and lowered tape hiss to 1/4); added live
telemetry (`fbFreq`, `dropout`, `crackle`, `sag`), billowing chimney smoke/fire and Trash decay visuals, and symmetric
8-slot strip with Trash dial.

One engine, twice: `Source/Engine.h` (the plug-in; header-only, no JUCE, plain doubles) and the site's
`public/dsp/arsonist-core.js`, the same lines in the same order. Both are held to four reference vector sets by
`ArsonistTests` and the site's `tools/arsonist/engine-test.mjs`, agreeing to `<= 1e-8`:

- `Tests/vectors.json`: core drive / tone / output cases (written by the plug-in)
- `Tests/vectors-v3/vectors-v3.json`: feedback, fuel (Fat) and mix cases
- `Tests/vectors-type/vectors-type.json`: all seven clipper curves and live type crossfades
- `Tests/vectors-v4/vectors-v4.json`: 0.4.0+ feedback, fat, tone, trash (including deterministic Mulberry32 PRNG) and sweeps

## Parameters (frozen IDs)

| id | index | version | range | default | what it does |
| --- | --- | --- | --- | --- | --- |
| `drive` | 0 | 1 | 0 .. 100 % | 25 | drive into the 8x oversampled clipper (`+3 dB` at 0, `+42 dB` at 100) with subtle tube rail sag, dynamic cathode bias & subtle zero-EQ-boost low/high analog saturation |
| `tone` | 1 | 1 | 0 .. 100 % | 50 | coupled pre-clipper voicing, damped speaker LPF, post-AGC Baxandall complementary tilt and dynamic cab/presence bells |
| `output` | 2 | 1 | -24 .. +12 dB | 0 | plain output trim after mix |
| `feedback` | 3 | 2 | 0 .. 100 % | 0 | closed-loop pitch-tracked resonant saturator feedback with hard-limited loop and input-excited bloom gate |
| `fuel` | 4 | 2 | 0 .. 100 % | 0 | shown as **Fat**: pre-thump, transformer flux hysteresis, 8x Class-A Triode ADAA, mono-safe sub/chest/air weight, parallel NY crush & mono-safe width |
| `mix` | 5 | 2 | 0 .. 100 % | 100 | latency-aligned (32 samples) wet/dry blend |
| `type` | 6 | 3 | 0 .. 6 (choice) | 0 (`soft`) | curve shape: `soft`, `tube`, `hard`, `fuzz`, `fold`, `rectify`, `crush` |
| `trash` | 7 | 4 | 0 .. 100 % | 0 | 0.4.0. Analog degradation post-AGC: tape wow/flutter, dying-battery sag & velcro sputter, cone rattle, wear EQ, signal-gated hiss & crackle (0.4.1: dropouts removed, hiss at 1/4) |

Continuous parameters snap to `0.1`; `type` is an integer choice `0..6`. `ParameterID` versions (`1, 1, 1, 2, 2, 2, 3, 4`)
preserve AU parameter ordering across releases. State is version `4` (`<ARSONIST>`); v1, v2 and v3 sessions and A/B slots
migrate cleanly with `trash = 0`.

Neutral stages are skipped by branch (never multiplied by zero): when `feedback == 0`, `fuel == 0`, `trash == 0` and
`mix == 100`, only the core drive + tone + loudness-match + ceiling path runs. Smoothed control parameters (`d`, `b`, `f`,
`mx`, `tr`) glide over 30 ms on the engine's internal 16-sample control clock and snap within `1e-5` so inactive stages
switch off cleanly. Filter states below `1e-30` are flushed every tick. Output is bit-identical across arbitrary host
block sizes.

## Signal path (0.4.2)

Per channel, at the host sample rate unless noted. Normalized parameters `d = drive/100`, `t = tone/100`,
`b = feedback/100`, `f = fuel/100`, `mx = mix/100`, `tr = trash/100`. Notation: `pole(hz) = g / (1 + g)` with
`g = tan(pi * min(hz, 0.45 * fs) / fs)`, `db(v) = 10^(v/20)`.

1. **Input guard & latency-aligned dry delay.** NaN becomes 0; values outside `[-64, +64]` clamp. Dry samples enter a
   32-sample ring buffer matching the 8x polyphase resampling latency exactly at every sample rate.
2. **Pre-clipper shaping (interactive with Drive, Fat, Tone).**
   - One-pole HPF at `clamp((20 + 90 d (1 - 0.85 f)) * (0.72 + 0.73 t), 18, 155)` Hz.
   - When `fuel > 0`: pre-clipper low-end thump shelf (`+(4.5 + 3.0 d) fEff` dB at 120 Hz, `fEff = f (1.45 - 0.45 f)`) and
     low-band iron transformer flux-memory hysteresis (see **Fat**).
   - One-pole pre-emphasis high shelf at 900 Hz: `5 d (1 - 0.15 f) + 3 (2 t - 1)(0.35 + 0.65 d)` dB.
3. **Tube power-supply rail sag & dynamic cathode bias.**
   A fast/slow envelope follower (`10 ms` attack, `75 ms` release) on the pre-clipper RMS derives a subtle rail dip
   `rail = 1 / (1 + 0.14 d^2 min(2.5, 0.5 satEnv * sqrt(gain)))` (`effGain = gain * rail`) and dynamic cathode bias shift
   `dynBias = 0.28 d tanh(0.65 satEnv * sqrt(gain))` applied to `soft`, `tube`, and `fuzz` (as well as scaling Fat's 8x
   Triode operating point).
4. **8x oversampled clipper with ADAA, Feedback injection & Stage 4b subtle analog band-edge saturation.**
   - `pre[q] * effGain + fbInject * fbScale` is zero-stuffed and filtered by a 257-tap Kaiser-windowed sinc (`beta = 8.5`,
     cutoff at host Nyquist, run as eight 32-tap phases).
   - The active curve (`type 0..6`) evaluates via first-order antiderivative anti-aliasing (`(F(u1) - F(u0)) / (u1 - u0)`,
     midpoint fallback for `|du| <= 1e-6`).
   - When `fuel > 0`, Fat's asymmetric 8x Class-A Triode + pure even-order `-tanh^2` ADAA stage adds in parallel at 8x.
   - **Stage 4b (0.4.2, skipped strictly when `drive == 0`):** zero-linear-gain (`f(0) = 0, f'(0) = 0`, zero EQ boost)
     odd+even harmonic residuals scaled linearly by smoothed `ana = d`:
     - *High end (8x, pre-decimation):* phase-aligned 1-pole `2.2–16 kHz` band-pass feeds `anaHiSat(u) = 0.07 u (1/sqrt(1 + (1.45 u)^2) - 1) - 0.14 (1.45 u)^2 / (1 + (1.45 u)^2)` followed by a 1-pole `2.2 kHz` post-HPF (preventing HF difference tones from bleeding into sub/bass) before decimation.
     - *Low end (1x, post-decimation, pre-DC-block):* 1-pole `240 Hz` LPF with `1.4 ms` magnetic flux lag (`uLo = lo + 0.30 flux`) feeds `anaLoSat(u) = 0.16 (tanh(1.55 u) - 1.55 u) / 1.55 - 0.15 tanh(1.55 u)^2` followed by a 1-pole `60 Hz` post-HPF.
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
   bell, linear VCA RMS parallel NY density crush (zero 1x clipping), post-sum silky air sheen, mono-safe M/S width, and
   14 Hz DC block (see **Fat**).
8. **Fat-aware loudness match (AGC) & post-AGC Tone shaping.**
   - Stage 8 compares a 300 ms mean-square follower on the latency-aligned input against the wet signal. To preserve Fat's
     added 80–350 Hz low/chest weight while keeping highs open, a 340 Hz high-pass is blended into both detector sidechains
     by `0.76 fEff` (exact broadband RMS at `f = 0`). During Feedback bloom decay, the reference holds via
     `pInRef = max(pInK, 0.50 * fbAmt * fbGate^2 * pInHoldK)` so AGC does not crush sustaining overtones while tapering
     cleanly into silence.
   - Gain is bounded to `[-60, +12]` dB (with non-plain curve guard `min(want, max(2/small, sqrt(pInRef)/0.05))`), rising
     over `15 ms` and falling over `5 ms`, trimmed by `db(-1.5 d + 0.45 fEff + toneComp)`.
   - Stage 8b adds Feedback's mono-safe `< 135 Hz` low-end punch anchor (`0.62 fbAmt * fbLow * trim`) and applies Tone's
     post-AGC Baxandall complementary tilt shelves and dynamic cab/presence bells (see **Tone**).
9. **Trash** (skipped strictly when `trash == 0`). Post-AGC analog degradation driven by a deterministic Mulberry32 PRNG
   (see **Trash**).
10. **Safety ceiling, Mix & Output trim.**
    - $C^1$ transparent soft safety ceiling (`softCeil`): exact identity for `|y| <= 0.88`, smooth `0.88 + 0.26 tanh((|y| - 0.88) / 0.26)`
      above (asymptotic ceiling `1.14`, `+1.1 dBFS`).
    - Latency-aligned wet/dry blend: `dry = (1 - mx)(1 + 0.3 mx)`, `wet = mx (1 + 0.3 (1 - mx))`. At `mix = 0`, the output
      is the dry input 32 samples late times `output` gain (exact).
    - Plain `output` trim (`-24 .. +12 dB`) and protective `[-4.0, +4.0]` guard.

## Feedback (0.4.0)

Rebuilt from 0.2.0's feed-forward synthetic tone into a true **closed-loop pitch-tracked resonant saturator** tuned to the
warm amp-cabinet and singing harmonic overtone band (`140–720 Hz`):

- **Transient-stabilized Hjorth spectral centroid tracker.** From the mono sum of the latency-aligned input, a 65 Hz HPF
  and 2-pole 360 Hz LPF isolate musical fundamentals (`z` and `dz`). Smoothed powers `pCentZ`, `pCentD` (`180 ms`) estimate
  frequency smoothly via `fRaw = clamp((fs / pi) * asin(min(0.99, 0.5 * sqrt(pCentD / (pCentZ + 1e-12)))), 70, 360)`.
  Updates into `fEst` (`tau = 220 ms`) freeze smoothly during percussive transients (`estRate = kEst * (1 - 0.96 *
  smoothstep(0.01, 0.15, hit))`), locking drums/mixes onto a rock-steady cabinet resonance while allowing sustained pitched
  notes to track cleanly to their musical octave (`fTarget = clamp(2 fEst, 140, 720)` Hz) with slow asymmetric glide
  (`650 ms` up, `450 ms` down) that eliminates Doppler pitch-bending swoops.
- **Mono-safe resonant saturator loop.** Post-clipper `ydc[q]` (with 18% stereo cross-feed) passes through a `135–2100 Hz`
  loop band-limiter, an asymmetric harmonic exciter `tanh(1.65 s + 0.24) - tanh(0.24)`, a sample-rate-invariant 2-cycle
  fractional comb delay (`2 fs / fcFb - (latency + 1)` samples, identical L/R delay so `< 150 Hz` correlation stays
  `r = 1.000` with zero phase beating; `8192`-sample ring supporting up to `384 kHz`), and a zero-phase-at-`fcFb` Cytomic
  SVF bandpass (`Q = 1.4 + 1.8 b`, `mixBp = 0.32 + 0.26 b`) blending multi-harmonic comb energy with warm cabinet resonance.
- **Hard-limited loop stability, bloom gate & low-end anchor.** Loop injection
  `fbInject = fbGate * gLoop * fbCeil * tanh(r / fbKnee)` (`gLoop = (1.26 b + 0.16 b^2)(0.85 + 0.35 d)`,
  `fbCeil = clamp(sqrt(pInHold) * effGain * 0.74, 0.05, 0.76)`, `fbKnee = 0.56 fbCeil`, normalized across clipper types via
  `fbScale = 1 / clamp(srel[0], 0.25, 2.0)`) delivers bold harmonic roar from 50% upward without runaway or drowning mix
  transients. `fbGate` opens in `12 ms` when input exceeds `-54 dBFS`, decays cleanly through `bloomHold`
  (`tau = 0.14 + 0.24 b` s, `fbGateT = smoothstep(0.03, 0.72, bloomHold)`, `35 ms` gate release) so notes bloom warmly and
  taper gracefully in short pauses (no stuck silence beeps, `< -60 dBFS` by `2.5 s`, exact zero by `3.5 s`). All feedback
  flows strictly through the saturator + Tone stack (no post-AGC bypass whistle), reinforced by a clean mono-safe `< 135 Hz`
  post-AGC low-end anchor (`0.62 b * fbLow * trim`) that preserves kick/bass punch.

## Fat (`fuel`, 0.4.0)

Rebuilt for overt analog chest/sub girth, rich even-order warmth, open alias-free clarity (`< -79 dBc` worst alias at 5 kHz
/ 48 kHz), and parallel density without low-pass muffling or DC drift. Uses a front-loaded smooth curve
`fEff = f (1.45 - 0.45 f)` so 50% hits boldly:

1. **Pre-clipper thump & iron transformer hysteresis.** `+(4.5 + 3.0 d) fEff` dB low shelf at 120 Hz plus a low-band
   (`260 Hz` L / `290 Hz` R) flux-memory saturator `flux = alpha * flux + (1 - alpha) * lp` (`alpha = exp(-1/(0.0018 fs))`),
   `yXf = (tanh(1.75 (lp + 0.38 flux) + 0.42) - tanh(0.42)) / 1.75`, blended at `0.55 fEff`.
2. **8x Class-A asymmetric Triode + pure even-order ADAA.** Operating-point scaled (`triScale = 1.65 / (1 + 1.15 satEnv * effGain)`)
   to prevent symmetric rail pinning, evaluating `fatTriCurve(w0, bTri) = triCurve(w0 + bTri) - 1.05 tanh(w0)^2` (with
   `triPos = 2.4`, `triNeg = 0.75`, stereo tolerance `bTri = 0.48` L / `0.52` R) via its closed-form continuous
   antiderivative `triAd(w0 + bTri) - 1.05 (w0 - tanh(w0))` at `0.76 fEff` (all saturation runs at 8x ADAA — zero 1x
   full-bandwidth clipping).
3. **Subsonic guard, mono-safe weight & quadratic bass exciter.** 28 Hz HPF protects headroom. A 2-pole 180 Hz mono sum
   (`loM`, soft-saturated via `tanh(1.6 loM) / 1.6`) combines with soft-saturated 145 Hz dry sub
   (`weight = 0.54 fEff loSoft + 0.30 fEff drySoft / max(0.65, agc)`) and a band-limited (`75–340 Hz`) quadratic
   even-harmonic bass exciter (`-0.58 fEff hBass`, phase-aligned with the 8x triode even harmonic).
4. **Chest warmth, linear parallel NY RMS density & post-sum HG-2 Air sheen.** Cytomic SVF chest bell at `230 Hz`
   (`Q = 0.75`, `+5.2 fEff` dB) feeds a strictly downward-compressing **linear VCA RMS** parallel NY bus (`3 ms` attack /
   `75 ms` release vs `350 ms` slow RMS power follower, `gNy = clamp(((sqrt(envNY) + 1e-4) / (sqrt(envSlow) + 1e-4))^-0.68,
   0.16, 1.05)` — zero 1x `tanh` clipping, alias-free) summed at `0.68 fEff` normalized by `1 / (1 + 0.42 fEff)`. A silky
   `8.0 kHz` air shelf (`+4.2 fEff` dB) applied **after** the NY sum keeps highs airy and open without vocal buzz.
5. **Mono-safe stereo dimension & 14 Hz DC block.** In stereo, an elliptical 150 Hz filter tightens sub side energy
   (`-85% fEff`) while opening high side (`+35% fEff`) and adding a 650 Hz first-order all-pass micro-spread (`0.14 fEff`,
   `> 320 Hz`). A 14 Hz DC blocker holds residual DC under `0.0001` (measured `<= 5e-5`).

## Tone (0.4.0)

A coupled hardware-style voicing network spanning pre-clipper, speaker roll-off, and post-AGC Baxandall tilt + presence:

- **Pre-clipper interaction (Stage 2).** `tone` shifts both the pre-HPF (`0.72x` warmer at `t = 0` to `1.45x` tighter at
  `t = 1`) and the 900 Hz pre-emphasis (`-3` to `+3` dB scaled by `0.35 + 0.65 d`), changing which frequencies clip first.
- **Damped speaker low-pass (Stage 6, pre-AGC).** `950 Hz` (`t = 0`) -> `7500 Hz` (`t = 0.5`) -> `18500 Hz` (`t = 1`),
  opened at low drive, with damped Q (`0.62 .. 0.84`) eliminating Gibbs transient spikes at dark settings.
- **Post-AGC Baxandall tilt & dynamic character bells (Stage 8b).** Placed post-AGC so broadband RMS normalization cannot
  fight upper-mid presence at high drive or over-boost bass at dark settings, loudness-balanced by `toneComp`
  (`-1.60 (1 - 2 t)` dB below `0.5`, `-3.00 (2 t - 1)` dB above `0.5`, keeping drums, vocal-synth and fullmix LUFS swing
  under `1.7 LUFS`):
  - Low shelf (`380 Hz`): `+2.4 dB` at `t = 0`, `0 dB` at `0.5`, `-3.8 dB` at `t = 1`.
  - High shelf (`3200 Hz`): `-4.5 dB` at `t = 0`, `0 dB` at `0.5`, `+2.8 dB` at `t = 1`.
  - Dynamic SVF character bells: `250 Hz` (`Q = 0.85`, `+2.1 dB` at `t = 0`) mahogany cabinet warmth below 50%; `2400 Hz`
    (`Q = 1.0`, `+6.5 dB` at `t = 1`) upper-mid presence articulation above 50%. At `t = 0.5` all four post-AGC filters sit
    at exact `0 dB`.

## Trash (0.4.0)

Strictly skipped when `tr == 0 && trAmt == 0`. Runs post-AGC (Stage 9) on a **deterministic, branch-free Mulberry32 PRNG**
seeded to `0xA4501731u` on construction and `reset()` (`6` draws per 16-sample control tick + `2` draws per channel per
sample, bit-identical in C++ `uint32_t` and JS `Math.imul`/`>>> 0`):

- **9a. Tape transport wow & flutter.** Dual continuous sine + smoothed random drift (`0.55–1.20 Hz` wow up to `1.83 ms`,
  `6.2–12.0 Hz` flutter up to `0.28 ms`, plus gentle `0.022 ms` R-channel azimuth wander) over a `2048`-sample ring
  (4-point Lagrange for `dS < 1`, 4-point cubic Hermite for `dS >= 1`).
- **9b. Dying-battery voltage sag (1st-order ADAA) & smooth velcro crossover sputter.** Current draw envelope
  (`10 ms / 85 ms`) sags rail `vSag` down to `0.40`, driving starved-bias `tanh` saturation via first-order `lncosh` ADAA
  (`sAmt = smoothstep(0.15, 1, tr)`, eliminating mid-trash 1x aliasing) and a smooth rational crossover dead-zone
  (`s2 / (s2 + thDead^2)`, `vAmt = smoothstep(0.35, 1, tr)`) with `sagMake = min(1.60, 1 / (0.58 + 0.42 vSag))`.
- **9c. Broken speaker cone rattle.** Low-passed (`180 Hz`) excursion past a dropping threshold (`0.24 - 0.16 cAmt`)
  triggers randomized cone-flap excitation through a `1450 Hz` (`Q = 3.5`) SVF bandpass resonator (`cAmt = smoothstep(0.25, 1, tr)`).
- **9d. Media wear EQ.** Oxide LPF (`18.5 kHz -> 3.6 kHz`), broken-cab `1.3 kHz` (`Q = 1.4`) bell (`+2.6 tr^1.5` dB), and
  gentle `20 -> 40 Hz` sub HPF preserving kick weight.
- **9e. Trash makeup.** Smooth Trash loudness makeup `trMake = db(1.6 tr + 1.7 tr^2)` (tuned in 0.4.0 to keep
  `drums__trash100` within `-1.51 LUFS` of `trash = 0` with dropouts in place). 0.4.1 removes the magnetic tape dropouts
  and loose-jack bursts that shared this stage; their four PRNG draws per tick remain, so every other Trash random stream
  is the same as 0.4.0's. Without the dips, trash 100 runs about `0.7 dB` louder (RMS, drum-and-bass test signal).
- **9f. Signal-gated tape hiss & damped oxide crackle.** Noise gate `ngSm` follows input presence (`env > 0.0012`,
  `40 ms` open, `100 ms` close) so silence decays cleanly to exact zero. Hiss (`320–7500 Hz` band-limited,
  `srNorm = sqrt(fs/48000)`, at `hissLevel = 0.25` of 0.4.0's level since 0.4.1, i.e. `-12 dB`) and Poisson crackle impulses damped through a `2.4 kHz` (`Q = 1.8`) SVF bandpass add authentic
  analog surface noise.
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
- `swell`: feedback bloom intensity (`clamp(sqrt(pFb) / 0.55, 0, 1)`, 0 when feedback is off).
- `fbFreq` (0.4.0): normalized pitch-tracked feedback frequency `log2(fcFb / 140) / log2(720 / 140)`, `0..1`.
- `dropout` (0.4.0): always `0` since 0.4.1 (the dropouts are removed); kept so the vector and golden formats stay the same.
- `crackle` (0.4.0): instantaneous cone-rattle / oxide-crackle activity (`0..1`).
- `sag` (0.4.0): dying-battery rail sag depth (`0..1`).

## Measured (0.4.0)

- **Native <-> Site parity (`ArsonistTests` & `engine-test.mjs`):**
  - `vectors.json`: `4.85e-12`
  - `vectors-v3.json`: `5.11e-12` (feed `2.11e-12`)
  - `vectors-type.json`: `2.87e-12` (feed `1.64e-12`)
  - `vectors-v4.json`: `4.04e-11` (feed `4.90e-13`)
- **Aliasing (5 kHz sine, Blackman-Harris):**
  - `drive 100, 44.1 kHz`: 3rd harmonic `-29.7 dBc`, worst non-harmonic alias **`-74.6 dBc`** at `7800.4 Hz`.
  - `fat 100, drive 50, 48 kHz`: worst non-harmonic alias **`-85.1 dBc`** (`-91.7 dBc` at `44.1 kHz`).
  - `fat 100, drive 100, 48 kHz`: worst non-harmonic alias **`-79.4 dBc`** (`-76.8 dBc` at `44.1 kHz`).
- **Fat (100 Hz sine & real stems, drive 50, fuel 0 -> 100):** 2nd harmonic `-21.1 -> -9.0 dBc` (**`+12.1 dB`**), residual
  DC `3.4e-6`. On `fullmix__fat100`: sub `+4.2 dB`, low `+4.2 dB`, low-mid (150–400 Hz) `+2.7 dB`, air `+0.4 dB`,
  `< 150 Hz` stereo correlation `r = 0.997`. On `vocal-synth__fat100`: air `+0.9 dB`, 10–22 kHz flatness `0.079` (ref `0.062`).
- **Tone (pink noise & real stems, drive 50):** 2.2 kHz upper-midrange rises **`+3.13 dB`** on pink noise (`+3.2 .. +4.1 dB`
  across stems); `tone 0 -> 100` LUFS swing is `+1.67 LUFS` on drums, `+1.41 LUFS` on vocal-synth, `+0.62 LUFS` on fullmix;
  `synth__tone0` peak drops from `-0.4 dBFS` (0.3.2 Gibbs spike) to `-9.8 dBFS` (`click_ratio 1.2`).
- **Feedback (drive 50, feedback 0 -> 100):** rock-steady warm cabinet/harmonic bloom (`140–720 Hz`, zero 2 kHz laser or
  rhythmic pitch-siren); difference energy `-0.7 dB` on drums (`dLUFS +1.19`, `sub -0.3 / low -1.4 dB`), `-1.3 dB` on fullmix
  (`dLUFS +0.53`, `sub +2.9 / low +0.5 dB`); `< 150 Hz` stereo correlation `r = 1.000` (`0.00 dB` mono loss) on all stems;
  `vocal-synth` 1 s silence gap decays cleanly `-20.2 -> -183.2 dB` at `703 Hz`; 20 s sustained input at everything 100 stays
  bounded and decays `< -60 dBFS` by `2.5 s` (`0.0` by `3.5 s`).
- **Trash (drive 50, trash 0 -> 100):** `drums__trash100` loudness delta **`-1.51 LUFS`** (`drums__trash50 -0.36 LUFS`,
  `fullmix__trash100 +1.57 LUFS`), `diff30 -15.3 dB`, `diff100 +0.58 dB`, `trash 50` 5 kHz aliasing `-58.1 dBc @ 48 kHz`
  (`-63.1 dBc @ 44.1 kHz`), silence tail `-224.2 dBFS` at `1.5 s` (`7.0e-18` at `2.5 s`), smoothing worst step `0.0151`.
- **84-render VST3 grid (`tools/render.py`):** 0 NaNs, `bad {}`, max peak `+0.45 dB` (`drums__fat100`), max DC `0.000145`
  (vs `0.008010` in 0.3.2), max `click_ratio 2.52` (vs `3.46` in 0.3.2), worst realtime factor **`rtf = 0.1169`**
  (`synth__all-hot`, `< 0.15` budget), bit-identical (`0.0` diff) across 64 vs 1024 block sizes.
- **Tests:** `ArsonistTests` 1108/1108 passed; `CabinTests` all passed; `engine-test.mjs` all passed; ASan+UBSan `Engine.h`
  stress passed (`8 kHz .. 384 kHz`); `pluginval --strictness-level 10` passed (`SUCCESS`).
