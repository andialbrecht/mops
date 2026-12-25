---
title: Overview
nav: Overview
group: Guide
summary: What mops is, quick start, plugin formats, and documentation map.
order: 0
---

# mops

mops (**MIDI Operation Pipeline System**) is a node-based MIDI processor plugin with embedded Lua 5.4 scripting. Wire nodes into a graph to transform, filter, route, or generate MIDI before it reaches your instruments.

**Every node type is a Lua script.** Built-in nodes (`scripts/*.lua`) are bundled into the binary; the **Script** node stores its code inside the patch. Each script declares its own ports and controls, so the editor generates the library and inspector directly from the script. Anything a built-in node does, you can inspect, copy, and modify.

<figure class="shot">
  <img src="screenshot.png" alt="The mops window showing the node library on the left, a patch in the middle, the selected node's Lua script below, and its controls in the inspector on the right." width="1242" height="779">
  <figcaption>Library on the left, patch canvas in the middle, selected node's Lua script below, and its declared controls on the right.</figcaption>
</figure>

## Documentation

| Page | Contents |
|---|---|
| [Editor](editor.html) | Canvas, docks, shortcuts, monitor, script editor, user scripts |
| [Scripting](scripting.html) | The four rules and two walkthroughs (processor and generator) |
| [Macros](macros.html) | The 16 DAW-automatable parameters and range mapping |
| [DAW & Routing](routing.html) | Cubase setup, multi-instrument channel routing, Ableton Live |
| [Assistant](assistant.html) | Optional OpenAI-compatible model for drafting scripts and patches |
| [Script API](script-api.html) | Complete Lua 5.4 API reference, sandbox, limits, and errors |
| [Nodes](nodes.html) | All 17 built-in node types, ports, controls, and defaults |
| [Development](development.html) | Building from source, tests, architecture, and engine guarantees |

## Quick start

Start with the **standalone app** to verify MIDI without DAW routing:

1. Open `Options → Audio/MIDI Settings`.
2. Enable your keyboard under MIDI inputs.
3. Open the **Monitor** (`Ctrl+J` or **Monitor** on the status bar) and play.

Incoming and outgoing events appear in the monitor. The standalone produces no audio of its own; traffic in the monitor confirms the plugin is receiving and processing MIDI.

## Plugin formats

mops builds as **VST3**, **Standalone**, and **AU** (on macOS with full Xcode installed).

| Build | Appears as | Use for |
|---|---|---|
| Default | Instrument with MIDI output | Cubase, Nuendo (and most VST3 hosts) |
| `-DMOPS_AS_INSTRUMENT=OFF` | Pure MIDI effect | Logic Pro, Ableton Live |

Cubase only routes MIDI tracks to instruments and rejects VST3 plugins without an audio bus, so the default build presents as a silent instrument with MIDI out. See [DAW & Routing](routing.html) for host setup.
