# mince: design

An effect sequencer. One lane per effect, sixteen steps, and every block says what it does and when: you see it before it happens
and as it happens.

Decided and not open: a conventional grid of blocks, close to Effectrix, with the time each block works in written on it (asked for
January 2, 2027, about the abacus face: "way too unconventional", "not functional enough"; before that came a four-lane face and the
Clips face, which was live first), true ASCII and nothing curved about the grid, the gold, the name, no MIDI (a plain insert effect
in every host, permanent), zero added latency, browser version first and then a line-for-line C++ port.

What it answers in Effectrix 2 and Glitch 2 (both manuals were read in full): their grids show which effect is on when, never
what it does; neither draws the sound; playing effects live needs MIDI routing; people lean on Randomize and throw most of it away.

## The face

A grid, 1056 x 752 px: thirteen lanes, one to an effect, over sixteen steps. A block is as long as the effect lasts, and says the
time it works in. The title is proper case, "Mince", as on every editor; the file name is lowercase. `public/js/mince-face.js` in the
site repo is the reference: a pure drawing of the state it is given, on the sheet of `mince-sheet.js`.

Everything but the title, the corner bird and the dials is one of the 95 characters of a keyboard. The picture is typed small, in
a grid of 189 x 94 characters of 5.6 x 8 px; words are 8 px wide as on every editor and stand where they look right. Lines below
are of 8 px.

| Lines | What |
|---|---|
| 2 | header |
| 6 | the steps, 1 to 16 |
| 7-59 | the grid: lane l has the three lines from 8 + 4 l and a line to part it from the next, a step is ten characters, the first at column 21 |
| 63-67 | what comes out |
| 71-72 | what the pointer is on, or what is chosen: its effect, its value, what it does; roll, undo, clear |
| 76-92 | the deck: four dials, swing, pattern, step, mix |

- A block says one thing, in bold: a time wherever there is one (`1/32`, `1/32>1/64` for a run, `3/16`, `2.3s`), or else what it is
  known by: where the filter goes (`200>5.4k`), the pitch of the ring (`440>880`), the bits of crush. What does not fit is said shorter
  (`label(b, rate, room)`), or not at all. It says what really plays, not what was asked for.
- It is divided wherever its time comes round: each repeat, each answer of the echo, each dip of the duck, each turn of the phaser. A
  gate is filled only where it lets sound through.
- White: what is playing, and the box of the block the dials turn. Gold: every other block. Brown: the grid.
- A block that will sit out this time round, or whose lane is off, is dimmed before it is reached.
- A lane's name plays it while it is held; the `o` beside it switches the lane, and is a `-` when it is off. A lane that is held shows
  a block growing under the playhead, in place of its own.
- What comes out is drawn about a middle line. Behind the playhead it is what was heard this time round, ahead of it the forecast,
  dimmer. The loudest moment of the bar coming in is the tallest.
- What a block says has no dial. The other knobs of the lane have, at most four.
- The pattern's letter and the step are the same size.
- Not on this face, on purpose: recording what is held, latch, a redo button (the key is still there), a button for each pattern.

## The forecast

The engine itself, at full rate, on its own thread: the bar before (for what rings on), then the bar, over the last sound heard at
each place. After every edit and at every bar line. Two bars take about 36 ms. Only the newest question waits. Checked in the
browser: within 0.003 of what is then heard, column by column; in the plug-in, within 0.001.

Before anything has been heard it has the demo loop on the site, and a plain beat (`beat()`) in the plug-in. The plug-in keeps what
it hears by its place in the song, in 1/32 quarters, thinned to about 48 kHz (`Capture`), so a jump does not misplace it; silence
after the host stops does not wipe it. With the host stopped every chance is taken to come off, so every block has a picture.

## The lanes

The order is fixed, top to bottom. Each block carries a value for every knob of its lane.

