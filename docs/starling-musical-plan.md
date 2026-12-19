# Starling: making it musical

Research and product plan, 2026-12-19. Starling 0.5.4 (`starling/` on `monorepo`, site port `public/dsp/starling-core.js`).

The question: Starling feels too choppy and not musical. What would make it compelling for musicians, for example as a "reverb activator" placed right before a reverb?

## The short version

1. **Starling is built like a lab instrument, and the default proves it.** A new instance opens on *tide*, which plays:
   - 1/16-note grains, 12 per beat;
   - every grain an octave up;
   - each grain scattered up to 900 ms in time;
   - the whole cloud 2.4 beats late, which is off the grid.

   That combination chops a phrase into a shuffled, splice-ridden cloud. The smooth sounds you want are possible today, but they hide at the top of the knobs.
2. **The effects musicians love keep the player's phrase intact and extend it.** Crystallizer splices are 30 ms to 2 s long and act like delay taps: in time, pitched by an octave, reversed, recycled. Il Granello plays "in time with your song". Every beloved unit is tempo-locked, uses octaves (and fifths), gets out of the way while you play, and sounds good the moment it loads.
3. **Measured on a sustained pad, the fix works with the engine we already have.** Long grains (1/2 note), eight-way overlap, no time scatter and no pitch splicing bring the level flutter from **1.16 dB (tide) to 0.32 dB**, the same as the dry pad (0.31 dB).
4. **Product idea: Starling is the bloom before your reverb.** It turns what you play into a sustained, in-key, in-time halo that feeds a reverb. That's three modes plus freeze:
   - **Bloom:** a smooth halo.
   - **Crystal:** pitched, reversed echoes.
   - **Cells:** choppy on purpose, but on the grid.
   - **Freeze:** works across all three.
5. **Biggest missing feature: Duck.** The wet signal should step aside while you play and bloom in the gaps, as Crystallizer's Gate/Duck and Minimal Audio's Lucid do. Second: wet-only low and high cut, so the reverb gets clean material.
6. **Seven knobs on the front, everything else behind a Tweak page.** Starling shows all 41 parameters at once. The loved tools show 6 to 7 controls: Il Granello has 7, Cymatics Dark Sky 6, and Beads was praised for being "free of modes and bloat".
7. **Old sessions stay exactly as they are.** Today's engine becomes the **Dust** mode. New behaviour is appended, and the state loader picks the legacy voicing for any session saved before it, which is the same pattern used for `pitchSnap` and `backwards`.

---

## 1. What we studied

### Soundtoys Crystallizer (the manual, read in full)

**What it is.** A "granular echo synthesizer" descended from the Eventide H3000's **Reverse Shift** algorithm. Sound designer Andrew Schlesinger found that the algorithm with "generous feedback and delay" made "lush 'Crystal-Like' echoes", which became the famous H3000 preset "Crystal Echoes". Its controls:

- **Splice:** 0–2050 ms, the length of each captured slice.
  - The manual warns that below about 30 ms the effect "will not have a discernible pitch and be somewhat metallic", and advises staying above 30 ms to keep pitch.
  - A splice also sets the echo time: "set the Splice control to 1000 ms, Crystallizer will be looking to grab a slice of audio every 1000 ms and there will be approximately a 1000 ms delay".
- **Delay:** 0–2050 ms of fixed extra delay before the effect.
- **Pitch:** ±3600 cents, in 1-cent steps, so it also detunes.
- **Recycle:** feedback from the output to the input, which makes "upward or downward spirals". The manual's classic recipe: splice of 500 ms or more, pitch +1200 and "a decent amount of recycle" gives the "Crystal Echoes" sound.
- **Forward/Reverse:** "reverse … with longer Splice settings and with the Recycle turned up will result in a thick and swirling reverse echo."
- **Threshold + Gate/Duck:** ducking lets the effect "move out of the way while you are playing and then reappear when you stop". Gating lets "swirly, echo wash effects … only appear when you hit a loud note". Tweak menu Attack/Release controls set how fast. Ducking mode (Out, Feedback, or Both) chooses what gets ducked.
- **MIDI sync:** Splice and Delay switch to note values. "The Splice will be forced to restart at each downbeat … similar to how oscillator sync works".
- **Tweak menu:**
  - **Pitch Offset:** the left channel goes down and the right up by the same amount; ±11 cents gives "thick stereo detune".
  - **Splice Offset and Delay Offset:** the right channel's splice or delay runs shorter by a percentage, for stereo.
  - **Smoothing:** the crossfade between splices, 20 ms minimum. Longer settings "impart a very ethereal or washy feeling".
  - **Low Cut and High Cut:** 12 dB/oct, applied to the wet signal only.
  - **Feedback mode:** Mixed, Dual, or Ping-Pong.
