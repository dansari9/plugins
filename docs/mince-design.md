# mince: design

An effect sequencer. Approved December 30, 2026. Four lanes by what an effect does to the sound, ten words, one window, no
pages. Every block is drawn from the numbers the engine plays, so you can read the sound off the screen.

Decided and not open: the four-lane layout, the name, no MIDI (a plain insert effect in every host, permanent), core first and
the forecast after it, zero added latency, browser version first and then a line-for-line C++ port.

What it answers in Effectrix 2 and Glitch 2 (both manuals were read in full): their grids show which effect is on when, never
what it does; values live on another page; neither draws the sound; playing effects live needs MIDI routing; people lean on
Randomize and throw most of it away.

## The face

132 x 47 cells, 1056 x 752 px. The title is proper case, "Mince", as on every editor; the file name is lowercase.

```
 mince                                <    snare thrower    >                             maxout.cc

              :.        :.        :.        :.        :.       ┊:.        :.        :.
 in                              x%=:.                         ┊         x%=:.
             @#o:.                                @#o@#o:.     @#o:.
             ┸1   ┴    ┴    ┴    ┸2   ┴    ┴    ┴    ┸3   ┴    ┴    ┴    ┸4   ┴    ┴    ┴
                                                               ┊
 ● repeat                                                      ┊                             ● time
                                           ◆        ◆          ┊    \
 · reverse                                    /                ┊     \                 '---- · lock
                                             /   /             ┊      \              .-
 · stop                                     /   /  /           ┊       \            /
                                           /   /  / /          ┊        \          /
 · half                                    1/16>1/64           ┊    1/16           long
                                           ▔▔▔▔▔▔▔▔▔▔          ┊
                                                               ┊
 ● filter                            _..--'                    ┊         ##  ##  ##          ● tone
                              _..--''                          ┊           ##  ##
 · crush               __..--'                                 ┊                             · lock
                       400>open                                ┊         60
                                                               ┊
 · echo                          ooooo     =====     :::::     ·····     %%%%%#xo*+=~-:..··  ● space
 ● verb                          ooooo     =====     :::::     ·····     %%%%%##xo*+=~-::..· ● lock
                                 1/8                           ┊         long
                                                               ┊
 ● gate      \      .-                               ■■■  ■■■  ■■■  ■■■                      ● level
 · duck       \__..-'                                ■■■  ■■■  ■■■  ■■■                      · lock
             deep                                    1/16      ┊
                                                               ┊
              .         :.        :.        :. :.:.:           ┊ ·  .   · . ·.   .·  .· ·
 out                             x%=:.oo  ==   :     ■■■  ■■■  ┊ . ·   :.··  .:·.·:..··.·
             o#o:.                           @@o@@@o @#o  @#o  ┊ :.·      ·.. .  ·   .

 ─ block ─────────────────   ─ pattern ───────────────────────────────   ─ dice ───────────────────
   repeat      chance        a   b◀  c   d   e   f   g   h  swing       mix     amount     roll
   .:::.       .:::.         ■   ■   ■   □   □   □   □   □  .:::.     .:::.      .:::.
   :::::       :::::         ▔                              :::::     :::::      :::::     undo
   ':::'       ':::'         < 1/16 >    · rec    · latch   ':::'     ':::'      ':::'     redo
 1/16>1/64      50                                           54        100        30       clear
```

| Rows | What | Columns | What |
|---|---|---|---|
| 1 | header | 3-14 | the words |
| 3-5 | `in` | 18-113 | sixteen steps of 6 cells |
| 6 | ruler | 117-128 | lane switches and locks |
| 7-14 | time: 7 rows of picture, 1 of values | 3-26 | deck: value and chance dials |
| 16-20 | tone: 4 + 1 | 30-69 | deck: eight pattern letters |
| 22-26 | space: 4 + 1 | 72-83 | deck: swing |
| 28-31 | level: 3 + 1 | 87-113 | deck: dice amount; roll, undo, redo, clear |
| 33-35 | `out` | 117-128 | deck: mix |
| 37-46 | deck | | dials at scale 0.62, 12 cells wide |

## The words

A step holds at most one word per lane. The order is fixed: time, tone, space, level.

| Lane | Word | Picture | Value: notches (default) | Runs from > to |
|---|---|---|---|---|
| time | repeat | one rising tooth a slice | 1/4 1/8 1/16 1/32 1/64 (half a step) | yes |
| | reverse | falls: what was just heard, backwards | whole 1/4 1/8 1/16 (whole) | yes |
| | stop | bends flat, then silent | quick short mid long (long) | no |
| | half | a shallow slope, from the start of each window | 1 bar 1/2 1/4 1/8 (1/4) | no |
| tone | filter | the cutoff's path; down closes the top, up cuts the bottom | 21 positions, read as `lp400`, `open`, `hp400` | yes |
| | crush | a staircase, coarser is more | 10 to 100 (50) | yes |
| space | echo | the throw, then its copies at their true times | 1/16 1/8 3/16 1/4 (3/16) | no |
| | verb | a cloud, as long as it rings | short mid long hold (mid) | no |
| level | gate | open and shut, at true times | 1/8 1/16 1/32 1/64 (1/16) | yes |
| | duck | dips at the block's start, then every beat | 25 50 75 100 (75) | yes |

