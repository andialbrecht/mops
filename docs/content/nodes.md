---
title: Node reference
nav: Nodes
group: Reference
summary: All 17 built-in node types — IDs, ports, controls, ranges, and defaults.
order: 70
---

# Node reference

mops ships with **17 node types**: 16 bundled Lua scripts (`scripts/<id>.lua`) plus the patch-owned **Script** node, listed in library order. Select any node in the editor to read its source or click **Edit a copy…** to customize it.

Unless noted otherwise, a node has one MIDI input (`in`) and one MIDI output (`out`). Multiple cables wired into one input port merge automatically. Signal inlets and outlets use separate cables — see [Signals](script-api.html#signals).

| Category | Nodes |
|---|---|
| I/O | [MIDI In](#midi-in) · [MIDI Out](#midi-out) |
| Utility | [Through](#through) |
| Pitch | [Transpose](#transpose) |
| Dynamics | [Velocity](#velocity) · [Velocity to CC](#velocity-to-cc) |
| Filter | [Note Filter](#note-filter) · [Channel](#channel) |
| Chance | [Probability](#probability) · [Humanize](#humanize) |
| Time | [Delay](#delay) |
| Routing | [Split](#split) · [Merge](#merge) |
| Control | [Value](#value) · [Listen](#listen) · [Range](#range) |
| Scripts | [Script](#script) |

## MIDI In

`midi.in` · I/O · **source** · Ports: out `out`

Receives MIDI from the host.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Channel | Channel | `1…16`, `all` | `all` | Filters incoming events by channel |

Filtered notes drop their matching note-offs too, preventing stuck notes when changing channels mid-chord.

## MIDI Out

`midi.out` · I/O · **sink** · Ports: in `in` · No controls.

Sends events back to the host. Multiple **MIDI Out** nodes merge into the plugin's single output stream (see [DAW & Routing](routing.html)).

## Through

`through` · Utility · No controls.

Passes all events unchanged. Useful as a routing junction.

## Transpose

`transpose` · Pitch

Shifts note pitches by semitones; passes non-note events unchanged.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Semitones | Knob | `−48…48`, step 1, `st` | `0` | |
| Channel | Channel | `1…16`, `all` | `all` | Only shifts notes on this channel |

Notes pushed outside `0…127` are dropped along with their note-offs. Held notes keep their starting pitch until released.

## Velocity

`velocity` · Dynamics

Scales, fixes, or curves note velocities.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Mode | Choice | `Scale` · `Fixed` · `Curve` | `Scale` | |
| Amount | Knob | `0…2` | `1` | Multiplier in *Scale*, target level in *Fixed* |
| Curve | Knob | `0.1…4` | `1` | Exponent in *Curve* (`< 1` lifts quiet notes, `> 1` increases contrast) |
| Minimum | Knob | `1…127`, step 1 | `1` | Velocity floor (min 1 so note-ons never become note-offs) |
| Maximum | Knob | `1…127`, step 1 | `127` | Swapped automatically if below Minimum |

## Velocity to CC

`velocityToCC` · Dynamics

Emits a CC carrying each note's velocity immediately before the note-on.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| CC number | Controller | `0…127` | `modwheel` (1) | |
| Send on channel | Channel | `1…16`, `all` | `all` | `all` uses the note's channel |
| Keep notes | Toggle | — | on | Off sends only the CC |

## Note Filter

`noteFilter` · Filter

Passes only notes inside (or outside) a pitch range.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Lowest note | Note | `0…127` | `C-2` (0) | Swapped automatically if above Highest note |
| Highest note | Note | `0…127` | `G8` (127) | |
| Invert | Toggle | — | off | Keeps notes outside the range instead |
| Pass other events | Toggle | — | on | Off drops non-note events |

## Channel

`channel` · Filter

Filters events by MIDI channel or remaps them to another channel.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Mode | Choice | `Filter` · `Set` | `Filter` | *Filter* keeps one channel; *Set* rewrites channel |
| Channel | Channel | `1…16`, `all` | `1` | `all` is a no-op in both modes |

Channel assignment is locked at note-on so note-offs follow safely.

## Probability

`probability` · Chance

Passes events randomly using a deterministic per-node seed.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Chance | Knob | `0…1` | `0.5` | Pass probability |
| Seed | Knob | `1…9999`, step 1 | `1` | Only changing Seed re-seeds the RNG |
| Notes only | Toggle | — | on | Off applies probability to non-note events too |

Dropped notes drop their matching note-offs.

## Humanize

`humanize` · Chance

Adds random velocity variation and positive timing jitter.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Velocity amount | Knob | `0…1` | `0.1` | Fraction of full velocity range |
| Timing spread | Knob | `0…100`, `ms` | `0` | Delay-only (cannot shift into the past) |
| Seed | Knob | `1…9999`, step 1 | `1` | |

Each note's release is delayed by the same amount as its note-on to preserve note duration.

## Delay

`delay` · Time

Repeats incoming events (notes and non-notes) in milliseconds or tempo-synced divisions.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Time base | Choice | `Milliseconds` · `Tempo synced` | `Tempo synced` | |
| Time | Knob | `1…2000`, `ms` | `250` | Active in *Milliseconds* |
| Division | Choice | `1/16` `1/8T` `1/8` `1/4T` `1/4` `1/2` `1/1` | `1/8` | Active in *Tempo synced* |
| Repeats | Knob | `0…16`, step 1 | `3` | |
| Velocity decay | Knob | `0…1` | `0.7` | Velocity multiplier per repeat |
| Keep original | Toggle | — | on | Off outputs repeats only |

Repeats stop when velocity drops below 1 or when timing exceeds [`lookahead`](script-api.html#time-and-transport) (32 beats). Note-offs use each note's original repeat spacing so changing delay time mid-note cannot hang notes.

## Split

`split` · Routing · Ports: in `in`, out `low`, `high`

Routes notes below Split point to `low`, and Split point and above to `high`.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Split point | Note | `0…127` | `C3` | First note routed to `high` |
| Other events | Choice | `Both outputs` · `Low only` · `High only` | `Both outputs` | Routing for non-note events |

Output port assignment is locked at note-on so moving Split point mid-chord cannot strand note-offs.

## Merge

`merge` · Routing · Ports: in `a`, `b`, `c`, `d`, out `out` · No controls.

Combines up to four MIDI streams into one output in arrival order.

## Value

`value` · Control · Ports: outlet `out` (no MIDI ports)

Emits a scaled numeric signal on start and whenever its knobs change.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Value | Knob | `0…1` | `0` | Normalized value (maps 1:1 to a [macro](macros.html#broadcasting-one-macro-via-signals)) |
| Left end | Knob | `−127…127` | `0` | Output value when `Value = 0` |
| Right end | Knob | `−127…127` | `1` | Output value when `Value = 1` |

## Listen

`listen` · Control · Ports: in `in`, out `out`, outlets `held`, `pace`, `density`, `level`, `playing`

Passes MIDI through untouched and emits performance analysis signals (on change only):

| Outlet | Meaning | Units |
|---|---|---|
| `held` | Held notes (keys + sustain pedal if enabled) | count |
| `pace` | Smoothed attacks per beat (notes within 30 ms count as one chord attack) | attacks/beat (`2` = eighths, `4` = sixteenths) |
| `density` | Notes per beat (every note of a chord counts) | notes/beat |
| `level` | Recent velocity average | `0…127` |
| `playing` | Active phrase gate (`0` after *Silence* beats with nothing held) | `0` or `1` |

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Window | Knob | `0.25…8`, `beats` | `2` | Averaging window for pace, density, level |
| Silence | Knob | `1…16`, `beats` | `8` | Idle duration that ends a phrase |
| Count the pedal | Toggle | — | on | Include sustain-pedalled notes in `held` |

Pair with [Range](#range) to remap outlets into `0…1`. Transport stop or relocate ends the phrase while keeping `held` intact.

## Range

`range` · Control · Ports: inlet `in`, outlet `out` (no MIDI ports)

Linearly maps and clamps an incoming signal onto `0…1`.

| Control | Kind | Range | Default | Notes |
|---|---|---|---|---|
| Low | Knob | `−127…127` | `0` | Input value mapped to `0` |
| High | Knob | `−127…127` | `4` | Input value mapped to `1` (defaults fit Listen's `pace`) |

Setting `Low > High` inverts the output. Emits nothing until the first input arrives; re-emits the last input whenever `Low` or `High` changes.

## Script

`script` · Scripts

Patch-owned Lua node. Declares its own name, category, ports, inlets, outlets, and controls via `node.*` and `params.*` (see [Writing scripts](scripting.html) and [Script API](script-api.html)).

Use **Save to library** in the header above the script editor to promote a patch script to a reusable `user.<name>` node type.
