# Performance audit: Arsonist, Rust, Pitch, Liven, Starling

Date: 2026-12-17. Source: `monorepo` branch at `a7313ce`. Each plugin folder there matches its own branch head (`arsonist`, `rust-0.2.1`, `pitch-engine2`, `liven`, `starling`). Paths below are relative to the monorepo root.

This was a static code review. Nothing was built, run or timed, so every gain figure is an estimate. The main claims were checked against the code a second time.

## How to read the tags

- **Exact**: the audio stays bit-identical and the visuals stay pixel-identical. These fit the rule "don't change the sound or the look".
- **Verify**: expected to be exact, but it depends on JUCE or CoreGraphics behaviour that has to be checked on a Mac.
- **Changes**: changes something small, which is described. Your call.

## Latency, in one paragraph

Liven and Starling already report 0 samples, and that is correct. Arsonist's 32 samples come from the linear-phase 8x oversampling filter, which the sound depends on (it is also built into the feedback comb). Rust's 2048 samples (at 44.1/48 kHz, only while loss is above 0) are the codec frame, which also shapes the sound. Pitch is the only plugin with latency that could be trimmed. Its High setting carries 128 samples beyond what the formula in its own comment gives, and Ultra carries 32, so High could drop about 3 ms and Ultra about 1 ms. This changes the output in two small, described ways (see Pitch, item 7). Everything else in this report is about CPU, open time and smoothness.

## Step 0: lock in baselines before changing anything

The existing tests can't yet prove that nothing changed:

| Plugin | Audio proof today | Visual proof today | Gap |
| --- | --- | --- | --- |
| Arsonist | Vectors vs. the site at 1e-8 tolerance; `testBlocks` self-consistency | `CabinTests` exact compositor checksums; `--shot` | No bit-exact native audio golden |
| Rust | `renderMacroAudio` SHAs, compared run to run only | `pixels()` SHAs run to run; wagon parity allows 0.25% of pixels to differ | No stored goldens |
| Pitch | None bit-exact | Relative editor hashes | No goldens at all |
| Liven | Null, mask and determinism tests within one build | Pixel hashes within one build; `ReedsGolden.h` uses tolerances | No stored goldens |
| Starling | `testGoldens` (sound and screenshots) plus `testDenseBlocks` | Dirty-cells-equal-full-render check | Goldens only run with GCC 14.2 and are skipped on CI, so they never run on a Mac |

Before the first change, take the current build on your arm64 Mac and render and hash audio: all presets, 44.1/48/96 kHz, mono and stereo, random block sizes, with silent gaps and automation sweeps. Also hash screenshots at 1x and 2x. After every change, the hashes must match exactly.

Do this on arm64 specifically. Arsonist, Rust and Pitch don't build with `-ffp-contract=off`, so the arm64 slice fuses multiply-adds and the x86_64 slice doesn't. The two slices already produce slightly different bits, and a change can be exact on one but not the other. Liven and Starling already pin this.

## Across all five plugins

1. **Link-time optimization.** None of the five links `juce::juce_recommended_lto_flags`. Add it to each plugin target.
   - Gain: guess 0-10% CPU and a smaller binary.
   - Tag: Exact expected. LTO does not change floating-point semantics, because without fast-math the compiler decides contraction per expression. Confirm against the baselines.
   - Do not add `-ffast-math`, `-Ofast`, or a higher `-march`: those change the sound.
2. **Frame pacing.** All five editors animate from a `juce::Timer` at 25-30 Hz, which jitters against the display refresh. Drive the same code from `juce::VBlankAttachment`, drawing every Nth vblank so the frame rate stays the same.
   - Tag: Exact. The frames are the same; only their timing gets even.
3. **Software image blits.** Rust, Pitch and Arsonist draw full `SoftwareImageType` images in `paint()`. On macOS, JUCE most likely copies the whole image into a new CGImage on every draw: 2-13 MB per frame at Retina sizes. This wasn't confirmed: look for `CFDataCreate` or `memmove` under `paint` in Instruments.
   - Fix: use `NativeImageType` for images filled only by direct pixel writes. Keep images that hold rendered text as software images, because CoreText would change the glyph pixels.
   - Tag: Verify.
