# Pitch

Pitch shifter by **daveydidit** (version `0.1.0`).

Uses the shared C++17 `PitchCore` / `PitchEngine` DSP core (`Source/core/`) with stepped whole-semitone pitch (`-24..+24 st`), fine cents (`-50..+50 c`), formant shift (`-24..+24 st`), dry/wet mix (`0..100%`), formant mode (`follow` / `free`), and 4-level quality (`ultra` / `high` / `medium` / `low`) with live host latency reporting, plus 16 grouped factory presets and the compact `464 × 368` (`58 × 23`) family ASCII face.

## Frozen Host Identifiers

| Field | Value |
|---|---|
| AU Type / Subtype / Manufacturer | `aufx` / `Ptch` / `Dwks` |
| Bundle ID | `com.dripworks.pitch` |
| Plugin Display Name / Bundle Files | `Pitch` / `pitch.component`, `pitch.vst3` |
| VST3 Audio Module CID | `ABCDEF019182FAEB44776B7350746368` |
| VST3 Component Controller CID | `ABCDEF011234ABCD44776B7350746368` |
| State XML Root Tag | `<PTCH stateVersion="1">` |

## Build & Test

```bash
cmake -S Pitch -B Pitch/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Pitch/build --parallel --target Pitch_VST3 Pitch_Standalone PitchTests
xvfb-run -a Pitch/build/PitchTests
```

Offscreen editor screenshots:

```bash
xvfb-run -a Pitch/build/PitchTests --shots shots 2.0
```
