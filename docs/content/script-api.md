---
title: Script API reference
nav: Script API
group: Reference
summary: Complete Lua 5.4 reference for mops scripts — callbacks, events, emitters, ramps, signals, time, harmony, randomness, sandbox, and limits.
order: 60
---

# Script API reference

Complete lookup for mops Lua 5.4 scripts. For a guided introduction, see [Writing scripts](scripting.html).

**Core rules:**
1. Handled events pass through (with mutations) unless you `return false`. Unhandled event types are dropped.
2. Mutate an event to change it; `return false` to drop it; use `emit.*` to add events.
3. Time is in **beats** (quarter note = `1`).
4. Musical constants are plain numbers (`fifth == 7`, `eighth == 0.5`, `mp == 64`).

## Quick index

| Section | Symbols |
|---|---|
| [Lifecycle](#lifecycle) | top level, `on.param`, block execution order |
| [`node`](#node) | `node.name` `.category` `.about` `.role` `.inputs` `.outputs` `.inlets` `.outlets` |
| [`params`](#params) | `Knob` `Toggle` `Choice` `Note` `Channel` `Controller` `Text` `TextArea` · `.range` `.step` `.default` `.unit` `.options` `.tip` |
| [`on` (callbacks)](#on-callbacks) | `on.note` `.release` `.cc` `.bend` `.touch` `.program` `.other` `.signal` `.note_end` `.block` `.param` `.start` `.reset` · `pass` `drop` |
| [Events](#events) | `pitch` `vel` `chan` `at` `port` `down` `held` `number` `value` `status` `data1` `data2` |
| [`emit`](#emit) | `emit.note` `.note_on` `.note_off` `.cc` `.bend` `.touch` `.program` `.signal` |
| [`ramp`](#ramp) | `ramp.cc` `.bend` `.touch` `.signal` `.stop` · curves `"linear"` `"ease_in"` `"ease_out"` `"ease"` |
| [Signals](#signals) | `node.inlets` `node.outlets` `emit.signal` `ramp.signal` `on.signal` |
| [Time & `transport`](#time-and-transport) | `whole` `half` `quarter` `eighth` `sixteenth` `thirty_second` `bar` `ms()` `sec()` `lookahead` · `transport.*` |
| [Constants & pitches](#constants-and-pitches) | intervals, dynamics, CCs, `all`, odds, `note_number()` `note_name()` |
| [`scale`](#scale) | `scale(root, kind)` · `s[d]` `s.size` `s.kind` `s.root` `s.snap()` `s.contains()` |
| [`chord` & `progression`](#chord-and-progression) | `chord.*` · `progression(text)` · `p.bars` `.chords` `.beats` `:at()` `:cycle()` · chord fields |
| [Randomness](#randomness) | `random()` `.seed()` `.low()` `.high()` `.mid()` · `chance()` · `wander()` |
| [Lines, rests & parts](#lines-rests-and-parts) | `rest()` `rest.to()` `now()` `line()` `stop()` `running()` `part.*` |
| [`every` (grids)](#every-grids) | `every(d)` `every(d, fn)` · `s.index` `.bar` `.beat_in_bar` `.phase` `.grid` |
| [Utilities](#utilities) | `log()` `clamp()` `note_number()` `note_name()` `pass` `drop` |
| [Sandbox, limits & errors](#sandbox-limits-and-errors) | Lua 5.4 stdlib, runtime limits, compile/runtime error rules |

## Lifecycle

| Phase | Runs | Allowed |
|---|---|---|
| **Top level** | Once on build | `node.*`, `params.*`, `local` state, `on.*`, `part.*`, `every(d, fn)` |
| **`on.param(name)`** | After build (`name == nil`) and on every numeric param change | Rebuilding derived tables, scales, or charts (runs on audio thread — keep fast) |
| **Handlers / parts** | Per event, block, or grid step | Reading `params.*`, `ms()`/`sec()`, emitting, ramping, resting |

**Execution order within one audio block:**
1. `on.param` → `on.reset` → `on.start` → starting `part.*` voices → `on.block`
2. Interleaved by sample offset: **signals → MIDI events → waking lines / grid steps → ramp steps** (ties broken strictly in that order)

A script must define at least one `on.*` callback or one `part.*` / `every(d, fn)`.

> [!WARNING]
> Do not read `params.*` or call `ms()`/`sec()` at the top level. Top-level `params.x` returns `0` (even for `Text`/`TextArea`); `ms()`/`sec()` raise an error because no tempo exists yet.

## `node`

Optional node metadata (top level only). Misspelled keys or wrong types are compile errors.

| Field | Type | Default | Description |
|---|---|---|---|
| `node.name` | `string` | filename | Display name in Library and canvas |
| `node.category` | `string` | `"Scripts"` | Library group and node accent color |
| `node.about` | `string` | — | Library tooltip |
| `node.inputs` | `string[]` | `{ "in" }` | MIDI input ports |
| `node.outputs` | `string[]` | `{ "out" }` | MIDI output ports |
| `node.inlets` | `string[]` | `{}` | Signal input ports |
| `node.outlets` | `string[]` | `{}` | Signal output ports |
| `node.role` | `"source" \| "sink"` | — | Patch endpoints (library scripts only; invalid in patch `Script` nodes) |

```lua
node.name     = "Split"
node.category = "Routing"
node.outputs  = { "low", "high" }
```

## `params`

Declare one control per assignment at the top level (`params.<id> = <Constructor>`). All constructors take an optional display label (if omitted, the key name is capitalized). Modifiers chain using either `.` or `:`.

### Constructors

| Constructor | UI widget | Read type | Unset default |
|---|---|---|---|
| `Knob(label)` | Continuous slider (`0…1` default range) | `number` | `0` (clamped to range) |
| `Toggle(label)` | Checkbox | `boolean` | `false` |
| `Choice(label)` | Dropdown | `string` | First option |
| `Note(label)` | MIDI note (`0…127`, shown `C-2…G8`) | `number` | `60` (`"C3"`) |
| `Channel(label)` | `1…16` + `all` (`0`) | `number` | `all` (`0`) |
| `Controller(label)` | CC `0…127` shown by name | `number` | `0` |
| `Text(label)` | Single-line text input | `string` | `""` |
| `TextArea(label)` | Multi-line text input | `string` | `""` |

### Modifiers

| Modifier | Arguments | Description |
|---|---|---|
| `.range(lo, hi)` | `number, number` | Min and max bounds |
| `.step(n)` | `number` | Step size (`1` for integers) |
| `.default(v)` | `number \| boolean \| string` | Initial value (accepts note names like `"C3"`) |
| `.unit(s)` | `string` | Unit suffix (`"st"`, `"ms"`, `"beats"`) |
| `.options(...)` | `string, ...` | Entries for `Choice` |
| `.tip(s)` | `string` | Tooltip / hint text |

```lua
params.semis = Knob("Transpose").range(-24, 24).step(1).unit("st")
params.mode  = Choice("Mode").options("up", "down", "random")
params.root  = Note().default("C3")
params.latch = Toggle()
```

- Writing to `params.*` at runtime or declaring the same key twice is an error.
- `Text` and `TextArea` are read once on build (not automatable by macros). Editing them rebuilds the node and triggers `on.param(nil)`.

## `on` (callbacks)

All callbacks are optional and run on the audio thread. Unknown slot names, duplicate declarations, and 2+-character parameter names that shadow API globals (e.g. `function on.note(sixteenth)`) are compile errors. Single-letter names (`p`, `f`, `n`) are allowed.

| Callback | Argument | Trigger |
|---|---|---|
| `on.note(n)` | `note` | Note-on (velocity > 0) |
| `on.release(n)` | `release` | Matching note-off (including velocity-0 note-on) |
| `on.cc(c)` | `cc` | Control change |
| `on.bend(b)` | `bend` | Pitch bend |
| `on.touch(t)` | `touch` | Channel or poly aftertouch |
| `on.program(p)` | `program` | Program change |
| `on.other(e)` | `other` | Any MIDI event without a dedicated handler |
| `on.signal(s)` | `signal` | Incoming value on a signal inlet |
| `on.note_end(e)` | `note_end` | A tagged note emitted by this node ended |
| `on.block(ctx)` | `transport` | Once per audio block |
| `on.param(name)` | `string \| nil` | After build (`nil`) and on every numeric param change |
| `on.start()` | — | Host transport started |
| `on.reset()` | — | Transport stopped, relocated, or graph rebuilt |

Shortcuts (assign directly):
- `on.other = pass` — forward all unhandled MIDI unchanged.
- `on.cc = drop` — discard control changes (`function() return false end`).

**Handler behavior:**
- `return` exits immediately: to emit *and* forward the incoming event, emit without returning `false`; to replace it, emit first and `return false` last.
- `on.release` fires for every note that entered `on.note` (even dropped ones). `return false` in `on.release` is ignored for paired note-offs to prevent stuck notes.
- `on.block` owns at most one line; if it rests or hits the instruction budget, intermediate blocks are skipped rather than queued.

## Events

| Event | Fields |
|---|---|
| `note` | `pitch` (`0…127`), `vel` (`1…127`), `chan` (`1…16`), `at` (beats from block start), `down` (`boolean`), `port` (`0`-based) |
| `release` | `pitch`, `vel` (`0…127`), `chan`, `at`, `held` (beats held), `port` |
| `cc` | `number` (`0…127`), `value` (`0…127`), `chan`, `at`, `port` |
| `bend` | `value` (`-8192…8191`, raw 14-bit), `chan`, `at`, `port` |
| `touch` | `value` (`0…127`), `pitch` (`0…127` or `nil` for channel pressure), `chan`, `at`, `port` |
| `program` | `number` (`0…127`), `chan`, `at`, `port` |
| `other` | `status`, `data1`, `data2`, `chan`, `at`, `port` |

**Note pairing (`NoteRouter`):**
- Transposing, dropping, or rerouting (`chan`, `port`) a note-on automatically applies to its matching note-off, even if controls change while the note is held.
- In `on.release`, `pitch` and `chan` reflect the incoming note; `vel` and `at` are writable, while `pitch`, `chan`, and `port` are read-only (writes warn once and are ignored).
- Writing to `at` shifts the event's time within/past the block (`>= 0`). The matching note-off is **not** shifted with it: a note released before its delayed note-on is due is dropped entirely. To keep it, delay the release by the same amount in `on.release` (as Humanize does).

## `emit`

Every emitter takes a single table. Unknown keys, invalid output ports, or invalid outlets raise an error.

| Call | Required | Optional (with defaults) |
|---|---|---|
| `emit.note` | `pitch`, `dur` | `vel = mf`, `at = 0`, `chan = <current\|1>`, `port = 0`, `tag = nil` |
| `emit.note_on` | `pitch` | `vel = mf`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.note_off` | `pitch` | `vel = 0`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.cc` | `number`, `value` | `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.bend` | `value` | `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.touch` | `value` | `pitch = nil`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.program` | `number` | `at = 0`, `chan = <current\|1>`, `port = 0` |
| `emit.signal` | — | `outlet = <first outlet>`, `value = 1`, `at = 0` |

```lua
emit.note { pitch = "G3", dur = eighth, vel = mf, at = 0, tag = "lead" }
```

- **`pitch`** accepts numbers (`0…127`) or note names (`"C3"`). Fractional `vel` rounds to the nearest integer.
- **`dur`** is beats (`> 0` and `<= lookahead`) or `"gate"`. `"gate"` ties release to the incoming note (valid in `on.note` and in `line()` started from `on.note`; error elsewhere).
- **`chan`** defaults to the handled event's channel, or `1` when there is no incoming event (`part.*`, `every`, `on.signal`, `on.block`).
- **`at`** is a **delay in beats** (`0…lookahead`) from the handled event or current line position. (Compare with incoming `e.at`, which is measured from the start of the audio block.)
- **Ordering:** events emitted at `at = 0` during a handler leave **before** the handled event (useful for sending a CC before a note-on). Use `at = ms(1)` to place them after.
- **`emit.note_on` / `emit.note_off`:** manual pairing; any unclosed notes are released on reset with a warning.

### `on.note_end(e)`

Fires when a note emitted with `tag` (up to 23 characters) finishes.

| Field | Value |
|---|---|
| `e.tag` | Tag string from `emit.note` |
| `e.pitch`, `e.chan`, `e.port` | Pitch, channel, and output port of the ended note |
| `e.why` | `"dur"` (duration elapsed), `"gate"` (trigger note released), or `"off"` (ended by `emit.note_off`) |

```lua
every(bar, function()
  emit.note { pitch = "E1", vel = mp, dur = quarter * 3, tag = "bass" }
end)

function on.note_end(e)
  if e.tag == "bass" then emit.signal { outlet = "done" } end
end
```

Runs as a restable line (`at = 0` is the moment the note ended; `chan` defaults to `e.chan`; `dur = "gate"` is invalid). For gated notes, fires after `on.release`. Does **not** fire for notes cancelled before sounding or on transport stop/relocate/reset.

## `ramp`

Interpolates a controller or signal to `to` over `over` beats.

| Call | Required | Optional (with defaults) |
|---|---|---|
| `ramp.cc` | `number`, `to`, `over` | `from`, `curve = "linear"`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `ramp.bend` | `to`, `over` | `from`, `curve = "linear"`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `ramp.touch` | `to`, `over` | `from`, `curve = "linear"`, `pitch = nil`, `at = 0`, `chan = <current\|1>`, `port = 0` |
| `ramp.signal` | `to`, `over` | `outlet = <first outlet>`, `from`, `curve = "linear"`, `at = 0` |
| `ramp.stop` | — | `{ number, pitch, chan, outlet }` to stop matching ramps, or `ramp.stop()` for all |

**Curves:** `"linear"`, `"ease_in"`, `"ease_out"`, `"ease"`, or `function(x)` taking `x` in `0…1` and returning a number (pure arithmetic only — cannot `rest()` or start/stop ramps).

```lua
ramp.cc { number = modwheel, from = 0, to = 127, over = quarter, curve = "ease_in" }
ramp.stop { number = modwheel }
```

- **Step rate:** up to 128 steps with a 5 ms minimum interval; duplicate quantized values are suppressed; final value is always exact `to`. Steps are scheduled in beats, so tempo changes stretch in-flight ramps.
- **`from` omitted:** starts from the last value a previous ramp on this node sent to that target (or `0` if there was none). Values sent with `emit.*` are not remembered, so pass `from` explicitly after one.
- **Replacement:** starting a new ramp on the same target replaces the active one seamlessly from its current value.
- **Limits & reset:** `over` in `(0, 512]` beats, `at` in `[0, lookahead]` beats, max **16 ramps per node**. Ramps run whether or not the transport is playing; stop/relocate/rebuild clears all ramps and resets remembered `from` values to `0`.

## Signals

Numeric (`double`) control edges between nodes, separate from MIDI cables.

- Declare ports with `node.inlets = { "cue" }` and `node.outlets = { "done" }`.
- Send with `emit.signal { outlet = "done", value = 1, at = 0 }` or `ramp.signal { ... }`. (If `outlet` is omitted, uses the first declared outlet.)
- Receive in `on.signal(s)`:

| Field | Type | Description |
|---|---|---|
| `s.inlet` | `string` | Local inlet name |
| `s.from` | `string` | Sender's `node.name` (or type name), stamped by the graph |
| `s.outlet` | `string` | Sender's outlet name, stamped by the graph |
| `s.value` | `number` | Signal value |
| `s.at` | `number` | Beats from block start |

```lua
node.inlets = { "cue" }
local duck = false

function on.signal(s)
  if s.inlet == "cue" then duck = s.value > 0 end
end

function on.note(n)
  if duck then n.vel = n.vel * 0.7 end
end
```

- Signals execute ahead of MIDI at the same sample offset in topological graph order.
- Signal cables participate in cycle detection (loops are rejected at compile time).
- Receivers must initialize `local` state with sensible defaults (or `params`), as newly added nodes have not received prior signals.

## Time and `transport`

All durations and offsets are in **beats** (quarter note = `1`):

| Constant / Call | Value / Return |
|---|---|
| `whole`, `half`, `quarter` | `4`, `2`, `1` |
| `eighth`, `sixteenth`, `thirty_second` | `0.5`, `0.25`, `0.125` |
| `bar` | Beats per bar (tracks host time signature) |
| `ms(x)` | `x` milliseconds converted to beats at current BPM *(handlers/parts only)* |
| `sec(x)` | `x` seconds converted to beats at current BPM *(handlers/parts only)* |
| `lookahead` | `32` — max scheduling horizon in beats |

Use standard arithmetic for dotted values and tuplets: `quarter * 1.5`, `quarter / 3`, `bar / 5`. (Note: `1/8` is `0.125` beats = a thirty-second, not `eighth`.)

### `transport`

Read-only table updated once per audio block (also passed to `on.block(ctx)`):

| Field | Type | Description |
|---|---|---|
| `transport.playing` | `boolean` | Host transport running |
| `transport.bpm` | `number` | Tempo in BPM |
| `transport.beat` | `number` | Host timeline position at block start (use `now()` for sub-block position) |
| `transport.sig_num` | `number` | Time signature numerator |
| `transport.sig_den` | `number` | Time signature denominator |
| `transport.sample_rate` | `number` | Host sample rate in Hz |

## Constants and pitches

### Intervals (semitones)

| `min2` | `maj2` | `min3` | `maj3` | `fourth` | `tritone` | `fifth` | `min6` | `maj6` | `min7` | `maj7` | `octave` |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |

### Dynamics (velocities)

| `ppp` | `pp` | `p` | `mp` | `mf` | `f` | `ff` | `fff` |
|---|---|---|---|---|---|---|---|
| 16 | 32 | 48 | 64 | 80 | 96 | 112 | 127 |

### Controllers, channel, odds

- **Controllers:** `modwheel` (1), `breath` (2), `foot` (4), `volume` (7), `balance` (8), `pan` (10), `expression` (11), `sustain` (64), `portamento` (65), `sostenuto` (66), `soft_pedal` (67), `legato` (68).
- **Channel:** `all` (`0`).
- **Odds:** `rarely` (`0.1`), `sometimes` (`0.3`), `often` (`0.7`).

### Pitch names

Middle C is **`"C3"` = `60`**. Pitch strings are accepted wherever a pitch is expected, and fields always read back as numbers. For numeric comparisons, convert explicitly with `note_number()`:

```lua
emit.note { pitch = "C3", dur = quarter }
if n.pitch < note_number("C2") then return false end
note_name(61)   --> "C#3"
```

## `scale`

`scale(root, kind)` — `root` is a MIDI number or note name; `kind` is a built-in scale name or a list of semitone offsets (e.g. `{ 0, 1, 5, 7, 8 }`).

| Member | Type / Signature | Description |
|---|---|---|
| `s[d]` | `number` | Pitch for 0-based degree `d`; wraps across octaves (negative degrees go down) |
| `s.size` | `number` | Degrees per octave |
| `s.kind` | `string` | Scale name, or `"custom"` |
| `s.root` | `number` | Root MIDI pitch |
| `s.snap(pitch)` | `number` | Nearest scale tone (ties resolve downward; `.` or `:`) |
| `s.contains(pitch)` | `boolean` | Whether `pitch` belongs to the scale in any octave (`.` or `:`) |

```lua
local s = scale("D3", "dorian")
s[0]            --> 62
s[7]            --> 74
s[-1]           --> 60
s.snap(61)      --> 60
s.contains(61)  --> false
```

**Built-in scales (19):**
- Diatonic / minor: `major`, `minor`, `harmonic_minor`, `melodic_minor`
- Modes: `dorian`, `phrygian`, `lydian`, `mixolydian`, `locrian`
- Pentatonic / symmetrical: `major_pentatonic`, `minor_pentatonic`, `blues`, `whole_tone`, `chromatic`
- Jazz / chord-scale: `lydian_dominant`, `lydian_augmented`, `altered`, `half_whole`, `whole_half`

## `chord` and `progression`

### `chord.*` interval lists

| `chord.maj` | `chord.min` | `chord.dim` | `chord.aug` | `chord.maj7` | `chord.min7` | `chord.dom7` | `chord.sus2` | `chord.sus4` |
|---|---|---|---|---|---|---|---|---|
| `0 4 7` | `0 3 7` | `0 3 6` | `0 4 8` | `0 4 7 11` | `0 3 7 10` | `0 4 7 10` | `0 2 7` | `0 5 7` |

```lua
for _, iv in ipairs(chord.min7) do
  emit.note { pitch = n.pitch + iv, dur = "gate" }
end
```

### `progression(text)`

Parses a lead-sheet chord chart (Jazz Chord Progressions Corpus format). Build once inside `on.param(nil)`, not at the top level.

```lua
params.chords = TextArea("Chords").default [[
Dm7 | G7 | CM7 | CM7 |    -- | ends a bar; repeated chords merge into one span
Dm7 G7 | CM7 |            -- chords in one bar share its beats
NC G7 | CM7 |             -- NC = silence
C7 | F7/A | |             -- /A = slash bass; empty bar holds previous chord
]]

local chart
function on.param(name)
  if name == nil then chart = progression(params.chords) end
end
```

- `--` comments, `Key = Value` metadata lines, and `Section:` markers are ignored.
- Time signature always comes from the host, not the chart text.
- Max 256 bars and 512 chord entries.
- Supported suffixes: triads, `6`, `6/9`, `add9`/`11`/`13`, `M`/`maj`/`Δ`, `m`/`-`, `mM7`, `7`, `o`/`dim`/`o7`, `h`/`h7`/`m7b5`, `+`/`aug`, `sus2`/`sus4`, `9`/`11`/`13`, alterations `b5`/`#5`/`b9`/`#9`/`#11`/`b13`/`alt`. Unrecognized suffixes default to dominant 7th with a `log()` warning.

**Chart object (`p`):**

| Member | Description |
|---|---|
| `p.bars` | Total bars |
| `p.chords` | Number of merged chord spans |
| `p.beats` | Total form length in beats (tracks host time signature) |
| `p:at(beat)` | Chord sounding at `beat` (wraps continuously; `.` or `:`) |
| `p:cycle(beat)` | 0-based loop count (`math.floor(beat / p.beats)`; `.` or `:`) |

**Chord object (`c`):**

| Member | Description |
|---|---|
| `c.symbol` | Original symbol string (e.g. `"Bbmaj7#11"` or `"NC"`) |
| `c.silent` | `true` for `NC` |
| `c.root`, `c.bass` | MIDI pitches near middle C (`nil` when silent) |
| `c.tones` | Literal interval list from root, ascending (tensions `> 12` preserved; empty when silent) |
| `c[0]`, `c[1]`, … | Unique chord pitch classes wrapped like a scale (ideal for close voicings; `nil` when silent) |
| `c.size` | Number of unique pitch classes (`0` when silent) |
| `c.scale` | Associated `scale` rooted on `c.root` (`nil` when silent) |
| `c.from`, `c.to`, `c.beats` | Span in beats from start of form |
| `c.bar`, `c.index` | 1-based starting bar and chord span index |
| `c.next`, `c.previous` | Adjacent chords in the form (wrapping) |
| `c.contains(pitch)`, `c.snap(pitch)` | Chord-tone membership and nearest chord tone (`.` or `:`; `snap` returns `nil` if silent) |

**Deterministic seeding from the form:**

```lua
local pos = now()
local c = chart:at(pos)
random.seed(chart:cycle(pos) * chart.chords + c.index)
```

## Randomness

Deterministic per-node RNG (replaces `math.random`).

| Call | Return |
|---|---|
| `random()` | Float in `[0, 1)` |
| `random(n)` | Integer in `1…n` |
| `random(lo, hi)` | Integer in `lo…hi` |
| `random.seed(n)` | Seeds this node's RNG (`n` must be an integer) |
| `random.low(...)` | Min of 2 draws (`"soft"`, default) or 3 draws (`"strong"`) |
| `random.high(...)` | Max of 2 or 3 draws |
| `random.mid(...)` | Mean of 2 or 3 draws (bell-shaped) |
| `chance(odds)` | `boolean`; `odds` in `[0, 1]` (default `0.5`; error outside `[0, 1]`) |

### `wander`

Stateful random walk that reflects at range boundaries (starts at the midpoint):

| Call | Behavior |
|---|---|
| `wander()` | Float walk in `[0, 1]` |
| `wander(n)` | Integer walk in `1…n` |
| `wander(lo, hi)` | Integer walk in `lo…hi` |
| `w.step(x)` | Set max step distance (default: `range / 8`, min `1` for integers; `0` holds still; `.` or `:`) |
| `w()` | Advance one step and return value |

`lo`, `hi`, and `step` may be functions evaluated on each step (useful for tracking `params.*`). Declare one `local` wander per independent voice/parameter.

```lua
local drift = wander(-20, 20).step(4)
local dyn   = wander(0, function() return params.depth end)
```

## Lines, rests and parts

Each handler call and each `part.*` runs on a **line** (coroutine, max **32 per node**).

| Call | Description |
|---|---|
| `rest(d)` | Pause `d` beats (`0…512`). Returns wake position in beats. |
| `rest.to(x)` | Pause until next multiple of `x` (if already on a multiple, waits a full `x`). Returns wake position. |
| `now()` | Current position in beats (host timeline while playing, node clock while stopped). |
| `line(fn)` | Spawn an anonymous concurrent line. |
| `line(name, fn)` | Spawn a named line (replaces any existing line with `name`). |
| `stop(name)` | Stop a named line or part. |
| `running(name)` | `boolean` — whether a named line or part is active. |
| `function part.x() ... end` | Declare a voice started automatically when host transport starts (in declaration order). |

```lua
local tones = scale("D2", "dorian")

function part.bass()
  while true do
    emit.note { pitch = tones[random(0, 4)], dur = quarter * 1.5, vel = mf }
    rest(bar / 3)
  end
end
```

**Event commit on first `rest()`:**
- Calling `rest()` inside an event handler commits the incoming event immediately with its current mutations.
- After that `rest()`, the event table becomes a read-only snapshot and `return false` raises an error.
- `n.down` continues updating during rests inside `on.note` itself (inside a `line()` spawned from `on.note`, `n` is a frozen snapshot).
- Transport stop, relocate, or rebuild terminates all lines. Parts start again from the top: immediately if the transport is running (e.g. after a relocate or loop jump), otherwise on next play.

## `every` (grids)

Aligns a loop to multiples of `d` on the host timeline while the transport runs.

```lua
-- Top-level shorthand (one unnamed part):
every(eighth, function(s) ... end)

-- Inside a part (multiple independent grids):
function part.hats()
  for s in every(sixteenth) do ... end
end
```

| Step field | Description |
|---|---|
| `s.index` | 0-based absolute step index on host timeline (`s.index * s.grid` beats) |
| `s.bar` | 1-based bar number |
| `s.beat_in_bar` | 1-based beat within the bar |
| `s.phase` | Fractional position through the bar (`0` on downbeat) |
| `s.grid` | Active division in beats |

- `d` may be a **function** evaluated before each wait (for knob-controlled rates or wall-clock divisions like `every(function() return ms(223) end)`).
- Top-level `every(d, fn)` is valid at top level only; each loop occupies one of the 32 line slots.
- Missed ticks while a body is still resting are skipped (logged once).
- Incoming events at the exact same offset run before the grid step.
- For free-running pulses independent of the bar grid, use `rest(d)` in a `while true` loop instead.

## Utilities

| Call | Behavior |
|---|---|
| `log(...)` | Prints to the node console (space-joined, rate-limited, 200-char line cap). API objects print readable summaries; user tables print up to 2 levels deep with sorted keys. |
| `clamp(v, lo, hi)` | Clamps `v` to `[lo, hi]`. |
| `note_number(s)` | `"C#3"` → `61` (passes numbers through). |
| `note_name(n)` | `61` → `"C#3"`. |
| `pass` / `drop` | Ready-made handlers (`on.other = pass`, `on.cc = drop`). |

Concatenating API objects (events, scales, chords, steps) with `..` raises an error; pass them as separate arguments to `log(...)`.

## Sandbox, limits and errors

### Lua 5.4 sandbox

| Available | Unavailable / removed |
|---|---|
| Base functions, `math`, `string`, `table`, `utf8`, `coroutine` | `io`, `os`, `package`, `debug` (not compiled in) |
| | `load`, `loadstring`, `dofile`, `loadfile`, `collectgarbage`, `warn`, `math.random`, `math.randomseed` (`nil`); `print` errors pointing to `log()` |

### Runtime limits

| Resource | Limit | Behavior at limit |
|---|---|---|
| Instruction budget | ~1,000,000 instructions / block | Handler pauses and resumes next block; killed if it starves multiple blocks without resting |
| Active lines | 32 per node | 33rd `line()` refused and logged; incoming events pass through unprocessed (preserving note-offs) |
| `rest()` / `ramp` duration | `512` beats max | Runtime error |
| Active ramps | 16 per node | 17th refused and logged |
| Scheduling horizon (`at`, `dur`) | `32` beats (`lookahead`) | Runtime error |
| Scheduled MIDI events | 512 pending per node | Refused and logged |
| Scheduled signals | 128 pending per node | Refused and logged |
| Signals per block | 64 per outlet, 64 merged incoming | Dropped and logged (counted) |
| Memory | 4 MB per node | Runtime error; node falls back to pass-through |

### Error behavior

- **Compile errors** highlight the line in the editor; the node passes events through until fixed (or keeps running the previous valid patch when cables break).
- **Runtime errors** log the traceback and switch that node into pass-through until edited.
- **Strict validation:** misspelled `node.*`/`on.*` keys, duplicate `on.*` handlers, shadowing prelude names in handler parameters, unknown keys in `emit.*`/`ramp.*`, invalid port/outlet names, writing to `params.*`, and `chance()` outside `0…1` all fail loudly.
- **Silent edge case:** reading a `Text` or `TextArea` control at the top level returns `0` instead of a string — read controls inside `on.param` or handlers.
