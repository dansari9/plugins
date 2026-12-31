# mince: design

An effect sequencer. One lane per effect, sixteen steps, and every block is a clip with its own sound in it: you see what each
effect does to the sound, before it happens and as it happens.

Decided and not open: the Clips face (chosen December 30, 2026 from ten, after a four-lane face was built and turned down), the
name, no MIDI (a plain insert effect in every host, permanent), zero added latency, browser version first and then a
line-for-line C++ port.

What it answers in Effectrix 2 and Glitch 2 (both manuals were read in full): their grids show which effect is on when, never
what it does; neither draws the sound; playing effects live needs MIDI routing; people lean on Randomize and throw most of it away.

## The face

132 x 47 cells, 1056 x 752 px. The title is proper case, "Mince", as on every editor; the file name is lowercase.
`public/js/mince-face.js` in the site repo is the reference: a pure drawing of the state it is given.

| Rows | What | Columns | What |
|---|---|---|---|
| 1 | header | 3-14 | a lane's name (row 2 of 3) and its dot (row 3) |
| 3 | ruler | 17-128 | sixteen steps of 7 cells, 14 dots |
| 4-33 | ten lanes of 3 rows: a clip's label, then 2 rows of its sound | 4-71 | deck: five dials, 14 apart; the chance is always the fifth |
| 34-36 | `out` | 77-97 | deck: eight patterns, step, swing |
| 37 | rule | 103-113 | deck: roll clear, undo redo, rec, latch |
| 38-45 | deck | 115-126 | deck: mix |

- Behind a lane, faint: the sound as it leaves that lane. In a clip, in the lane's colour: the same, there. White: what is playing.
- After an echo or verb clip: what the effect adds, on its own, wherever it rings, until it is 48 dB down. It wraps with the pattern.
- Behind the playhead is what was heard this time round. Ahead of it is the forecast. After an edit the lanes show the forecast
  everywhere until they are heard again; `out` keeps what was heard.
- The loudest moment of the bar coming in fills a clip.
- A clip with a chance carries a `?`. One that will sit out this time round is drawn hollow before it is reached.

## The forecast

The engine itself, at full rate, on its own thread: the bar before (for what rings on), then the bar, over the last sound heard at
each place. After every edit and at every bar line. Two bars take about 36 ms. Only the newest question waits. Checked in the
browser: within 0.003 of what is then heard, column by column; in the plug-in, within 0.001.

Before anything has been heard it has the demo loop on the site, and a plain beat (`beat()`) in the plug-in. The plug-in keeps what
it hears by its place in the song, in 1/32 quarters, thinned to about 48 kHz (`Capture`), so a jump does not misplace it; silence
after the host stops does not wipe it. With the host stopped every chance is taken to come off, so every clip has a picture.

## The lanes

The order is fixed, top to bottom. Each block carries a value for every knob of its lane.

| Lane | Knobs (start) |
|---|---|
| repeat | size 1/4 to 1/64 (1/32), speed up -2 to 2 sizes, pitch -12 to 12 st over the block, fade, chance |
| reverse | size whole 1/4 1/8 1/16 (whole), speed up, pitch, fade (it swells), chance |
| stop | time quick short mid long (long), depth, curve, way stop start dip, chance |
| half | size 1 bar to 1/8 (1/4), speed 1/4 1/3 1/2 2/3 3/4 (1/2), fade, chance |
| gate | size 1/4 to 1/64 (1/32), speed up, open, soft, chance |
| duck | every 1/2 to 1/16 (1/4), depth, length, chance |
| filter | from, to (40 Hz to 15 kHz), reso, type low band high, chance |
| crush | rate, bits, drive, chance |
| echo | time 1/32 to 3/8 (3/16), repeats, tone, level, chance |
| verb | length 0.3 to 7.8 s, then hold; tone, level, chance |

- A repeat as long as its block would repeat nothing, so it drops to a slice that fits twice. The label and the dial say what plays.
- Levels: crush is levelled by `drive ^ -0.37`, the filter by `1 / (1 + 1.3 reso^2)`. No effect may be much louder than what goes in.
- Chance is `hash(seed, bar, loop pass, lane, start step)`: it varies inside a looped bar, and two bounces are the same.
- `hold` takes 80 ms of sound, freezes it for the length of its block, then lets it decay over 3 s.

## The gestures

