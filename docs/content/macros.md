---
title: Macros & automation
nav: Macros
group: Guide
summary: Mapping the 16 DAW-automatable macros to node parameters and signals.
order: 30
---

# Macros & automation

mops exposes **16 fixed host parameters** (`Macro 1`–`Macro 16`, IDs `macro1`–`macro16`) to the DAW. Because node IDs and script controls change dynamically as you edit a patch, host automation targets these stable macros, which you map to node parameters inside mops.

## Mapping a control

1. Select a node.
2. In the Inspector, pick a macro from the dropdown beside the control.
3. The control switches to a live readout showing the assigned macro.

Click a macro in the top strip (or the `→` button beside a mapped control) to inspect and edit its targets:

```
  Macro 3   [ Brightness            ]

  Value          35%
  The DAW shows this as +2st.

  Targets
    Transpose · Semitones     -12 → 12     ×
    Velocity · Amount         0.4 → 1.0    ×
```

- Range endpoints use the **target parameter's own units** (e.g. `-12` to `12` semitones, `C1` to `C4` for notes). New mappings default to the full parameter range.
- **Invert a mapping** by entering the range backwards (e.g. `12 → -12`).

## Rules

| Rule | Behavior |
|---|---|
| **One-to-many** | One macro can drive any number of parameters across different nodes. |
| **Exclusive target ownership** | Each parameter can be driven by at most one macro; assigning a new macro moves the target. |
| **No offset blending** | While mapped, the macro owns the parameter value directly. Unmapping restores the parameter's previous value. |
| **Automatic pruning** | Deleting a node or removing/renaming a script parameter removes its mapping. *(Exception: mappings on a script that currently fails to compile are preserved until it compiles again.)* |

## Host readout and recording

A macro with a **single target** reports values to the DAW in that target's units; with zero or multiple targets it reports a percentage:

| Targets | DAW lane display |
|---|---|
| None | `35 %` |
| Single knob (`Transpose · Semitones`, `-12…12`) | `+2st` |
| Single note (`Split · Split point`, `C1…C4`) | `C#2` |
| Single `Choice` (`up` / `down` / `random`) | `random` |
| Multiple targets | `35 %` |

- **No host write-back:** mops quantizes stepped values internally for the target node without modifying the automation lane value in the DAW.
- **Names and steps:** macro renames and stepped counts are announced to the host; support varies by DAW (some hosts always display `Macro 3` and a smooth lane), while parameter IDs remain stable.
- **Recording:** dragging a macro knob in the mops UI sends start/end automation gestures, so you can record sweeps in write/latch mode directly.

## Persistence

| Stored in the patch / preset | Stored in the DAW project |
|---|---|
| Macro names, target mappings, ranges, fallback values | Automation lanes |

When a host automation lane is active, it overrides the saved fallback value from the first audio block.

## Broadcasting one macro via signals

To drive a shared musical value (such as key, density, or energy) across multiple script nodes without mapping each parameter individually:

1. Add a [**Value**](nodes.html#value) node and set its *Left end* and *Right end* to the desired numeric range.
2. Map a macro to the Value node's `Value` knob (`0…1`).
3. Cable the Value node's `out` outlet to the [signal](script-api.html#signals) inlets of downstream nodes.

## Scope and limits

- **Linear only:** macro-to-target mappings are currently linear (no curve shaping).
- **Numeric controls only:** `Text` and `TextArea` parameters cannot be mapped.
- **No MIDI learn:** macros are driven by host automation, not incoming MIDI.
- **Timeline vs. event gestures:** DAW automation owns timeline-based moves (*"sweep over bars 33–40"*); scripts cannot write to `params.*`. For event-triggered sweeps (*"open filter on every note-on"*), use [`ramp`](script-api.html#ramp).
