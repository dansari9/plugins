# Starling 0.6.0

A granular effect by daveydidit (called silt until 0.4.3). Eight seconds of captured main input feed up to 128 stereo grains. The first instance opens **20 bloom** (0.6.0; before, 05 tide, fully wet). Freeze holds the history while grains continue; captured audio is not saved, so after a reopened project or a re-prepare it refills 4 s of input before holding. The front panel is the site's: a 132 × 47 character face (1056×752) with ten knobs, a canopy and a murmuration of starlings that rests in the treetops until the host plays. It scales from 50–200% at a fixed aspect and saves its size. Every other parameter is reached through presets and host automation (**The front panel**, below).

Build with CMake 3.22+, C++17 and JUCE 8.0.15:

```sh
cmake -S Starling -B Starling/build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build Starling/build --config Release --target Starling_AU Starling_VST3 Starling_Standalone StarlingTests
```

For Logic Pro, copy `Starling/build/Starling_artefacts/Release/AU/starling.component` to `~/Library/Audio/Plug-Ins/Components/`, delete an older `silt.component` there (it is the same Audio Unit under its old name and would register twice), restart Logic and validate it in Plug-in Manager. The CI artifact `starling-macos-universal` is one zip holding `starling.component` and `starling.vst3`, only ad-hoc signed: after unzipping it, run `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/starling.component` first. The AU (`aumf`) appears under **MIDI-controlled Effects → daveydidit → Starling**. Route audio to the main input; the optional Side Chain detects transients in **sidechain** trigger mode. Transient and sidechain onsets fire above a −50 dBFS gate. VST3 and Standalone are also built.

**sync** reuses size travel for 1/64 through two bars. Density follows tempo on whole subdivisions per quarter; position follows a ratio of clock spacing referenced to 120 BPM. In sync, density reads in grains per beat and position in beats. The clock locks to host PPQ while playing and free-runs at host BPM (120 without one) while stopped. **shift** changes pitch independently of grain duration and timeline speed; **tape** couples pitch and duration. Scatter distributes readers around position. Alternating streams have a slight size difference and random pan. Overlap gain compensation and filtered, diffused, sub-unity feedback protect levels without a limiter.

The four **macros** are hidden parameters (automation and MIDI CC 1–4). Motion adds scan, jitter, pan spread and backward spray bias; texture changes window/skew, spray slope and size spread; bloom increases feedback, diffusion, reverb size and width (0.8–1.0); chaos adds chromatically snapped pitch randomisation, reverse probability, spray and jitter.

0.2 appends 20 parameters after the frozen 18: scan, lock (free / overlap / tone), heads and harmony, window shape and tilt, reverse, detune and scale, drop, repeat, band / centre / spectra colour, pan or binaural space, width, feedback, a one-knob filter, spray direction and the full onset. Every default reproduces 0.1.0's sound, and ten more factory presets (11–20) use them.

0.3 is a riso "sediment" reskin of the same window: inks by region (input cobalt, grain aqua, window sand, voices lilac, colour pink, space and out coral; the macros aqua, sand, coral and pink), cream text, and the cloud tinted cool to warm from 8 s to now over a faint strata texture. Layout, controls, state and sound are 0.2's.

MIDI note-on fires a grain at its sample offset in every trigger mode. Held notes transpose grains relative to note 60 (**c3**; the midi dot lights while one is held); last-note priority resumes the previous note and velocity when released. Velocity scales level. All-notes-off and all-sound-off clear the shared note stack.

| CC | Smoothed additive macro offset |
| --- | --- |
| 1 | motion, 0–100 percentage points |
| 2 | texture, 0–100 percentage points |
| 3 | bloom, 0–100 percentage points |
| 4 | chaos, 0–100 percentage points |

Offsets clamp at 100%, smooth over 30 ms and never write automation or saved parameters. CC121 clears them; prepare clears notes and offsets.

Oversampling only affects the feedback saturation: it selects preallocated FIR paths there and crossfades changes inside that loop. Grains are not oversampled. Pitch-up grains use Hermite reads from capture levels filtered by 127-tap Kaiser halfbands, with three semitones of headroom before stepping down. Reported latency is always **0 samples**; mix zero is bit-exact dry at every quality, regardless of output trim.

The panel's previous/next and preset list hold the 32 factory presets. The processor can still save and load user presets, as `user nn.xml` in `~/Library/Audio/Presets/daveydidit/silt` on macOS (`~/.config/daveydidit/silt/Presets` on Linux); the folder keeps the old name so presets saved before the rename are still listed. Save, A/B and randomize are no longer on the panel; sessions keep both A/B slots. State v2 saves all 38 parameters, preset identity, both A/B slots and the editor size; v1 sessions load and sound as they did in 0.1.0; captured audio and MIDI offsets are not embedded. The frozen contract is tested in `Tests/StarlingTests.cpp`.