- **Input/Output** levels affect only the shifted signal.

**Why it's musical.**
- **It's a delay with character, not a cloud.** Long splices keep the phrase recognisable and place it in time, and sync snaps it to the bar.
- **There's one obvious "wow" recipe.** An octave up with recycle makes cascading octaves.
- **It knows when to shut up.** Duck makes it clear the way for the dry signal.
- **Its stereo comes from offsets, not randomness.**
- **The hidden controls stay hidden.** Everything that isn't the core sound lives behind the Tweak button.

### Il Granello, by Limo Series

Sources: limoseries.com (the product, support and about pages) and the version 1.3.4 "What's new" screen you shared.

**What it is.** One product, priced at €49.90 (€39.90 on sale). It's pitched as "The easiest granular plugin there is":
- "Drop a sample or a video on the screen and Il Granello cuts it into grains, then plays them in time with your song."
- "Seven knobs, up to 64 cells, nothing hidden behind a menu."
- "Open it and play. Pick a preset and it is playing before you touch a knob."
- Over 40 presets in seven categories: texture, rhythmic, ambient, broken, pad, lead and melodic.

**Features from the pages and the 1.3.4 notes:**
- **Per-chop settings.** "Every chop, its own sound": position, grain, space, chaos and every other control can be set per chop, with a link toggle beside each knob that moves either all chops or only the selected one.
- **Slicing.** The sample is sliced into equal parts, on transients, on beats, or by hand, into 8, 16, 32 or 64 cells. "Every cell plays in step and in keys."
- **Shaping.** An ADSR or hand-drawn grain envelope, and a resonant filter.
- **Keyboard.** "White keys only."
- **Pitch.** A time-stretch TUNE control "changes only the pitch, not the speed".
- **Resampling.** "The last 30 seconds" box can be dragged into the DAW as audio.

A third-party spec page (granularsynth.com, read only through search excerpts) lists the knobs as grains, length, position, tune, space, chaos and output, and the modes as Hold, Step and Keys.

**The founder's story** (About page): "I wanted it to be the simplest granular I could imagine, something you open and just play."

**Why it's loved.** Testimonials from charting producers keep saying the same three things:
- **Simplicity:** "the simplicity of the design matched with the power".
- **Ideas:** it "gives me ideas I maybe wouldn't have stumbled upon".
- **Time:** it plays in time.

It's an instrument, not an insert effect, but the lessons carry over: musical units (cells and beats), tempo lock, curated presets, and a handful of knobs.

### What musicians say about the beloved ones

This comes from web research on reviews and forums: Gearspace, KVR, Elektronauts, The Gear Page, Sound On Sound, MusicRadar and others. Quotes come from search excerpts; sources are at the end.