4. **Skip UI work while the editor is hidden** (`!isShowing()`). Keep advancing any animation clock so the next visible frame is the same. Tag: Exact.
5. **Latency updates from the audio thread.** Rust (`rust/Source/Rust.cpp:564-574`) and Pitch (`pitch/Source/Pitch.cpp:170-178`) call `triggerAsyncUpdate()` from the audio thread when automation changes latency. That posts a message and can block. Set an atomic flag instead, and have a message-thread timer call `setLatencySamples`. Tag: Exact.

## Starling 0.5.4 (latency 0, confirmed)

| # | Change | Area | Where | Gain (guess) | Tag |
| --- | --- | --- | --- | --- | --- |
| 1 | Let the fast batched grain renderer run in **transient and sidechain trigger modes**. Today it only runs in the default trigger mode with no stolen grains, so the other modes read every grain one sample at a time. End each batch just before the next onset. | Audio CPU | `starling/Source/Starling.cpp:1711` | 1.5-2.5x faster grain loop in those modes | Exact. The two paths are already built to be bit-identical, and `testDenseBlocks` checks that. |
| 2 | Read the 4 interpolation taps for **unpitched grains** straight from contiguous memory. They step exactly 1 sample, so the fraction never changes. 13 of the 20 factory presets are unpitched. | Audio CPU | `Starling.cpp:470-484` | 25-35% of the grain loop | Exact |
| 3 | **Cloud recolouring.** Each changed pixel goes through `getPixelColour`/`setPixelColour` with two integer divisions. Instead, precompute the texture-map column and row lookups, write through line pointers, and skip untextured page pixels. | UI | `starling/Source/StarlingEditor.cpp:1340-1375` | 2-4x less recolouring time; matters most at 200% | Exact |
| 4 | Build the **riso texture map** (`sediment()`, about 22.7M noise samples) on a background thread started from the processor, instead of during the first paint. | Open time | `StarlingEditor.cpp:76-104` | 100-300 ms off the first editor open | Exact |
| 5 | **Resizing and opening re-render everything.** Skip empty cells and split recolouring across threads. Option: show the old image scaled during a drag and re-render once at the end. | Open/UI | `StarlingEditor.cpp:1240-1255` | Smoother resizing | Exact (the drag option is Changes: soft during the drag only) |
| 6 | Small items: cache detune ratios while detune is still; interleave the halfband channel loop; build the four `Oversampling` objects once and only reset them in prepare. | CPU/open | `Starling.cpp:636-638, 322-334, 771-775` | Small | Exact |

**Leave alone:** halfband levels updated every sample (pitch-up grains need the history), the feedback oversampling (feedback never fully reaches 0), `-ffp-contract=off`, and `match()`. Also leave the reverb running while it's off: skipping it would change the tail when you switch it back on.

**Proof tools already there:** `testDenseBlocks` (add trigger-mode and unpitched variants), `--bench`, `--renders`, `--screenshot`.

## Arsonist 0.4.0 (latency 32, inherent)

