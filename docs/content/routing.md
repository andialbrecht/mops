---
title: DAW setup & routing
nav: DAW & Routing
group: Guide
summary: Setting up mops in Cubase, routing to multiple instruments by MIDI channel, and Ableton Live workarounds.
order: 40
---

# DAW setup & routing

A mops patch can contain multiple **MIDI Out** nodes, but **one merged MIDI stream** leaves the plugin. Inside the patch, cables separate paths; outside the plugin, **MIDI channels** separate destinations.

Choose the build matching your host (see [Overview](index.html#plugin-formats)):
- **Default build** (instrument with MIDI out): Cubase, Nuendo, and hosts that only route MIDI through instrument tracks.
- **`-DMOPS_AS_INSTRUMENT=OFF`** (pure MIDI effect): Logic Pro, Ableton Live.

## Setting up in Cubase / Nuendo

Cubase routes MIDI to **instrument tracks**, not audio insert slots. Load mops on an instrument track and route its MIDI output to the instrument track that makes sound.

<figure class="chain">
<svg viewBox="0 62 900 84" role="img" aria-label="Signal chain: your keyboard feeds the mops instrument track, and the receiving instrument track takes mops as its MIDI input.">
  <defs>
    <marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
      <path d="M 0 1 L 9 5 L 0 9 z" fill="var(--signal)"/>
    </marker>
  </defs>

  <g fill="none" stroke="var(--signal)" stroke-width="2" marker-end="url(#arrow)">
    <path d="M 255 104 C 285 104, 285 104, 353 104"/>
    <path d="M 545 104 C 575 104, 575 104, 643 104"/>
  </g>

  <g class="chain__cableLabel">
    <text x="305" y="90" text-anchor="middle">what you play</text>
    <text x="595" y="90" text-anchor="middle">patch output</text>
  </g>

  <g class="chain__box">
    <rect x="65" y="72" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="84" cy="96" r="3.5" style="fill: var(--cat-io)"/>
    <text class="chain__name" x="97" y="100">Your keyboard</text>
    <text class="chain__role" x="84" y="122">SOURCE</text>
    <circle class="chain__port" cx="255" cy="104" r="4"/>
  </g>

  <g class="chain__box chain__box--focus">
    <rect x="355" y="72" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="374" cy="96" r="3.5" style="fill: var(--signal)"/>
    <text class="chain__name" x="387" y="100">mops</text>
    <text class="chain__role" x="374" y="122">INSTRUMENT TRACK</text>
    <circle class="chain__port" cx="355" cy="104" r="4"/>
    <circle class="chain__port" cx="545" cy="104" r="4"/>
  </g>

  <g class="chain__box">
    <rect x="645" y="72" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="664" cy="96" r="3.5" style="fill: var(--cat-pitch)"/>
    <text class="chain__name" x="677" y="100">Instrument</text>
    <text class="chain__role" x="664" y="122">INSTRUMENT · IN: MOPS</text>
    <circle class="chain__port" cx="645" cy="104" r="4"/>
  </g>
</svg>
</figure>

<div class="steps">

### Load mops as an instrument {.step data-step="01"}

`Project → Add Track → Instrument` and select **mops**. Play on this track (it outputs MIDI only, no audio). Do not load mops in an insert slot.

### Point the receiving track at mops {.step data-step="02"}

On the instrument track that produces sound, set **Input Routing** in the track inspector to `mops`. For rack instruments or external hardware, use a MIDI track with **Input Routing** = `mops` and **Output Routing** = your destination.

### Enable monitoring on the receiving track {.step data-step="03"}

Turn on the **Monitor** button (speaker icon) on the receiving track. Without it, Cubase does not forward MIDI from `mops` to the instrument.

### Play on the mops track {.step data-step="04"}

Verify traffic in the mops [Monitor](editor.html#status-bar-and-monitor) (`Ctrl+J`): `in` shows incoming notes, `out` shows patch output.

</div>

### After changing the plugin build mode

Cubase caches plugin categories. After switching `MOPS_AS_INSTRUMENT`, quit and restart Cubase to trigger a rescan, and replace any old mops instances in existing projects. On macOS, you can inspect the cache (adjust version/architecture as needed):

```bash
grep -o 'mops[^<]*' "$HOME/Library/Preferences/Cubase 15/Cubase Pro VST3 Cache (arm64)/vst3plugins.xml"
```

The default instrument build reports `Instrument|Tools` as its sub-category.

### Troubleshooting

Check rows in order; each rules out the ones above it:

| Symptom | Cause | Fix |
|---|---|---|
| Monitor stays empty while playing | No MIDI reaching mops | Load mops on an instrument track, not an insert slot |
| `in` events appear, no `out` events | Patch produces no output | Check path to **MIDI Out** and any filters/scripts |
| Both `in` and `out` appear, no sound | Host not forwarding output | Enable **Monitor** (speaker icon) and check **Input Routing** on the receiving track |
| Status bar shows a yellow dot (`changes not applied` / `running the previous patch`) | Editor patch not active in engine | Apply script changes (`Ctrl+Enter`) or inspect **Problems** |
| Only one note sounds for a chord | Receiving synth is monophonic | Test with a polyphonic patch |

## Routing to several instruments

To feed multiple instruments from one mops instance, assign each destination its own MIDI channel inside the patch and filter by channel on each receiving track.

<figure class="chain">
<svg viewBox="0 0 900 260" role="img" aria-label="One mops instance feeding three instrument tracks, each filtering a different MIDI channel out of the same stream.">
  <defs>
    <marker id="arrow-routing" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
      <path d="M 0 1 L 9 5 L 0 9 z" fill="var(--signal)"/>
    </marker>
  </defs>

  <g fill="none" stroke="var(--signal)" stroke-width="2" marker-end="url(#arrow-routing)">
    <path d="M 255 130 C 420 130, 460 50, 643 50"/>
    <path d="M 255 130 C 420 130, 460 130, 643 130"/>
    <path d="M 255 130 C 420 130, 460 210, 643 210"/>
  </g>

  <g class="chain__cableLabel">
    <text x="430" y="108" text-anchor="middle">one stream, three channels</text>
  </g>

  <g class="chain__box chain__box--focus">
    <rect x="65" y="98" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="84" cy="122" r="3.5" style="fill: var(--signal)"/>
    <text class="chain__name" x="97" y="126">mops</text>
    <text class="chain__role" x="84" y="148">ONE INSTANCE</text>
    <circle class="chain__port" cx="255" cy="130" r="4"/>
  </g>

  <g class="chain__box">
    <rect x="645" y="18" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="664" cy="42" r="3.5" style="fill: var(--cat-pitch)"/>
    <text class="chain__name" x="677" y="46">Piano</text>
    <text class="chain__role" x="664" y="68">IN: MOPS · CH 1</text>
    <circle class="chain__port" cx="645" cy="50" r="4"/>
  </g>

  <g class="chain__box">
    <rect x="645" y="98" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="664" cy="122" r="3.5" style="fill: var(--cat-io)"/>
    <text class="chain__name" x="677" y="126">Bass</text>
    <text class="chain__role" x="664" y="148">IN: MOPS · CH 2</text>
    <circle class="chain__port" cx="645" cy="130" r="4"/>
  </g>

  <g class="chain__box">
    <rect x="645" y="178" width="190" height="64" rx="9"/>
    <circle class="chain__dot" cx="664" cy="202" r="3.5" style="fill: var(--cat-routing)"/>
    <text class="chain__name" x="677" y="206">Pads</text>
    <text class="chain__role" x="664" y="228">IN: MOPS · CH 3</text>
    <circle class="chain__port" cx="645" cy="210" r="4"/>
  </g>
</svg>
</figure>

### 1. Assign channels inside the patch

Relevant built-in nodes:
- [**Channel**](nodes.html#channel): `Mode = Set` rewrites incoming events to a target channel; `Mode = Filter` passes one channel only.
- [**Split**](nodes.html#split): splits notes at a keyboard point across `low` and `high` outputs.
- [**Merge**](nodes.html#merge): combines up to four paths.
- [**MIDI In**](nodes.html#midi-in): optional channel filter on input.

```
                    ┌─────────┐   ┌───────────────┐
   MIDI In ──┬─────►│  arp    ├──►│ Channel Set 1 ├──┐
             │      └─────────┘   └───────────────┘  ├──► MIDI Out
             │      ┌─────────┐   ┌───────────────┐  │
             └─────►│  bass   ├──►│ Channel Set 2 ├──┘
                    └─────────┘   └───────────────┘
```

In a Lua script, assign `n.chan` in `on.note` (or pass `chan` to `emit.*`). Channel and port routing are locked at note-on, so matching note-offs follow even if parameters change while notes are held:

```lua
params.chan = Channel("Channel").default(1)

function on.note(n)
  n.chan = params.chan
end
```

Verify outgoing channels (`ch 1`, `ch 2`, …) in the **Monitor** before configuring host filters.

### 2. Filter channels in the host

Every receiving track reads the same mops output stream, so add a per-track channel filter:
- **Cubase / Nuendo:** add a per-track *Input Transformer* module with *Channel* — *Equal* — *N*.
- **Other DAWs:** filter on the track input or inside the receiving instrument.

## Ableton Live

Ableton Live flattens all MIDI leaving a plugin (and routed between tracks) to **channel 1**. Multi-track fan-out works (`MIDI From:` the mops track, selecting mops in the second dropdown), but channel separation is stripped before receiving tracks see the events.

Workarounds:

| Approach | Pros | Trade-offs |
|---|---|---|
| **Note ranges** | One patch in Live with host transport; filter per track using Live's *Pitch* device or Instrument Rack key zones | Uses pitch regions for routing; shift ranges back with a second *Pitch* device |
| **One instance per track** | Standard Live MIDI-effect workflow, no cross-track routing | Instances are independent (no shared state or signals) |
| **Standalone + virtual MIDI port** (e.g. macOS IAC) | Preserves all 16 MIDI channels | No host transport/tempo sync; patch not stored in the Live set |

> [!NOTE]
> CCs emitted by mops cannot be MIDI-mapped to Live controls: Live's Remote layer only receives from hardware or virtual ports enabled for **Remote** in Preferences, not from internal track routing.

## Single-instance limits

One mops instance provides 16 MIDI channels, 16 macros, and one merged MIDI output stream. Separate mops instances do not share an internal bus — host execution order and parallel track processing would break offline-bounce determinism and prevent cycle detection. If two instances must exchange data, route MIDI between them through the host.