| Lane | Knobs (start) |
|---|---|
| repeat | size 1/4 to 1/64 (1/32), speed up -2 to 2 sizes, pitch -12 to 12 st over the block, fade, chance |
| reverse | size whole 1/4 1/8 1/16 (whole), speed up, pitch, fade (it swells), chance |
| stop | time quick short mid long (long), depth, curve, way stop start dip, chance |
| half | size 1 bar to 1/8 (1/4), speed 1/4 1/3 1/2 2/3 3/4 (1/2), fade, chance |
| gate | size 1/4 to 1/64 (1/32), speed up, open (0 is shut: silence), soft, chance |
| duck | every 1/2 to 1/16 (1/4), depth, length, chance |
| filter | from, to (40 Hz to 15 kHz), reso, type low band high, chance |
| crush | rate, bits, drive, chance |
| ring | from, to (semitones, 8 Hz to 4.2 kHz, said in Hz; 440 to start), mix, type sine square trem, chance |
| phaser | rate (a turn in 4 bars to 1/16; 1/2), depth, centre, feedback, chance |
| mod | rate (as the phaser; 1/4), depth, delay 0.5 to 32 ms, feedback -90 to 90, chance: a flanger when short, a chorus when long |
| echo | time 1/32 to 3/8 (3/16), repeats, tone, level, chance |
| verb | length 0.3 to 7.8 s, then hold; tone, level, chance |

- A repeat as long as its block would repeat nothing, so it drops to a slice that fits twice. The label and the dial say what plays.
- Levels: crush is levelled by `drive ^ -0.37`, the filter by `1 / (1 + 1.3 reso^2)`. No effect may be much louder than what goes
  in.
- Chance is `hash(seed, bar, loop pass, lane, start step)`: it varies inside a looped bar, and two bounces are the same.
- `hold` takes 80 ms of sound, freezes it for the length of its block, then lets it decay over 3 s.

- ring multiplies by a wave that is tuned to a note and glides to another; `trem` is the same at a speed you can count.
- phaser and mod keep to the song, not to the block: two blocks a bar apart are at the same point of the same turn.

## The presets

44 of them in nine groups, in `public/dsp/mince-presets.js`. What they are made by, from what producers say about this kind of plug-in
(their main complaint is presets too busy for a song):

- A preset is one idea in four patterns: A can play all day, B answers it, C does more, D is for the last bar before something new. E
  to H are left empty.
- Most leave the first beat alone, and put what is loudest late in the bar. Repeats roll the snare's beats; a reverse is a swell into
  the next one.
- None jumps in level: on a beat each pattern stays within 4.5 dB over what goes in (6.5 for the last bar of a build) and 14 under,
  by test. Drums, a pad and a full loop were measured by hand as well.
- The first one is a strong gesture that is clear at once.

## The gestures

- Click or drag an empty stretch to paint, either way, up to the next block. Hovering shows the block a click would paint.
- Drag a block sideways to move it, only to where there is room; drag either end to resize it.
- Drag it up or down, from anywhere on it, to turn what is written on it: the time on repeat, reverse, stop, half, gate, duck, phaser,
  mod and echo (up is shorter), both ends of the filter and of the ring together (up is higher), rate on crush, length on verb. The
  press that paints a block can go on to turn it. 20 px a notch, 2 px for each of a hundred, shift ten times finer. The arrow keys do
  the same. It is the only way to turn it: it has no dial (asked for December 31, 2026).
- A size that would not be heard in the block as it is makes the block longer, up to the next block: one step at 1/16 has room for 1/32
  and 1/64, so 1/16 takes two steps and 1/8 takes four. Dragged back within the same press, the block is as long as it was.
- The way a drag sets off, sideways or up, is the way it goes on until it is let go.
- Two clicks on a block that was already there remove it. A block just painted is safe from the second click.
- The dials turn the block in the white box. After a click on a lane's name they turn the whole lane. A new block starts from the
  lane's dials.
- With the pointer on a block, the line under the picture says what it is and that it can be dragged.
- Hold a lane's name and it plays: at once, placed on the beat's grid and picked up part-way, so a loose press lands in time.
- `<` and `>` step through the patterns, A to H and round. A pattern takes over at the next bar line while it plays, at once when
  stopped, and is shown when it is heard; until then its letter is gold, over `next bar`. An empty one starts as a copy of the one
  that plays.
- `roll` writes a new pattern by musical rules (`roll()` in `mince-presets.js`): time bends late in the bar and never on the one, a
  throw lands on a hit, tone and level move on whole beats, two that bend time do not share a step. Lanes that are off keep theirs.