| # | Change | Area | Where | Gain (guess) | Tag |
| --- | --- | --- | --- | --- | --- |
| 1 | **Oversampler loops.** Use mirrored rings so taps need no masking, a polyphase-ordered copy of the coefficients, and run the L and R decimator sums together. Each sum must keep its exact order, and the `acc += h * x` form must stay so arm64 fuses it the same way. | Audio CPU | `arsonist/Source/Engine.h:474-483, 554-561` | 15-35% of engine time | Exact only if the order is kept. Build the proof first: copy `Engine.h` to `Tests/legacy/Engine-0.4.0.h` and require `==` on every sample. |
| 2 | **Noise hash falls off its table.** `hash2` is pre-baked only for x -1..48, y 0..159. The fire and smoke scroll off it within about a minute, and from then on every lookup computes a float `sin` (heavy with fat, feedback or trash up). Add a small memo cache, and share the noise fields between the dry and wet frames. | UI | `arsonist/Source/Cabin.h:84-96`, `Cabin.Data.h:11` | 1-3 ms per frame after the first minute | Exact |
| 3 | **Repaint only the changed rows and cells.** Today one full-width band from the top changed row to the bottom one is repainted, which in calm scenes is nearly the whole cabin. | UI | `arsonist/Source/ArsonistEditor.cpp:555-569` | Large in calm scenes | Exact |
| 4 | **Cache settled math.** `pow`/`tanh`/`sqrt` are recomputed per sample, and about 20 `pow`/`tan`/`sin` per 16 samples, even after the smoothers have stopped. Cache each result keyed by exact equality of its inputs. | Audio CPU | `Engine.h:399-407, 666-667, 836-852, 1017-1050` | 3-10% when fat, feedback or trash are on | Exact |
| 5 | Cache knob stamps, curve dots, grids and text layouts instead of rebuilding them every frame. | UI | `ArsonistEditor.cpp:574-628` | 0.2-1 ms per frame | Exact |
| 6 | **Silence fast path.** Once the engine state stops changing bit-for-bit on silent input, write zeros and only advance the clocks. Trash and an open feedback gate never reach that state, so the check guards itself. | Audio CPU | `arsonist/Source/Arsonist.cpp:101` | Near zero CPU on silent tracks | Exact by construction; medium complexity |
| 7 | `reset()` assigns an 87 KB temporary (`c = Channel()`) on the audio thread after every prepare. Reset the fields in place instead. | Real-time safety | `Engine.h:327-328` | Removes a one-off spike | Exact |

**Leave alone:** the 32-sample latency (the linear-phase 8x resampler, also built into the feedback comb), 8x oversampling, the double-precision ADAA, and the `hash2` volatile path. Any engine change also needs `cabin.js` and `arsonist-core.js` on the site kept in step. The math stays the same, but the code would stop matching line for line.

## Rust 0.2.1 (latency 0, or 2048 at 44.1/48 kHz while loss is above 0)

| # | Change | Area | Where | Gain (guess) | Tag |
| --- | --- | --- | --- | --- | --- |
| 1 | **Wagon 3D scene built on first open.** About 92,000 ray-marched rays are traced on the main thread inside the editor constructor. Build it on a background thread started from `prepareToPlay`, splitting rows across threads. | Open time | `rust/Source/Wagon.h:647-805, 909-913`; `rust/Source/RustEditor.cpp:539` | 0.3-1 s off the first open | Exact |
| 2 | **Delete the unused display feed.** Every sample computes display values (`log10`, 10 divisions, 3 rings, 10 atomic stores), but the editor and tests only ever read `scope.clock` (confirmed). | Audio CPU | `rust/Source/Rust.cpp:484-536, 609` | 5-10% of DSP and 1.2 MB less memory per instance | Exact |
| 3 | **Slow startup kernel.** Four 65,536-point FFTs call `std::polar` inside every butterfly, about 2 million sin/cos calls when the plugin loads. Use a twiddle table built with the same angle expression. It is bit-identical because doubling both terms of the angle is exact in floating point. | Load time | `Rust.cpp:137-173, 300-315` | 40-80 ms down to under 10 ms | Exact |
| 4 | Only draw images that intersect the repaint area, and cache the title glyphs. Option: make the wagon image native. | UI | `RustEditor.cpp:791-810` | 2-4 ms per frame on Retina | Exact (the native image is Verify) |
| 5 | **Wagon frame.** Use per-column tables for the ridge values, skip the frame when hidden, and optionally compute it on a worker thread. | UI | `Wagon.h:959-1917` | About 3 ms down to about 2 ms per frame | Exact (the worker shows each frame one tick later) |
| 6 | **Dead legacy stages.** Rust pins filter type 0 at 20 kHz, the gate at -96 dB and auto-gain off, yet it still runs two filters, the gate envelope and a makeup gain that is always exactly 1.0. | Audio CPU | `rust/Source/Macros.h:302-316`; `Rust.cpp:208-212, 243, 282, 449, 481`; `rust/Source/Codec.h:218-219, 238, 276-294` | About 10% | Exact, except perhaps the sign of exact zeros (-0.0 vs +0.0), which is inaudible |
| 7 | Use `std::nth_element` instead of a full sort in each codec frame, and hoist the `spread()` table out of its loop. | Audio CPU (loss on) | `Codec.h:367-410` | 5-10% of codec time | Exact |
| 8 | Split the coefficient cache by group, so one moving knob doesn't recompute every coefficient set. | Audio CPU (knob moves) | `Rust.cpp:415-430`, `rust/Source/Band.h:40-44` | During automation | Exact |
| 9 | Skip rebuilding the cell grids, and skip host notifications for parameters whose value didn't change. | UI/state | `RustEditor.cpp:737-789`, `Rust.cpp:761` | Small | Exact |