`Source/StarlingReverb.h` is self-contained and marked **STARLING_REVERB: removable**. Remove its setup/process calls and file to remove the FDN; retain `reverbOn` and `reverb` as inert frozen parameters. Bloom's feedback, diffusion and stereo functions remain useful.

On Linux use Ninja and run `xvfb-run -a Starling/build/StarlingTests`. `--core` runs DSP/state regressions; `--editor` runs the front panel's. `--screenshot-face path.png stopped|playing [scale] [time]` renders the panel held at one instant (preset 21 bloom, 8 s by default), the same pixels every run, at 1× (1056×752) or 2× (default); `--screenshot-menu` and `--screenshot-settings` (`path.png [scale]`) open that menu; `--screenshot` and `--screenshot-freeze` (`path.png [scale]`) follow 4.8 s of pad through a playing host (freeze: then held for 1 s). `--loudness`, `--bench` and `--renders /absolute/folder` provide measurements and audio exports. Goldens require the recorded compiler/math/renderer fingerprint and skip on GitHub Actions. Geist Mono is included under the SIL Open Font License in `Assets/Fonts/OFL.txt`; Inter Medium (used for the header title) is included under the SIL Open Font License in `Assets/Fonts/Inter-OFL.txt`.

## The front panel

`Source/Face.h` is a line-by-line port of the site's `js/starling/{face,model,flock,treetops}.js` with no JUCE in it;
`Source/StarlingEditor.cpp` draws its cells and takes the clicks as `js/starling-panel.js` does. Change the site first, then
these. `Tests/FaceGolden.h` holds what the site's own modules give: every preset's knobs and labels, every knob over its
travel, and whole frames cell by cell.

- The birds rest in the treetops while the host is stopped, the plug-in is bypassed or mix is 0, and rise when it plays,
  within 0.6 s. A host that says nothing about its transport counts as playing while sound comes in.
- A session keeps every parameter the panel does not show, and each knob writes only its own. Choosing a preset on the panel
  loads it as the site does, with the parameters the site fixes at the site's values (`fixed` in Face.h: free time, reverb off,
  and so on); a preset chosen in the host keeps its own.

## 0.6.0

Bloom, the first step of `docs/starling-musical-plan.md`: Starling as the bloom before a reverb. Every older session plays
exactly as before.

- **voicing** (appended choice `voicing`: dust, bloom; version hint 6). **Dust** is 0.5.4's engine, bit for bit; every
  session saved before 0.6.0 loads as Dust, with 0.5.4's defaults for anything it lacks. **Bloom** reads the same knobs in
  musical ranges:
  - **size:** 1/16 to 2 bars in notes, 1/4 in the middle; 40 ms to 4 s in time, 400 ms in the middle.
  - **position:** the grains read 1/16, 1/8, 1/4, 1/2, 1 or 2 bars behind the input, on the grid.
  - **density:** x4 to x16 grains per size, always overlapped (tone lock stays).
  - **scatter:** becomes a smear, a cubic share of a beat (notes) or of 500 ms (time).
  - **feedback:** has no 12% floor.
  - **wet low cut:** 12 dB/oct, -3 dB near 125 Hz.
- **shimmer** (appended `shimmer`, 0 to 100%): in Bloom with one head, an octave-up grain every other tick, at that level.
- **Presets:** twelve Bloom presets (20 to 31) in the groups bloom, pre-verb (before a reverb), vocal, keys and pads. The first twenty
  keep their indexes under classic. New instances open on 20 (bloom), as the site opens it: bloom with the parameters the site's face fixes (free size instead of note sync, reverb off). The parameter defaults stay bloom's own values, so a saved session loads as before.
- **Smoothness:** on a held pad, Bloom's level moves about a third as much as 05 tide's (`testBloom`). Its wet level is
  matched to the classic ten (`testLoudness`).
- **Not in the editor:** voicing and shimmer are reached through presets and host automation.

## 0.5.4

- **detune** knob in **voices** (appended float parameter `detuneSpread`, 0–10 cents, default 0, version hint 5): symmetric ±cents dual-Doppler pitch detune on the wet signal right before dry/wet mix with loudness compensation, 30 ms click-free engage ramp, bit-identical bypass at 0, and a symmetric dual-arc dial visualizer.

## 0.5.3

- In tune: phase-coherent grains, tone lock follows input pitch, stutter click-free, ~9% less CPU.

