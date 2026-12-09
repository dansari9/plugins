# arsonist

Distortion, by daveydidit. Version 0.1.0. Mono or stereo, 32 samples of latency (reported), VST3 and Standalone on
Linux, AU and VST3 on macOS.

Three controls: **drive** (warm saturation at the bottom, heavy distortion at the top), **tone** (dark to bright) and
**output**. The level coming out follows the level going in whatever the drive, so turning it up changes the sound and
not the volume. Nine factory presets in three groups (warm, crunch, burn), and A/B.

The editor (`Source/ArsonistEditor.cpp`, 1120 x 854, resizable 50-200 %) is the cabin (`Source/Cabin.h`, drawn from
drive, tone, output and what the input is doing) over one row: `< preset >` (the name opens the list), A B, and the three
dials (drag, double-click for the default, click the value to type). The site's panel (`public/js/arsonist-panel.js`) is
the same page.

The sound is described in [DSP.md](DSP.md). The engine (`Source/Engine.h`) is also the site's
(`public/dsp/arsonist-core.js`); `Tests/vectors.json` holds the two together.

## Build

```
cmake -S Arsonist -B Arsonist/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Arsonist/build --target Arsonist_VST3 Arsonist_Standalone ArsonistTests CabinTests
xvfb-run -a Arsonist/build/ArsonistTests
Arsonist/build/CabinTests Arsonist/Tests/golden
```

`ArsonistTests --shot out.png drive tone output [env hit seconds [width [menu]]]` writes the editor as a PNG with its
picture held at that state.

`ArsonistTests --write-vectors` rewrites `Tests/vectors.json` after a deliberate change to the sound; copy it to the
site's `tools/arsonist/vectors.json` and run `node tools/arsonist/engine-test.mjs` there.

## Frozen

`BUNDLE_ID com.dripworks.arsonist`, `PLUGIN_MANUFACTURER_CODE Dwks`, `PLUGIN_CODE Arsn`, AU type `aufx`; the parameter
IDs `drive`, `tone`, `output` and their ranges; the order of the factory presets (hosts recall them by index); the state
format (`<ARSONIST stateVersion="1">`).
