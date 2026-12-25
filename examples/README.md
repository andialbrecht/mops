# Examples

Twenty-eight complete Lua node types exercising the mops scripting API.

To use any script as a node type, copy the `.lua` file into your user script folder and
bring the mops window back to the front (mops rescans automatically), or paste its code
into a **Script** node and click **Apply**.

| OS | User script folder |
|---|---|
| macOS | `~/Library/Application Support/mops/scripts` |
| Linux | `~/.config/mops/scripts` |
| Windows | `%APPDATA%\mops\scripts` |

Full API reference: [docs/content/script-api.md](../docs/content/script-api.md).

## Patch ideas

Many of these scripts communicate through signal cables:

- **Reactive quartet:** **Life** plays its colony and feeds `pop` into **Pocket**'s
  `energy` inlet so population conducts the drummer, while **Call** trades two-bar
  phrases with **Answer** and **Quantize** takes its root from Call's signal.
- **Rhythm section:** paste the same chord chart into **Walk** and **Ride** (a bass
  player and drummer sharing one form), and cable Walk's `chord` outlet into
  **Quantize** so your playing follows the changes. Swap **Funk** for Walk and **Pocket**
  for Ride at 80 BPM for a slow funk section.

## Generative and chart-driven pieces

| Script | Category | What it does |
|---|---|---|
| `walk.lua` | Generative | Jazz walking bass over a lead-sheet chord chart (`progression`); exports `chord` signal |
| `funk.lua` | Generative | Funk bass on the one over a chord chart; exports `chord` and `one` signals |
| `ride.lua` | Generative | Jazz drummer that reads the chart form, listens to your playing, catches recurring accents, and takes a text kit map |
| `haze.lua` | Generative | Pad that voices a chord chart and holds common tones across changes |
| `drift.lua` | Generative | Five-part polyrhythmic piece over a slow chord cycle; played notes move the root (`root` outlet) |
| `pocket.lua` | Generative | Microtimed drum groove (pushed hats, laid-back snare, ghosts, fills); `energy` inlet, `fill` outlet |
| `euclid.lua` | Generative | Euclidean rhythm on one note with a `hit` signal outlet |
| `bells.lua` | Generative | English change ringing (Plain Hunt, Plain Bob, Rounds) with zero randomness and a `course` outlet |
| `weather.lua` | Generative | Five wandering weather states emitting music, a `sky` signal (0–1), and a wind CC |
| `life.lua` | Generative | Conway's Game of Life as a 16×12 sequencer; played notes plant cells, population leaves on `pop` |

## Interactive and reactive

| Script | Category | What it does |
|---|---|---|
| `call.lua` | Generative | Improvises a two-bar phrase every four bars and describes it as signals for `answer.lua` |
| `answer.lua` | Generative | Listens to `call.lua` signals and replies mirrored, reversed, or echoed on the next bar line |
| `ghost.lua` | Generative | Learns your intervals, rhythm, touch, and register while you play, and plays on when you stop |
| `tape_loop.lua` | Time | Overdubbing MIDI tape loop (1–8 bars) with velocity wear, CC clear, and `wrapped` outlet |
| `bounce.lua` | Time | Dropped-ball note repeats: each bounce sooner, softer, and optionally lower |
| `strum.lua` | Time | Gathers a chord over a short window and strums it lowest or highest first |

## Building blocks

| Script | Category | What it does |
|---|---|---|
| `arp.lua` | Generative | Tempo-synced arpeggiator (up, down, up-down, as played, random) with octave range and latch |
| `quantize.lua` | Pitch | Scale quantizer (nearest, up, down) whose root can follow a signal inlet |
| `chord.lua` | Pitch | Turns every note into a chord with inversions and spread |
| `harmonize.lua` | Pitch | Adds diatonic harmony voices measured in scale degrees |
| `lfo.lua` | Modulation | Tempo-synced LFO sending CCs and a `value` signal outlet |
| `ccmap.lua` | Modulation | Maps one controller onto another with range, curve, and inversion |
| `gate.lua` | Time | Sets note lengths: fixed, or the played length stretched longer |
| `swing.lua` | Time | Pushes off-beat notes toward the triplet; on-beats stay |
| `ratchet.lua` | Chance | Sometimes follows a note with a burst of quick repeats (fade, rise, flat) |
| `mono.lua` | Utility | Monophonic last-note priority with fallback to still-held keys |
| `sustain.lua` | Performance | Per-channel sustain pedal for instruments that ignore CC 64 |
| `repeat.lua` | Performance | Retriggers held notes on the grid (MPC-style note repeat) |

## Testing

All twenty-eight scripts are compiled and exercised against the real C++ engine by
`mops_example_tests` ([tests/ExampleTests.cpp](../tests/ExampleTests.cpp)).
