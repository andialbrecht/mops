---
title: Writing scripts
nav: Scripting
group: Guide
summary: The four rules of mops Lua scripting and two walkthroughs.
order: 20
---

# Writing scripts

Every node in mops runs Lua 5.4 against the same API. A script can live in one of two places:

| Location | Behavior |
|---|---|
| **Patch (`Script` node)** | Code is saved inside the patch. Defaults to one MIDI input and output; may declare custom `node.*` metadata and ports (except `node.role`). |
| **Library (`user.<name>`)** | Saved as a `.lua` file in your [script folder](editor.html#script-folder). Appears in the Library, reusable across patches, may declare `node.role`. |

See the [Script API reference](script-api.html) for every callback, emitter, function, and limit.

## The four rules

```lua
params.amount = Knob("Transpose").range(-24, 24).step(1).unit("st")

function on.note(n)
  n.pitch = n.pitch + params.amount
  emit.note { pitch = n.pitch + fifth, dur = "gate", vel = mp }
end

function on.cc(c)
  if c.number == sustain then return false end
end
```

1. **A node emits only what it handles.** Handled events pass through (with your modifications) unless you `return false`. Event types with no handler are dropped.
2. **Mutate to modify; `return false` to drop.** Emit additional events with `emit.*`.
3. **Time is in beats** (quarter note = `1`), expressed with note values (`eighth`, `quarter`, `bar`).
4. **Musical constants are plain numbers.** `fifth == 7`, `mp == 64`, `eighth == 0.5` — standard Lua arithmetic works directly.

> [!TIP]
> An empty handler passes its event type through unchanged (`function on.note(n) end`). Use `on.other = pass` to forward all unhandled event types, and `on.cc = drop` to discard a specific type.

## Example 1: Event processor

Goal: add a configurable harmony interval above every played note at 80% velocity, while forwarding all other MIDI unchanged.

1. **Handle notes and emit the harmony:**

```lua
function on.note(n)
  emit.note { pitch = n.pitch + fifth, dur = "gate", vel = n.vel * 0.8 }
end
```

`dur` is required on `emit.note` so the engine always manages the note-off. `dur = "gate"` ties the generated note's release to the incoming note. Leaving `n` untouched lets the original note pass through as played.

2. **Forward non-note events:**

```lua
on.other = pass
```

3. **Add a control and node metadata:**

Declare controls at the top level and read them inside handlers (top-level reads return `0`):

```lua
node.name     = "Harmonise"
node.category = "Pitch"
node.about    = "Adds an interval above every note."

params.interval = Knob("Interval").range(-12, 12).step(1).default(fifth).unit("st")

function on.note(n)
  emit.note { pitch = n.pitch + params.interval, dur = "gate", vel = n.vel * 0.8 }
end

on.other = pass
```

Press **Apply** (`Ctrl+Enter`). The box title, category color, and inspector knob update from the script.

## Example 2: Timeline generator

A generator declares one or more **parts** (`part.<name>`) that start with the host transport and advance with `every()` or `rest()`.

```lua
node.name   = "Pulse"
node.inputs = {}

params.density = Knob("Density").range(0, 1).default(0.6)

local riff = scale("A1", "minor_pentatonic")

function part.bass()
  for s in every(eighth) do
    random.seed(s.index)
    if chance(params.density) then
      emit.note {
        pitch = riff[random(0, 4)],
        dur   = sixteenth,
        vel   = s.beat_in_bar == 1 and f or mp,
      }
    end
  end
end
```

- `every(eighth)` waits for each eighth-note boundary on the host timeline and yields a step table `s`.
- `s.index` is the absolute step index on the host timeline. Seeding `random.seed(s.index)` makes the pattern deterministic across seeks, loops, and bounces.
- Add another `function part.hats() ... end` with a different division for polyrhythms. Keep voices that share one grid and random stream in the same loop.
- For a single-grid script, you can write `every(eighth, function(s) ... end)` directly at the top level.

## Next steps

| Resource | What it covers |
|---|---|
| [Script API reference](script-api.html) | Complete lookup for callbacks, emitters, ramps, signals, scales, chord charts, limits |
| [Node reference](nodes.html) | All 17 built-in nodes (inspect their source in the editor for working patterns) |
| `examples/` in the repository | 28 tested scripts covering arpeggiators, chord charts, LFOs, signal patches, and generative pieces |