## 0.5.2

- Cleaner, airier octave-shifted grains (8-tap windowed-sinc read).

## 0.5.1

- Shape keeps loudness steady from 0% to 100% (envelope energy compensation) and a transparent true-peak guard; stutter/organ preset trims rebalanced.

## 0.5.0

- **reverse** toggle next to **freeze** on the cloud timeline (appended bool parameter `backwards`, name "Reverse all", version hint 4): when on, every grain plays backwards with buffer bounds that keep reverse reads behind the write head.
- **In-tune pitch**: removed chaos pitch randomisation, detune spread, scale spread snapping, and non-octave harmony intervals (fifth/major/minor now fold to octaves). Voices sit strictly at unison or octaves around the pitch knob (plus user-driven held MIDI notes). The editor hides `detune`, `scale`, and non-octave harmony choices while keeping all parameter IDs registered so old sessions load in tune.
- **Redesigned shape**: 0% is a smooth full-length Hann cloud, 100% is a sharp percussive stutter (fast ≥ 1.5 ms raised-cosine attack, short exponential decay, silent gaps between grains), monotonic in between and never clicky. The window glyph previews the new envelope. Native header is unchanged.

## 0.4.6

- Standardised the header title ("Starling") to Inter Medium (weight 500, 1.8 cells at col 3, row 1) matching Liven. Native Starling has no header dB readout; sound, controls, body meters (`sc` and `out`), identifiers, state tag `<SILT>`, and layout are unchanged from 0.4.5.

## 0.4.5

- Patch version bump aligned with the site release (0.4.5). Native Starling has no header level meter; sound, controls,
  body meters (`sc` and `out`), identifiers, state tag `<SILT>`, and layout are unchanged from 0.4.4.

## 0.4.4

- silt is now **Starling**: the name in the editor's header and in hosts, the bundles (`starling.component`,
  `starling.vst3`), the CMake project and targets, the sources and the CI jobs. Sound, controls and layout are 0.4.3's;
  in the header the preset name, save, A/B and randomize sit four cells further right to make room for the longer name.
- Kept on purpose, so hosts and saved sessions still find the plug-in: the AU codes (`aumf` / `Silt` / `Dwks`), the VST3
  class id JUCE derives from them, the bundle id `com.dripworks.silt`, every parameter ID and version hint, the state
  root tag `<SILT>` and the user preset folder `daveydidit/silt`. Sessions and presets saved by silt open unchanged.
  Remove `silt.component` and `silt.vst3` when installing: they are the same plug-in under the old name.

## 0.4.3

- The preset list: a click on the preset's name lists every factory preset in short groups, the current one inverted, then the user's. A click or return loads and
closes; esc, the name again or a click outside closes; the arrow keys walk the list. The list is the same in gulp, Starling, snap and crumb
(`PresetMenu.h`). Nothing else changed. It replaces the pop-up menu.

## 0.4.2

- **scale** now reads free · semi · chromatic · major · minor · pentatonic, semi by default. free is continuous pitch;
  semi resolves pitch to whole semitones everywhere (the dial lands on them and steps by one with the arrow keys, typed
  values round, host automation plays and reads at its nearest semitone); chromatic, major, minor and pentatonic keep
  semi's whole-semitone pitch and snap the spread that detune and chaos add, per grain, as before. Underneath, scale keeps
  its ID and values (free, chromatic, major, minor, pentatonic) and a new hidden parameter `pitchSnap` (appended, semi /
  free) holds the pitch half: free = scale free + pitchSnap free, semi = scale free + pitchSnap semi, a scale = that
  scale + pitchSnap semi. Sessions, preset files and A/B slots saved before 0.4.2 open with pitchSnap free when their
  pitch lies between semitones (so they sound the same), else semi; their scale is restored as saved.

## 0.4.1

- The macro row (motion, texture, bloom, chaos) is gone from the editor and the window is one row shorter (905 x 819);
  everything under the row moved up one row. The four parameters stay registered, automatable and saved, so sessions
  and host automation load as before; at their default 0 they do nothing, and every factory preset sets them to 0.
  MIDI CC 1-4 still move them, as before.

## 0.4.0

- **shape** and **tilt** are clearly audible across their range, even in dense clouds: shape now also narrows the grain
  window (the whole grain at 0 %, three quarters at 50 %, half at 100 %, square past the flat top), and tilt also
  sharpens the window's long side (up to cubed at ±100 %), so pluck and swell are real. At 0 both are as before.
- The editor's cloud, waveform and clock hold still while no audio flows (silent input and output), as when the host
  stops; the preset name box has a fixed width so `‹` and `›` never move.