- **Grain length.** The loved pitch-echo tools work in hundreds of milliseconds to seconds: Crystallizer up to 2 s, Eventide Crystals buffers up to 4 s. Very short grains lose pitch.
- **Tempo lock everywhere.** Microcosm, Crystals, Crystallizer, Beads (clocked), Arturia Efx Fragments, Minimal Audio Lucid and Il Granello all lock to tempo. Unsynced granular timing comes up as a complaint.
- **Octaves and fifths, increasingly in key.** Lucid (2026) is sold as "Always in key, in time, and under your control", with 0% randomisation giving perfectly regular grains. Fragments has 15 scales, and Particle 2 added pitch quantising.
- **Ducking.** Lucid's reverb has "built-in ducking to keep granular clouds from masking the dry source". Crystallizer added Gate/Duck and filters "to tame this sometimes unruly effect".
- **Clicks and unpredictability make people sell gear.** About the Microcosm: "the clicks were the thing that made me sell the pedal" and "very difficult to reproduce". The MOOD MkII answered with a smoother Clock, loops that no longer degrade, and a noise-free clock.
- **Fewer controls.** Clouds was discontinued, its designer citing its complexity. Beads was "smaller, more intuitive, sounds better", and Dark Sky gets by on 6 knobs.
- **Almost every beloved unit ends in a reverb or diffuser:** Clouds, Beads, Microcosm, MOOD, Crystals, Descent and Lucid. Shimmer itself is a pitch shifter inside a feedback loop with diffusion, classically +12 semitones with feedback at 0.5 or more (Valhalla's notes).
- **What a reverb wants to be fed:** sustained, stable in pitch, octave or fifth related, soft at the onset, decorrelated in stereo, and low-cut around 200 Hz.

---

## 2. Why Starling sounds choppy today

### 2.1 The default is the choppiest kind of granular

New instances open on preset 05 **tide**, whose values are the parameter defaults (`starling/Source/Starling.cpp`, the presets table):

| Control | Default | What it does |
| --- | --- | --- |
| size | 51.78 ms, in sync mode | a **1/16 note** (150 ms at 100 BPM) |
| density | 24 | **12 grains per beat** |
| pitch | **+12** | every grain an octave up |
| scatter | **45%** | each grain's start is sprayed by up to **900 ms** (`spray = scatter × 20 ms`, line 1213), typically about 180 ms |
| position | 1200 ms | quantised to the grain clock relative to 120 BPM (`position()`, line 1146): **2.4 beats** behind, off the grid |
| feedback | 0 | but `loop()` never goes below **12%** (line 881), so some of the octave-up output is always regranulated |

Short grains taken from scattered moments reorder the phrase about 20 times a second, and every grain is an octave up. The pitch shift itself splices two read taps over a 40 ms window (line 1207), which adds a 25 Hz splice texture. That's the "granular science" sound, not a halo.

### 2.2 The knobs steer you to short, scattered grains

The **size** knob's travel (`sizeTravel` at line 29, `syncIndex` at line 33) puts:

- **half of its range (51%) at 1/64 to a dotted 1/16 note** in sync mode, and below 100 ms in free mode;
- only **19% at a half note or longer**, which is where Crystallizer's classic sound and every pad live.

| Knob | 0% | 25% | 50% | 60% | 75% | 90% | 100% |
| --- | --- | --- | --- | --- | --- | --- | --- |
| free | 0.5 ms | 11 ms | **100 ms** | 221 ms | 682 ms | 2.0 s | 4.0 s |
| sync | 1/64 | 1/32 | **1/16D** | 1/8 | 1/4 | 1/2D | 2 bars |

**Scatter** moves 20 ms per percent, so the first fifth of the knob already reaches 400 ms.

### 2.3 Too much on the front panel

All 41 parameters sit on one 905×836 screen. With that many interacting controls (density, lock, heads, harmony, shape, tilt, band, spectra, space, macros, and more), the good spots are hard to find and hard to repeat. That's exactly the complaint that sank Clouds and the Microcosm.

### 2.4 Measurements

All renders use the site's JS port of Starling's engine at 100 BPM, playing. The test signals are a sustained pad chord, a plucked arpeggio and a legato lead. **Flutter** is the RMS of the 3–30 Hz level movement in dB over a held passage, so it's the audible "chop". These are proxies: nobody has listened to these renders yet.

| Setting | Pad flutter | Lead flutter | Grains sounding |
| --- | --- | --- | --- |
| dry | 0.31 dB | 0.05 dB | |
| **tide (today's default)** | **1.16 dB** | 1.13 dB | 3 |
| tide, pitch 0 and scatter 0 | 0.45 dB | 0.60 dB | 3 |
| choir (smoothest factory preset) | 0.35 dB | 1.19 dB | 20 |
| 1/4 note, ×6 overlap, scatter 3%, pitch 0 | 0.72 dB | 1.64 dB | 6 |
| **1/2 note, ×8 overlap, scatter 3%, pitch 0** | **0.32 dB** | 1.16 dB | 8 |
| the presets with gaps (drift, undertow) | 2.2–2.4 dB, 28–43% gaps | | |

What this says:

- **Pads.** Long, highly overlapped grains without scatter or pitch splicing are as smooth as the dry signal. The engine can already make a halo.
- **Melodies.** Overlapping grains from different moments carry different notes, and they beat against each other, much as a long reverb does. That's why **Duck** (let the wet signal through in the gaps) and **following** (read close behind the playhead) matter so much for melodic material.

---

## 3. The product idea: Starling is the bloom before your reverb

**What it does:** Starling turns what you play into the space around it. It keeps your phrase, sustains it, lifts it by octaves, plays it backwards in time, and hands the reverb a halo instead of a click. That's the "reverb activator": put it on a send in front of any reverb, or on the track before one.

**Three modes, one Freeze**, and each mode remaps the same seven knobs:

| | **Bloom** (new default) | **Crystal** | **Cells** | **Dust** |
| --- | --- | --- | --- | --- |
| For | pads, vocals, guitar, piano: the reverb activator | crystal echoes, reverse swells, risers | rhythmic re-slicing in time | today's Starling (legacy sessions, lo-fi grain) |
| Grains | 1/4 to 2 bars, overlap ×6–8, Hann windows, phase-aligned | 1 to 2 splices of 1/16 to 1 bar, delay taps, 20–200 ms smoothing | the last bar sliced into 8/16/32 cells on beats or transients | today's engine |
| Time | follows close behind the playhead (1/16 to 1/4) | echo time in note values, restarting on the downbeat | steps on the grid | today's |
| Pitch | an octave layer you mix in (shimmer) | per-splice pitch, octaves and fifths, cascading through recycle | per-step pitch and reverse | today's |

**Freeze** works in every mode. It holds the last 1, 2 or 4 beats as a seamless, crossfaded loop that keeps gently evolving, and with MIDI it becomes playable (Starling already transposes grains from held notes).

---

## 4. Specific suggestions, in order

### Phase 1: make the existing engine musical (mapping, defaults, presets; no new DSP)

1. **A new default sound.** Open new instances on a *Bloom* preset:
   - 1/2 note in sync, overlap ×8 (`lock` = overlap), scatter 3%;
   - pitch 0, plus an octave lane at a lower level;
   - the 12% feedback floor removed;
   - wet low cut at 180 Hz;
   - duck at 40% (once item 9 exists).

   *Evidence:* pad flutter 0.32 dB against 1.16 dB for tide. *If you change only one thing, change this.*
2. **Re-map Size to the musical range.**
   - **Sync:** 1/16 to 2 bars across about 85% of the travel, with 1/4 near the centre. 1/64 to 1/32 move to the Dust and Cells modes.
   - **Free:** 20 ms to 4 s, with about 400 ms at the centre.

   *Where:* `sizeTravel`/`syncIndex` (`Starling.cpp`:29, :33) and the site port's `travelFrom`/`syncIndex`.
3. **Make Scatter "Smear", in musical units and on a gentle curve.** Map 0–100% to 0 to 1 beat in sync, or 0–500 ms free, with the first half of the knob covering 0 to about 60 ms. The default is a few percent. *Where:* the `spray` line, `Starling.cpp`:1213.
4. **Put position on the grid.** In sync, read 1/16, 1/8, 1/4, 1/2, 1 bar or 2 bars behind the playhead, quantised to the beat rather than to grain spacing relative to 120 BPM. Bloom follows close (1/16 to 1/4). Crystal echoes a full note value back. *Where:* `position()`, line 1146.
5. **Make overlap the default density.** The engine's `lock = overlap` mode already reads density as ×1 to ×16 grains per size, so changing the size never makes it choppier. In Bloom, set a minimum overlap of ×4.
6. **Make pitch a layer, not a replacement.** Default pitch is 0, and the octave becomes a separate shimmer level: the existing heads/harmony lanes give 0 and +12, and their level gets its own control. Offer a fifth (+7) as an explicit power-interval choice next to the octaves. 0.5.0 removed fifths for being out of tune, but the research is clear that octaves and fifths are the classic intervals; keep thirds out unless a key is set.
7. **Remove the hidden feedback floor in the new voicing.** Feedback at 0 should mean none (`loop()`, line 881). Dust keeps today's 12%.
8. **Write about 24 presets by job, not by technique** (see section 6). Keep today's 20 under a **classic** group. Turn randomisation off by default, as Lucid does.

### Phase 2: the reverb activator (new DSP, about a week each)

9. **Duck / Swell.**
   - **Duck** follows the dry input and lowers the wet signal while you play. Defaults: about 40% depth, 10 ms attack, 400 ms release.
   - Below centre, the same knob becomes **Swell** (gate), so the wet blooms only on loud notes.
   - A Tweak option chooses whether the ducking applies to the output, the feedback, or both.

   *Why:* it's Crystallizer's Gate/Duck and Lucid's ducked reverb, and it solves the beating between notes that the lead measurements show. *Where:* the dry input's envelope is already measured for the onset detector (the `Onset` struct).
10. **Wet low cut and high cut** (12 dB/oct, applied to the wet signal and inside the feedback loop). Defaults: low cut 180 Hz, high cut 12 kHz. This is standard hygiene for anything feeding a reverb. The existing one-knob filter can become **Tone**.
11. **Recycle as a real shimmer loop.** Put the pitch inside a filtered feedback loop, so each pass climbs (or falls) by an octave. That's Crystal Echoes and Valhalla's Shimmer, with high and low cut and a soft limiter in the loop. Recycle up to 90%. Feedback modes: mixed, dual and ping-pong (Crystallizer).
12. **Transient-aware grains (soft onsets).**
    - In Bloom, no grain starts within the first 20–40 ms after an onset, which the onset detector already finds.
    - Grain attacks are at least 25 ms.

    *Why:* the reverb gets tone, not clicks, and clicks are one of the most-cited reasons people sell granular gear.
13. **Stereo from offsets, not randomness.**
    - Left/right detune up to ±25 cents (today's `detuneSpread` stops at ±10).
    - The right channel's size and position shorter by a percentage (Crystallizer's Splice Offset and Delay Offset).
    - Per-lane pan stays, and random pan becomes opt-in.
14. **Freeze, done musically.** Hold a tempo-synced 1, 2 or 4 beats, crossfaded and phase-aligned, with slow drift instead of new randomness. MIDI notes play it. The freeze button lives in the main view.

### Phase 3: the bigger bets

15. **Cells mode** (Il Granello for live input).
    - Capture the last bar and slice it on beats or transients into 8, 16 or 32 cells.
    - Play them back on the grid in patterns, with per-step reverse, octave, repeat and probability.
    - Smear becomes shuffle.

    This is "choppy, but in time and on purpose", which also covers what tide was reaching for.
16. **Modes and a seven-knob front panel** (section 5), with everything else moved to a Tweak page.
17. **Key awareness.** Pick a key and scale or learn it from MIDI, and quantise the harmony layers and Cells' per-step pitch to it. Fixed octaves and fifths stay the safe default: Lucid's own caveat is that on chords it can't detect a pitch and assumes the root.
18. **Capture out.** Like Il Granello's "last 30 seconds" box, let the last 8 s of wet output be dragged into the DAW as audio. Producers resample textures all the time.

---

## 5. Proposed front panel

Seven knobs, two switches and a mode selector, in the house style: knobs, no sliders, true ASCII visuals, no level meter in the header.

| Knob | Bloom | Crystal | Cells |
| --- | --- | --- | --- |
| **Size** | grain length, 1/16 to 2 bars | splice length | cell length |
| **Smear** | time spread and slow drift | splice jitter | shuffle and probability |
| **Shimmer** | octave-layer level (+12, and +24 at the top) | splice pitch: −12, 0, +7, +12, +19, +24 | per-step octave chance |
| **Recycle** | feedback into the halo | the cascade | repeats |
| **Duck** | duck ↔ swell | duck ↔ gate | sidechain-style pump |
| **Tone** | dark ↔ bright, wet only | same | same |
| **Mix** | | | |

The switches are **Freeze** and **Reverse**. The mode selector offers Bloom, Crystal, Cells and Dust.

The **Tweak page** holds everything else: heads, harmony, shape, tilt, band, centre, spectra, space, width, left/right offsets, detune, the internal reverb amount, quality, trigger, onset, and the low and high cut frequencies. The cloud display stays as the hero picture.

---

## 6. Preset plan (about 24 new, grouped by job)

| Group | Presets (working names) |
| --- | --- |
| **before reverb** (internal reverb off, 100% wet, duck on) | pre-verb bloom · pre-verb octave · pre-verb reverse · pre-verb freeze |
| **vocal** | vocal halo · whisper octave · choir lift |
| **guitar** | crystal echoes · reverse crystals · ambient swell (gate) |
| **keys** | piano bloom · felt cloud · rhodes shimmer |
| **pad** | endless pad (freeze, 1 bar) · octave pad · slow tide |
| **rhythm** (Cells) | cells 1/16 · half-time cells · reverse cells · stutter |
| **classic** | today's 20, unchanged (Dust mode) |
| **init** | resets the sound and keeps your freeze buffer, like Il Granello's "init" |

The default for new instances is **pre-verb bloom**.

---

## 7. Keeping old sessions safe

This follows the repo's rules: parameter IDs are frozen, new ones are only appended, and every change goes into both the plugin and the site port.

- **Append, don't change.** Append a `voicing` parameter (Dust = 0, Bloom = 1, Crystal = 2, Cells = 3) plus the new ones: duck amount, attack and release; low and high cut; shimmer level; recycle mode; left/right offsets.
- **New instances.** They default to Bloom.
- **Old sessions.** When the state loader finds a session without `voicing`, it sets Dust, and Dust maps every existing control exactly as today. This is the same pattern as `pitchSnap` and `backwards`. The existing bit-exact goldens and `testDenseBlocks` then prove that Dust is unchanged.
- **Remapped ranges.** The new size, smear and position ranges belong to the new voicings only, so existing automation keeps its meaning in Dust.

## 8. How we'll know it worked

- **Listening sessions** on the same five sources: vocal, electric guitar, piano, pad and drums. Compare Starling into the same reverb against Crystallizer into it, and against the reverb alone.
- **Numbers as guard rails** (the harness used here):
  - Bloom presets stay within 0.1 dB of the dry pad's flutter.
  - No gaps.
  - Wet level matched to within 1 dB of dry.
  - No onsets added beyond the input's.
- **First-minute test.** Load it, play, and see whether it sounds good before you touch a knob. Il Granello's bar: "playing before you touch a knob".

---

## Sources

- Soundtoys, *Crystallizer User's Guide*, version 5: https://www.soundtoys.com/wp-content/uploads/Crystallizer-Manual.pdf (read in full)
- Limo Series, Il Granello: https://www.limoseries.com/product, /support, /about (read in full); the version 1.3.4 "What's new" screen you shared
- Web research, mostly from search excerpts, so the wording is close but not verified page by page:
  - Crystallizer: Magnetic (magneticmag.com/2024/08/soundtoys-crystallizer-review), KVR (kvraudio.com/forum/viewtopic.php?p=8168700)
  - Microcosm: Elektronauts (elektronauts.com/t/hard-time-with-the-microcosm/189978), The Gear Page, KVR, Engadget
  - Chase Bliss MOOD: chasebliss.com/mood, GuitarPedalX (the MkII changes)
  - Clouds and Beads: the Clouds manual (pichenette.readthedocs.io), FACT (the discontinuation), MusicRadar (the Beads review), Synthtopia
  - Valhalla: valhalladsp.com (Supermassive controls, infinite tips, the Shimmer notes)
  - Minimal Audio Lucid: MusicTech, Mixdown, manual.minimal.audio
  - Arturia Efx Fragments: Attack Magazine, CDM
  - Red Panda Particle 2: Sound On Sound, Premier Guitar
  - Output Portal: MusicRadar
  - Granular delay technique: Sound On Sound (soundonsound.com/techniques/understanding-granular-delay)
  - Il Granello spec page: granularsynth.com/il-granello-vst
- Starling code: `starling/Source/Starling.cpp` (lines cited above). Measurements: a JS harness over `public/dsp/starling-core.js` (site repo).
