# Liven 0.4.4

Stereo movement for background parts. Five lanes add the same signal to the left and subtract it from the right, leaving the mono sum dry. Accepts mono or stereo input with stereo output. Reports zero latency.

| Dial | Adds |
| --- | --- |
| pitch | Two taps with independent slow pitch wander and faster flutter |
| pan | Short, shallow changes in left/right level |
| delay | Two taps whose time difference drifts slowly |
| phase | The difference between two four-stage allpass sweeps |
| side | Eight fixed taps with a slow change in level |
| mix | Linear gain on the sum of the five lanes |

At 100 % (before `Engine::intensity`) each pitch voice moves up to ±12.5 cents, pan up to ±3.75 dB (±6.0 dB after `intensity`), the delay gap up to ±3.75 ms, the phase sweep ±1.5 octaves around 800 Hz, and side adds 35 % of the centre (54.6875 % after `intensity`; 0.2.0: 1.25 times 0.1.0's depths; presets unchanged).

0.4.4: the five lanes' sum is 1.5625 times as strong at every setting (`Engine::intensity` = 1.25 × 1.25, another 1.25× on top of 0.4.4's initial 1.25×, matching the site), and two background voices ride on the master with no parameters or controls of their own (also scaled 1.25× on top of their initial 10 % and 9 % levels). Detune: one voice 4 cents up and one 4 cents down, each two Hann grains crossfading over a 22 ms delay window, up minus down at 12.5 % of the centre. Chorus: taps at 8.5 ± 1.7 ms (0.37 Hz) and 11.5 ± 2.1 ms (0.53 Hz), their difference through a 5.5 kHz low-pass pole, at 11.25 % of the centre. Both are scaled by how far the five lanes are open (the sum of their gains over the sum at 100 %) and by mix, stay above a 250 Hz high-pass pole, and enter the side signal only, so the mono sum stays dry. The delay line holds 64 ms (16 ms before).

The display shows measured audio-thread activity. Turning off a lane clears its trace. The bottom lane shows the input's centre in grey; the lower mix share of it, by height, turns to the five lane colours. The preset name opens the grouped preset list. The arrows step through factory and user presets. Use A and B to compare settings. Drag, scroll or use the arrow keys on a dial. Double-click to reset it, or select the value to type a percentage.

## Build and check

```sh
cmake -S Liven -B Liven/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build Liven/build --target Liven_VST3 Liven_Standalone LivenTests
xvfb-run -a Liven/build/LivenTests
Liven/build/LivenTests --bench
xvfb-run -a Liven/build/LivenTests --bench-editor
```

Set `FETCHCONTENT_SOURCE_DIR_JUCE` to use a local JUCE 8.0.15 checkout. On macOS, CMake defaults to universal binaries and also builds the AU as `Liven_AU`.

`LivenTests --render in.f32 out.f32 preset=0 rate_hz=48000` renders interleaved stereo float32 in 128-frame blocks. `--screenshot out.png 1056 1 in.f32 1920 mix=50` captures the real editor after 1920 blocks, with optional parameter values; use `-` instead of the input file for a silent feed. `--shot out.png 100 4 2` captures it with the master at 100 after 4 seconds of wind, at 2x.

The editor is the site panel: a 132 x 47 character grid of 8 x 16 px cells (1056 x 752, resizable from half to double) with the reed bed round the master dial. Its header (0.4.3) is the one all the plug-ins share: the title `Liven` in Inter Medium on the left of row 1 (`Assets/Fonts/Inter-Medium.ttf`, weight 500 instanced from `Inter-Variable.ttf`), then `daveydidit` on the right (no output readout or meter); Liven has no presets, so the middle stays empty. `Source/Reeds.h` is a line-by-line port of the site's reed option; `Tests/ReedsGolden.h` holds the site's reed tips and dot counts, regenerated with `node Tests/tools/reeds-golden.mjs <site js dir> > Tests/ReedsGolden.h`, and `LivenTests --dots` against the script's `--dots` diffs every dot.

## State

APVTS XML `VIBRATE`, state version 1. Factory programs are indexed 0–15.

Plugin identifiers are `com.dripworks.vibrate`, AU `aufx/Vbrt/Dwks`, and VST3 category `Fx Modulation`. Parameter IDs are `pitch`, `pan`, `delay`, `phase`, `side`, `mix` and host `bypass`.
