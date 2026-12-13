# arsonist

Distortion, by daveydidit. Version 0.3.2. Mono or stereo, 32 samples of latency (reported), VST3 and Standalone on
Linux, AU and VST3 on macOS.

Seven controls: **type** (seven curves: soft, tube, hard, fuzz, fold, rectify, crush, grouped smooth / sharp / strange),
**drive** (warm saturation at the bottom, heavy distortion at the top), **feedback** (a feedbacker's tone an octave over
the note, swelling in while it sounds), **fat** (fatter: more low end into the clipper, a second clipper, sustain),
**tone** (dark to bright), **mix** (the input against the rest) and **output**. The level coming out follows the level
going in whatever the settings, so turning them up changes the sound and not the volume. Twelve factory presets in three
groups (warm, crunch, burn).

0.2.0 added feedback, fuel and mix (and three presets, at the end of the list). At feedback 0, fuel 0, mix 100 it is
0.1.0 (the same arithmetic: equal to the last bits, 290 dB under the signal or exactly, by compiler), and those are the
values a 0.1.0 session opens with, so old sessions sound as they did. 0.2.1 calls the fuel dial **fat** (on the page
and in the host's parameter list); its id is still `fuel`, and nothing else changed. 0.3.0 adds **type** (index 6,
ParameterID version 3): at type 0 (`soft`) the output is 0.2.1's bit for bit (and 0.1.0/0.2.x sessions open at `soft`). 0.3.1 removes the header peak meter. 0.3.2 removes the header output dB readout.

The editor (`Source/ArsonistEditor.cpp`, 1120 x 886, resizable 50-200 %) is the cabin (`Source/Cabin.h`, drawn from
the six continuous parameters and what the input is doing: feedback stands a column of sparks on the flue, fuel makes the
building smoke, mix fades between the dry cabin and the burning one) with the standard header on its top line (title
"Arsonist" in Inter Medium, centred `< preset >` whose name opens the preset list below it, and
`daveydidit`; no A/B on the page) over one nine-row strip: the type's curve window over `< type >` (the
name opens the grouped types list on the cabin's foot) and six big dials (drag, double-click for the default, click the
value to type). The site's panel (`public/js/arsonist-panel.js`) is the same page.

The sound is described in [DSP.md](DSP.md). The engine (`Source/Engine.h`) is also the site's
(`public/dsp/arsonist-core.js`); `Tests/vectors.json`, `Tests/vectors-v3/vectors-v3.json` and
`Tests/vectors-type/vectors-type.json` hold the two together. The picture (`Source/Cabin.h`) is also the site's
(`public/js/arsonist/cabin.js`, `cabin-fx.js`); `Tests/golden` (the design's reference frames) and `Tests/golden-fx`
(the site's grids for feedback, fuel, mix) hold those together.

## Build

```
cmake -S Arsonist -B Arsonist/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Arsonist/build --target Arsonist_VST3 Arsonist_Standalone ArsonistTests CabinTests
xvfb-run -a Arsonist/build/ArsonistTests
Arsonist/build/CabinTests Arsonist/Tests/golden
```

`ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu|types|- [feedback fuel mix [swell [type [level]]]]]]]`
writes the editor as a PNG with its picture held at that state.

After a deliberate change to the sound: `ArsonistTests --write-vectors` rewrites `Tests/vectors.json` (copy it to the
site's `tools/arsonist/vectors.json`); the 0.2.0 vectors are written by the site (`node tools/arsonist/vectors-v3.mjs
--write`, which also writes `Tests/vectors-v3/vectors-v3.json` here). Then run `node tools/arsonist/engine-test.mjs`
there and `ArsonistTests` here. `Tests/legacy/Engine-0.1.0.h` is 0.1.0's engine as released; it is never edited.

After a deliberate change to the picture's fx: `node Arsonist/Tests/golden-fx/make.mjs <site checkout>` rewrites the
grids in `Tests/golden-fx` from the site's renderer (`--wide file.bin 400` with `CabinTests --wide file.bin 400`
compares 400 random states byte for byte).

## Frozen

`BUNDLE_ID com.dripworks.arsonist`, `PLUGIN_MANUFACTURER_CODE Dwks`, `PLUGIN_CODE Arsn`, AU type `aufx`; the parameter
IDs `drive`, `tone`, `output` (ParameterID version 1), `feedback`, `fuel`, `mix` (version 2), `type` (version 3), their
order and ranges; the order of the factory presets (hosts recall them by index; new ones go at the end); the state
format (`<ARSONIST>` with one `PARAM` per id, plus root attributes including `preset`, `ab`, `slotA`, `slotB`,
`editorWidth`). `stateVersion` 1 is 0.1.0's (three parameters, three values in an A/B slot), 2 is 0.2.x's (six), 3 is
0.3.0's (seven); a version 1 state loads with feedback 0, fuel 0, mix 100, type soft, and a version 2 state loads with
type soft.