**Latency switching.** The reported latency flips between 0 and 2048 whenever loss crosses 0, from automation or when stepping into or out of presets 25-40. The latency itself is the codec frame, so it stays.
- Exact fixes: set the latency from the message thread (see "Across all five", item 5), and skip `bindSampleRate` when the rate hasn't changed.
- Changes options:
  - Don't reset the DSP when the sample rate and block size are unchanged. This removes a likely click when a host reactivates the plugin, but tails are no longer flushed on those restarts.
  - Always report the latency. This ends the churn, but adds 43 ms at loss 0.

**Leave alone:** the codec latency itself, the 20 ms engage crossfade, the sample-and-hold at crush 0, the 64-tap convolution order, and the wagon `hypot` math.

## Pitch 0.2.0 (latency at 44.1/48 kHz: low 288, medium 432, high 1440, ultra 1824 samples)

| # | Change | Area | Where | Gain (guess) | Tag |
| --- | --- | --- | --- | --- | --- |
| 1 | **Silence fast path.** While the whole analysis window is digital silence, skip analysis and resynthesis and keep only the state bookkeeping. Use a precomputed FFT-of-zeros so the signed zeros match. | Audio CPU | `pitch/Source/core/engine/PitchEngine.cpp:361-407, 851-916` | About 90% while silent | Exact |
| 2 | **Neutral settings.** At 0 st, 0 c and 0 formant (the init preset) the output is already the exact dry delay line, but all the FFT work still runs. Skip frames when this frame and the next few are neutral. | Audio CPU | `PitchEngine.cpp:551-626` | About 100% while parked at neutral | Exact |
| 3 | **Paint path.** Write the opaque fills straight into the bitmap instead of doing a save/clip/fillRect per cell. Option: a persistent native-image mirror. | UI | `pitch/Source/PitchEditor.cpp:474-613` | 2-5 ms per frame at 200% | Exact (the mirror is Verify) |
| 4 | **Dial drags show up to 33 ms late**, because `onValueChange` doesn't refresh the sheet. Call `refreshSheet()` there, and use vblank pacing. | UI | `PitchEditor.cpp:705, 888-930` | Snappier dials | Exact (timing only) |
| 5 | Rewrite the translation loop as a gather so it vectorises. | Audio CPU | `PitchEngine.cpp:695-707` | 5-10% | Exact; check both slices |
| 6 | Small items: drop the redundant `isfinite` pass (the engine already cleans every sample); fold the 1/half scale into the window; skip blank cells on the first paint; cache `audioBreath` per radius; avoid resetting the core twice on the first block. | Mixed | `pitch/Source/Pitch.cpp:262-270`; `RealFFT.h:216-219`; `PitchEditor.cpp:340-416, 604-608`; `PitchEngine.cpp:976, 1078, 1093` | Small | Exact |
| 7 | **Latency trim.** The table at `PitchEngine.cpp:259-264` matches its own comment's formula (lookahead + 2 hops + 1 hop) for low and medium. High carries 128 extra samples and Ultra 32. Removing them saves about 3 ms on High and 1 ms on Ultra. After host compensation the output is identical except for two things: the short handoff when pitch first leaves 0 st (a few samples dry instead of almost-identical wet), and mix automation landing a few samples earlier. Nothing in the code or `spec.json` explains the padding, so check that it wasn't deliberate before cutting it. | Latency | `PitchEngine.cpp:259-264` | High -3 ms, Ultra -1 ms | Changes |
| 8 | Apple vDSP FFT: 2-4x faster FFT, about 15-30% of engine time. Results differ around 1e-7 (about -140 dB). Inaudible, but not bit-exact. | Audio CPU | `RealFFT.h` | 15-30% | Changes |