- Losing the window, hiding the tab or stopping lets go of everything. Undo is per stroke, 64 deep, over all eight patterns.

## The engine

`public/dsp/mince-core.js` in the site repo, written to be ported line for line to `mince/Source/Engine.h`.

- The four lanes that move time are pure functions of the clock: where the block began and how it is cut. A block that is edited,
  jumped into or painted under the playhead is picked up as if it had been playing all along, under a 4 ms fade from the old voice.
- `slices()` cuts a block for the engine and for the label. A run to longer slices is one to shorter ones laid from the end.
- A step line belongs to a sample within 0.001 of it (hosts' positions carry rounding). A position that is off by more than
  1/64 of a beat is a jump; less only moves the lines ahead.
- Time blocks leave from the live sound and are back on it by their last sample. Repeats fade into the sound just before the
  slice, so the hit itself is untouched. A reverse with nothing heard yet, or gone from the tape, stays live.
- Each of those lanes has its own tape, of at least 10.5 s: a reverse hears what the repeat above it made.
- Echo has two lines with whole-sample times, so a new time does not re-space what is ringing. Verb is eight lines in doubles.
  Every tail ends in silence on its own sample.
- The same sound, to the bit, whatever the host's block size. All thirteen lanes at once take about 2 % of a core.
- A restart (`reset`) is a new engine without the cost of one: tapes and tails are not wiped, they are marked as from before.
- `mix` glides over 20 ms, as the bypass does in the plug-in.
- A pattern asked for is taken over at the next bar line, or at once inside the first step of a bar: a host's automation at a bar
  line comes up to a buffer late. A bar is four beats from zero.

## The plug-in

- `Mince`, code `Minc`, `Dwks`, `com.dripworks.mince`, `aufx`, no MIDI. Parameters: mix, swing, rate, pattern, one switch for each
  lane, bypass. Append-only: ring, phaser and mod came later and stand after the bypass (`switchOf()`).
- State is flat XML: `patA` to `patH`, plus the seed, preset, `editorWidth`, `stateVersion`. Not what is held. The validator is
  Liven's with its own root tag.
- What crosses to the sound and back holds no lock: one plain struct each way through `Latest` (the newest wins), an atomic for
  each picture column and each held lane (its values packed in 64 bits), and a small queue for what was held (`Source/Feed.h`),
  which nothing reads while the face has no way to record.
- The host's loop: a buffer in which it comes round is cut there, so the wrap lands on its sample.
- The playhead shows while the host plays, or while sound comes in with the host stopped. The first second and a half after a stop
  is not taken for that, or every tail would keep it running.
- No presets of the user's own: the browser version has none, and every host saves its own.
- Every writer changes patterns under the state lock, inside a `Transaction`, and publishes one plain struct of all eight through a
  latest-wins buffer. Hosts restore state from other threads.
- After a stroke, roll or undo: `updateHostDisplay(...withNonParameterStateChanged(true))`, or the project is not marked changed.
- Loading a program is one undo step holding the whole bank, because hosts can automate the program.
- The editor lets go of held lanes when it closes.
- `-ffp-contract=off`, or the vectors will not match on Apple silicon. Smallest size 62.5 %, not 50.

## Milestones

1. **The whole of it in the browser** (done). Its test page, `/mince/play.html`, went when the home page got it.
2. **The plug-in** (built): C++ line for line, processor, editor, tests, CI jobs. Out when vectors match within 1e-8, pluginval 10
   and auval pass, and a loop, a locate, a tempo ramp and two equal bounces are right in Logic and one VST3 host.
3. **The home page** (built): the second plug-in, after Arsonist; Starling's and Liven's window; $19, and one of the six in the bundle.
4. **Release**: the beta pipeline, the spec page, a product in the store.

## Tests

In the site repo: `node --test tools/test/mince.test.mjs` (timing to the sample, each effect against its formula, levels, clicks,
edits, jumps, holds, tails, chance, patterns, and that the pictures are what is played) and `node tools/qa/mince.mjs` (on the home
page, with a real mouse: every gesture, its place there and the four DAW windows; `SIZE=1920x1200` for another window).

In this repo: `MinceTests` (`mince/README.md`): the engine and the face against the site's own output, then the plug-in without a
host, its projects, its forecast, and its window with the same gestures as the site's mouse test.