- A repeat as long as its block would repeat nothing, so it drops to a slice that fits twice, and prints what it plays.
- Chance is 100, 75, 50 or 25. It is `hash(seed, pattern pass, loop pass, lane, start step)`, the loop pass counted from the
  transport's start: it varies inside a looped bar, and two bounces are the same. A block that sits out is drawn hollow.
- `hold` freezes the reverb for the length of its block and then lets it decay.

## The gestures

Sideways is time. Up and down is value.

- Click or drag an empty step to paint, in either direction, up to the next block. Hovering shows the block a click would paint.
- Drag a block to move it, only to where there is room. A block's body never changes its value.
- The selected block has a `◆` at each end: sideways resizes, up and down tilts that end. Direction locks after 4 px, 12 px a notch.
- The dial turns both ends of the selected block, or the brush when nothing is selected.
- Two clicks on a block that was already there remove it. A block just painted is safe from the second click.
- A word is the brush. It keeps its own last value, and touching a block loads the brush with that block's word and value.
- Hold a word and it plays: at once, placed on the beat's grid and picked up part-way, so a loose press lands in time. Slide up
  or down while holding to change the value. `latch` keeps it on until it is clicked again. With `rec`, a hold of 150 ms or
  more is kept as a block on whole steps; a click is not.
- Losing the window, hiding the tab or stopping lets go of everything.
- Undo is per stroke, 64 deep.

## The engine

- A voice is a pure function of the clock: where its block began and how it is cut. A block that is edited, jumped into or
  painted under the playhead is picked up as if it had been playing all along, under a 4 ms fade from the old voice.
- `slices()` cuts a block for the engine and for the face. A ramp to longer slices is one to shorter ones laid from the end.
- A step line belongs to a sample within 0.001 of it (hosts' positions carry rounding). A position that is off by more than
  1/64 of a beat is a jump; less only moves the lines ahead.
- Time blocks leave from the live sound and are back on it by their last sample. Repeats fade into the sound just before the
  slice, so the hit itself is untouched. A reverse with nothing heard yet, or gone from the tape, stays live.
- The tape is a float ring of about 21 s. A reverse reads back twice its length: later, halve its slice until that fits, in the
  function the face shares.

Still to be built, as decided in review:
- Tone: one state-variable filter running all the time, and a small quantise-and-hold crusher with its levels from a table. Not
  Crumb's band, which restarts from nothing on a change.
- Space: two delay lines with whole-sample times, so a new time does not re-space what is ringing. A reverb in doubles with fixed
  line lengths; Starling's cannot be reused as it is (single precision, lengths glide, no freeze).
- Level: gate in 1 ms ramps, half open; duck `1 - depth * (1 - smoothstep(min(1, x / 0.75)))` with a 3 ms attack.
- The host's loop points, so a wrap inside a buffer lands on its sample. A bar is four beats from zero. Patterns and rate change
  at multiples of the longer of a bar and a pattern; at once when stopped.

## The plug-in

- `Mince`, code `Minc`, `Dwks`, `com.dripworks.mince`, `aufx`, no MIDI. Parameters: mix, swing, rate, pattern, time, tone, space,
  level, bypass. Append-only.
- State is flat XML: `patA` to `patH`, plus the seed, locks, dice amount, preset, `editorWidth`, `stateVersion`. Not rec, latch or
  holds. The validator is Liven's with its own root tag.
- Every writer changes patterns under the state lock, inside a `Transaction`, and publishes one plain struct of all eight through a
  latest-wins buffer. Hosts restore state from other threads.
- After a stroke, roll, undo or take: `updateHostDisplay(...withNonParameterStateChanged(true))`, or the project is not marked changed.
- Loading a program is one undo step holding the whole bank, because hosts can automate the program.
- The playing pattern is kept apart from the parameter; `◀` means they differ. Only a click copies into an empty letter.
- Held words come back from the audio thread through a small queue. The editor lets go of them when it closes.
- `-ffp-contract=off`, or the vectors will not match on Apple silicon. Smallest size 62.5 %, not 50.

## Milestones

1. **The time lane in the browser** (done, for trying): engine, face, gestures, `/mince/play.html` in the site repo, linked from
   nowhere. Out when you have played it and the gestures have settled.
2. **The whole engine in the browser**: tone, space, level, chance, swing, eight patterns, loop points; a small C++ port of the clock
   and time lane to prove the two agree early. Out when every word, value and neighbouring pair has a vector, echo copies land
   within a sample, `hold` is silent 10 s after its block, and a copied engine carries on identically.
3. **The whole face in the browser**: four lanes, deck, dice, presets, on the home page. `main.js` needs `LIVE`, `SHOWN`,
   `BACK_SPECS`, `PANEL_LOADERS`, the Logic preset menu, sizing, and its nav list taken from `LIVE` rather than the beta form's.
4. **The plug-in**: C++ line for line, processor, editor, tests, CI jobs. Out when vectors match within 1e-8, pluginval 10 and auval
   pass, and a loop, a locate, a tempo ramp and two equal bounces are right in Logic and one VST3 host.
5. **The forecast**: a second engine draws the coming bar in the faintest characters. Last because it is the riskiest and the
   blocks already say what each step does.
6. **Release**: presets, the beta pipeline, the spec page, the price.

## Tests

In the site repo: `node --test tools/test/mince.test.mjs` (timing to the sample, each word against its formula, clicks, edits, jumps,
holds, and that what is drawn is what is played) and `node tools/qa/mince.mjs` (every gesture with a real mouse; `W=761` for the
home page's size).