**Two more things you may want, both behaviour changes:**
- **Locate in Logic.** Pitch doesn't override `AudioProcessor::reset()`, so moving the playhead doesn't clear the engine, and up to one latency window of audio from the old position can leak through.
- **Quality switch.** A quality switch makes a hard cut followed by a 6-38 ms gap while the new core warms up. Pre-filling the new core's input would remove the gap.

**Leave alone:** the window sizes, lookahead and overlap (the floor is 255/383/1151/1663 samples), the double-precision atan2/sin/cos, the Lagrange interpolation, the envelope, and the 30 Hz breathing animation.

## Liven 0.4.3 (latency 0, confirmed)

| # | Change | Area | Where | Gain (guess) | Tag |
| --- | --- | --- | --- | --- | --- |
| 1 | **Idle redraws.** With the transport stopped, the plugin bypassed or the dial at 0, the editor still rebuilds and repaints the whole window every 40 ms, producing an identical image each time (confirmed in code). Skip the frame when `life == 0` and the dial hasn't moved. | UI | `liven/Source/LivenEditor.cpp:231-253, 288-293` | An idle window drops to about zero CPU | Exact (the existing stillness tests cover it) |
| 2 | **Redraw only changed cells.** Today each active frame redraws the full 4224×3008 image at 2x. | UI | `LivenEditor.cpp:85-166, 294-305` | 1.5x to several times less drawing | Exact; moderate work |
| 3 | Build the frame inside `paint()`, only when it's dirty. Dial drags then stop building frames eagerly, and nothing is built while the window is hidden. | UI | `LivenEditor.cpp:201-212` | Smoother drags | Exact |
| 4 | **Silence fast path.** Once the filter and allpass state is exactly zero, skip the lanes, whose terms are all zero. | Audio CPU | `liven/Source/Liven.cpp:92-106`, `liven/Source/Engine.h:295-380` | 50-70% during silence | Exact; prove it with `--render` and `cmp` |
| 5 | **Bypass or mix 0 with the editor closed.** Skip the lanes that are multiplied by 0, but keep the stateful parts running. | Audio CPU | `Engine.h:366-390` | 30-75% while bypassed | Exact |
| 6 | Compute the two interpolation taps as a vector pair. | Audio CPU | `Engine.h:320-337, 400-411` | 5-10% | Exact |
| 7 | Cache the text layouts, and use a table for `pow(f, 5)` in the reed drawing. | UI | `LivenEditor.cpp:144-164`, `liven/Source/Reeds.h:413-508` | Small | Exact; check `--dots` |

Open time: nothing worth changing.

**Side notes:**
- `getTailLengthSeconds()` returns 0, but the wet path rings for up to 150 ms (`liven/Source/Liven.h:26`), so hosts that trim tails could cut it. Reporting 0.15 s would be a Changes item.
- About 64 KB of embedded assets are never used. That only affects binary size.

**Leave alone:** `-ffp-contract=off`, the divides (reciprocal multiplies would change the last bit), drawing at physical-pixel resolution, and the 25 Hz rate.

## Suggested order

1. Baselines on the arm64 Mac (Step 0).
2. Open-time wins: Rust's scene build and startup kernel, and Starling's texture map.
3. UI wins: Liven's idle skip, Arsonist's repaint runs and hash memo, Starling's recolouring, and Rust's clip checks.
4. Exact audio CPU wins: Starling's batched trigger modes, Rust's unused feed and legacy stages, Arsonist's oversampler loop, and the silence fast paths.
5. LTO and vblank pacing.
6. Then any Changes items you choose.
