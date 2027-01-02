# Mince

Effect sequencer (version `0.1.0`): thirteen effects, one lane each, over sixteen steps; a block is as long as the effect lasts
and says the time it works in. The design and its reasons are in `docs/mince-design.md`.

The browser version in `dansari9/plugins-site` is the reference, and this is its port, line for line:

| Here | There |
|---|---|
| `Source/Engine.h` | `public/dsp/mince-core.js` |
| `Source/Presets.h` (table by `Tests/tools/presets.mjs`) | `public/dsp/mince-presets.js` |
| `Source/Sheet.h` | `public/js/mince-sheet.js`, `bigknob.js` |
| `Source/Face.h` | `public/js/mince-face.js` |
| `Source/MinceEditor.cpp` | `public/js/mince-panel.js`, and how `mince-sheet.js` paints |

Only here: `Mince.cpp` (the host's clock, loop and bypass), `Feed.h` (what crosses to the audio thread and back), `Forecast.h`
(the picture of what is coming), `State.cpp` and `Text.h` (projects).

## Frozen

| Field | Value |
|---|---|
| AU type / subtype / manufacturer | `aufx` / `Minc` / `Dwks` |
| Bundle ID | `com.dripworks.mince` |
| Files | `mince.component`, `mince.vst3` |
| Parameters, append-only | `mix swing rate pattern repeat reverse stop half gate duck filter crush echo verb bypass ring phaser mod` |
| State root | `<MINCE stateVersion="1">` |
| Programs, append-only | the order of `presets()` |

## Build and test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DPLUGIN=mince
cmake --build build --parallel
./build/MinceTests
```

`MinceTests engine face plugin state forecast window threads speed` runs the parts named. `MinceTests --shots <dir> 2` draws the window.

After a change to the engine or the face, change the site's first, then:

```bash
node mince/Tests/tools/golden.mjs ../plugins-site/public engine > mince/Tests/EngineGolden.h
node mince/Tests/tools/golden.mjs ../plugins-site/public face > mince/Tests/FaceGolden.h
```
