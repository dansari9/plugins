# arsonist

Distortion, by daveydidit. Version 0.4.2. Mono or stereo, 32 samples of latency (reported), VST3 and Standalone on
Linux, AU and VST3 on macOS.

Eight controls: **type** (seven curves: soft, tube, hard, fuzz, fold, rectify, crush, grouped smooth / sharp / strange),
**drive** (warm saturation at the bottom, heavy distortion at the top, with subtle zero-EQ-boost low-end and high-end
analog harmonic saturation), **feedback** (closed-loop pitch-tracked resonant
saturator bloom), **fat** (transformer flux hysteresis, 8x Class-A Triode ADAA, mono-safe sub/chest/air weight, parallel
NY density & stereo width), **tone** (coupled pre-clipper voicing, damped speaker LPF, Baxandall tilt & cab/presence
bells), **trash** (analog tape wow/flutter, dying-battery sag & velcro sputter, torn speaker cone rattle, wear EQ,
signal-gated hiss & crackle), **mix** (the input against the rest) and **output**. The level coming
out follows the level going in whatever the settings, so turning them up changes the sound and not the volume. Fifteen
factory presets in five groups (warm, crunch, burn, thick, wreck).

0.2.0 added feedback, fuel and mix (and three presets, at the end of the list). 0.2.1 calls the fuel dial **fat** (on
the page and in the host's parameter list); its id is still `fuel`. 0.3.0 added **type** (index 6, ParameterID
version 3). 0.3.1 removed the header peak meter. 0.3.2 removed the header output dB readout. 0.4.0 overhauls
**feedback**, **fat**, and **tone** for bolder analog character, adds **trash** (index 7, ParameterID version 4,
`stateVersion` 4; v1–v3 sessions load with `trash = 0`), replaces the straight chimney beam with billowing turbulent
chimney smoke/fire, and adds live Trash analog decay visuals driven by engine `Feed` telemetry. 0.4.1 removes trash's
magnetic dropouts (with their loose-jack crackle bursts and the cabin's dropout flicker) and lowers its tape hiss to a
quarter (-12 dB); everything else in trash is unchanged. 0.4.2 adds subtle drive-scaled zero-EQ-boost analog harmonic
saturation to both the low end and high end, renames the factory presets around an arson theme, and caps the factory
list at 15 presets (5 groups of 3).

The editor (`Source/ArsonistEditor.cpp`, 1120 x 886, resizable 50-200 %) is the cabin (`Source/Cabin.h`, drawn from the
seven continuous parameters and live engine telemetry: feedback erupts billowing curling smoke and wild fire from the
chimney, fuel makes the building smoke, trash weathers the scene with voltage sag, dropout flicker and crackle sparks,
and mix fades between the dry cabin and the burning one) with the standard header on its top line (title "Arsonist" in
Inter Medium, centred `< preset >` whose name opens the 5-column preset list below it, and `daveydidit`; no A/B on the
page) over one nine-row strip: the type's curve window over `< type >` (the name opens the grouped types list on the
cabin's foot) and seven big dials in symmetric 16-col spacing (drag, double-click for the default, click the value to
type). The site's panel (`public/js/arsonist-panel.js`) is the same page, with a staggered 4-over-3 phone reflow.

The sound is described in [DSP.md](DSP.md). The engine (`Source/Engine.h`) is also the site's
(`public/dsp/arsonist-core.js`); `Tests/vectors.json`, `Tests/vectors-v3/vectors-v3.json`,
`Tests/vectors-type/vectors-type.json` and `Tests/vectors-v4/vectors-v4.json` hold the two together. The picture
(`Source/Cabin.h`) is also the site's (`public/js/arsonist/cabin.js`, `cabin-fx.js`); `Tests/golden` (the design's
reference frames) and `Tests/golden-fx` (the site's grids for feedback, fuel, mix, trash) hold those together.

## Build

```
cmake -S Arsonist -B Arsonist/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Arsonist/build --target Arsonist_VST3 Arsonist_Standalone ArsonistTests CabinTests
xvfb-run -a Arsonist/build/ArsonistTests
Arsonist/build/CabinTests Arsonist/Tests/golden
```

`ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu|types|- [feedback fuel mix [swell [type [level [trash [dropout crackle sag fbFreq]]]]]]]]]`
writes the editor as a PNG with its picture held at that state.

After a deliberate change to the sound: `ArsonistTests --write-vectors` rewrites `Tests/vectors.json` (copy it to the
site's `tools/arsonist/vectors.json`); the 0.2.0 / 0.3.0 / 0.4.0 vectors are written by the site
(`node tools/arsonist/vectors-v3.mjs --write`, `vectors-type.mjs --write`, `vectors-v4.mjs --write`). Then run
`node tools/arsonist/engine-test.mjs` there and `ArsonistTests` here. `Tests/legacy/Engine-0.1.0.h` is 0.1.0's engine as
released; it is never edited.

After a deliberate change to the picture's fx: `node Arsonist/Tests/golden-fx/make.mjs <site checkout>` rewrites the
grids in `Tests/golden-fx` from the site's renderer (`--wide file.bin 400` with `CabinTests --wide file.bin 400`
compares 400 random states byte for byte).

## Frozen

`BUNDLE_ID com.dripworks.arsonist`, `PLUGIN_MANUFACTURER_CODE Dwks`, `PLUGIN_CODE Arsn`, AU type `aufx`; the parameter
IDs `drive`, `tone`, `output` (ParameterID version 1), `feedback`, `fuel`, `mix` (version 2), `type` (version 3),
`trash` (version 4), their order and ranges; the order of the factory presets (hosts recall them by index; new ones go
at the end); the state format (`<ARSONIST>` with one `PARAM` per id, plus root attributes including `preset`, `ab`,
`slotA`, `slotB`, `editorWidth`). `stateVersion` 1 is 0.1.0's (three parameters, three values in an A/B slot), 2 is
0.2.x's (six), 3 is 0.3.x's (seven), 4 is 0.4.0's (eight); v1–v3 sessions load missing parameters at their defaults
(feedback 0, fuel 0, mix 100, type soft, trash 0).