- Click or drag an empty stretch to paint, either way, up to the next clip. Hovering shows the clip a click would paint.
- Drag a clip sideways to move it, only to where there is room; drag either end to resize it.
- Drag it up or down, from anywhere on it, to turn what its label says: size on repeat, reverse and gate, speed on half, time on
  stop and echo, depth on duck, both ends of the filter together, rate on crush, length on verb. Up is what turns its dial up. The
  press that paints a clip can go on to turn it. 20 px a notch, 2 px for each of a hundred, shift ten times finer. The arrow keys do
  the same. This is meant to make the first dial unnecessary (asked for December 31, 2026).
- A size that would not be heard in the clip as it is makes the clip longer, up to the next clip: one step at 1/16 has room for 1/32
  and 1/64, so 1/16 takes two steps and 1/8 takes four. Dragged back within the same press, the clip is as long as it was.
- The way a drag sets off, sideways or up, is the way it goes on until it is let go.
- Two clicks on a clip that was already there remove it. A clip just painted is safe from the second click.
- The dials turn the clip that is outlined. After a click on a lane's name they turn the whole lane, and all its clips are outlined.
  A new clip starts from the lane's dials.
- Hold a lane's name and it plays: at once, placed on the beat's grid and picked up part-way, so a loose press lands in time.
  `latch` keeps lanes on, several at once, until each is clicked again. With `rec`, a hold of 150 ms or more is kept as a clip on
  whole steps; a click is not.
- A lane's dot switches it off and on.
- A pattern takes over at the next bar line while it plays, at once when stopped, and is shown when it is heard. An empty one starts
  as a copy of the one that plays.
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
- The same sound, to the bit, whatever the host's block size. About 0.75 % of a core; all ten lanes at once 1.6 %.
- A restart (`reset`) is a new engine without the cost of one: tapes and tails are not wiped, they are marked as from before.
- `mix` glides over 20 ms, as the bypass does in the plug-in.
- A pattern asked for is taken over at the next bar line, or at once inside the first step of a bar: a host's automation at a bar
  line comes up to a buffer late. A bar is four beats from zero.

## The plug-in

- `Mince`, code `Minc`, `Dwks`, `com.dripworks.mince`, `aufx`, no MIDI. Parameters: mix, swing, rate, pattern, one switch for each of
  the ten lanes, bypass. Append-only.
- State is flat XML: `patA` to `patH`, plus the seed, preset, `editorWidth`, `stateVersion`. Not rec, latch or holds. The validator is
  Liven's with its own root tag.
- What crosses to the sound and back holds no lock: one plain struct each way through `Latest` (the newest wins), an atomic for each
  picture column and each held lane (its values packed in 64 bits), and a small queue for what was held (`Source/Feed.h`).
- The host's loop: a buffer in which it comes round is cut there, so the wrap lands on its sample.
- The playhead shows while the host plays, or while sound comes in with the host stopped. The first second and a half after a stop is
  not taken for that, or every tail would keep it running.
- No presets of the user's own: the browser version has none, and every host saves its own.
- Every writer changes patterns under the state lock, inside a `Transaction`, and publishes one plain struct of all eight through a
  latest-wins buffer. Hosts restore state from other threads.
- After a stroke, roll, undo or take: `updateHostDisplay(...withNonParameterStateChanged(true))`, or the project is not marked changed.
- Loading a program is one undo step holding the whole bank, because hosts can automate the program.
- Held lanes come back from the audio thread through a small queue. The editor lets go of them when it closes.
- `-ffp-contract=off`, or the vectors will not match on Apple silicon. Smallest size 62.5 %, not 50.

## Milestones

1. **The whole of it in the browser** (done). Its test page, `/mince/play.html`, went when the home page got it.
2. **The plug-in** (built): C++ line for line, processor, editor, tests, CI jobs. Out when vectors match within 1e-8, pluginval 10 and auval
   pass, and a loop, a locate, a tempo ramp and two equal bounces are right in Logic and one VST3 host.
3. **The home page** (built): the last plug-in, after Pitch; Starling's and Liven's window; $19, and one of the six in the bundle.
4. **Release**: the beta pipeline, the spec page, a product in the store.

## Tests

In the site repo: `node --test tools/test/mince.test.mjs` (timing to the sample, each effect against its formula, levels, clicks,
edits, jumps, holds, tails, chance, patterns, and that the pictures are what is played) and `node tools/qa/mince.mjs` (on the home
page, with a real mouse: every gesture, its place there and the four DAW windows; `SIZE=1920x1200` for another window).

In this repo: `MinceTests` (`mince/README.md`): the engine and the face against the site's own output, then the plug-in without a
host, its projects, its forecast, and its window with the same gestures as the site's mouse test.
