---
title: Development
nav: Development
group: Background
summary: Building from source, running tests, developing the UI/docs, and engine architecture.
order: 80
---

# Development

Build instructions, test targets, and architectural boundaries for working on the mops codebase. For detailed invariants and rejected designs, see `AGENTS.md` in the repository root.

## Building

Requires a C++20 compiler, CMake ≥ 3.22, Ninja (recommended), and Node.js (CMake builds and embeds `ui/`). JUCE and Lua live in `external/` as git submodules:

```bash
git submodule update --init --recursive
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

This builds the web UI, installs the VST3 (and AU on macOS when full Xcode is installed) into the system plugin folder, and outputs the standalone binary to `build/mops_artefacts/*/Standalone/`.

| CMake option | Effect |
|---|---|
| `-DMOPS_AS_INSTRUMENT=OFF` | Build as pure MIDI effect instead of instrument with MIDI output |
| `-DMOPS_COPY_PLUGIN_AFTER_BUILD=OFF` | Skip copying VST3/AU to the system plugin folder |
| `-DMOPS_DEV_SERVER=1` | Load the editor UI from the Vite dev server (`http://localhost:5173`) |

**Linux packages (Ubuntu/Debian):**

```bash
sudo apt-get install -y libasound2-dev libx11-dev libxcomposite-dev libxcursor-dev \
  libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libfreetype6-dev \
  libfontconfig1-dev libglu1-mesa-dev mesa-common-dev libcurl4-openssl-dev \
  libgtk-3-dev libwebkit2gtk-4.1-dev
```

## Tests

```bash
ctest --test-dir build --output-on-failure
```

On headless Linux, run under `xvfb-run` (`mops_processor_tests` initializes JUCE's GUI).

| Target | Layer tested |
|---|---|
| `mops_tests` | Graph runner, `NoteRouter`, scheduling, signals |
| `mops_script_tests` | Lua API, prelude, coroutines, ramps, limits |
| `mops_library_tests` | Script registry and built-in `scripts/*.lua` |
| `mops_example_tests` | All 28 scripts in `examples/` against the real engine |
| `mops_json_tests` | Patch/document JSON serialization |
| `mops_processor_tests` | `AudioProcessor`, state persistence, macros |
| `mops_ai_tests` | Assistant service via fake `HttpTransport` (no network) |
| `mops_ui_tests` | TypeScript UI model (`npm test` in `ui/`) |

## UI and docs development

- **Live UI hot reload:** configure with `-DMOPS_DEV_SERVER=1` and run `npm run dev` in `ui/`. Opening `http://localhost:5173` directly in a browser uses a 4-node stub catalogue (useful for CSS/layout only).
- **Documentation site & PDF:**

```bash
cd docs && npm install && npm run build
```

Outputs static HTML, search index, and `mops-docs.pdf` (when Chrome/Chromium is installed) to `docs/dist/`. Page order and navigation groups are controlled by frontmatter (`title`, `nav`, `group`, `summary`, `order`).

When changing the Lua scripting API, update all five locations listed in `.agents/skills/script-api-consistency/SKILL.md`: `ScriptPrelude.cpp` / `ScriptNode.cpp`, `ui/src/scriptApi.ts`, `src/ai/PromptBuilder.cpp`, `docs/content/script-api.md`, and `tests/ScriptTests.cpp`.

## Architecture

```
  ui/  (React + React Flow + CodeMirror)
   │      JSON patch   ▲  catalogue, status, MIDI monitor
   ▼                   │
  PluginEditor      JUCE WebBrowserComponent native calls
   │
  PluginProcessor   compiles graph, swaps atomically, runs processBlock()
   │
  src/engine/       graph runner, Lua 5.4, script registry (no JUCE dependency)
   │
  scripts/          all 16 built-in node types, in Lua
```

- **One node mechanism:** every built-in node is a Lua script in `scripts/`, bundled at build time via `MOPS_BUNDLED_SCRIPTS` in `src/CMakeLists.txt` (list order defines palette order). Do not add C++ node types or node-specific UI.
- **Two UI→engine paths:**
  - `setParam` writes directly to an atomic parameter — immediate, no graph rebuild.
  - Structural edits and script applies (`applyDocument`) compile a new graph on the message thread and swap it in. Moving nodes (`saveDocument`) and editing macro routing (`setMacros`) do not rebuild the graph.

## Engine guarantees and known limits

- **Audio-thread locking:** `process()` only try-locks `graphLock` and passes MIDI through untouched on contention. Graph construction and destruction happen on the message thread.
- **No stuck notes (`NoteRouter`):** note-on transposition, dropping, channel changes, and port routing are recorded so matching note-offs follow automatically.
- **Lookahead scheduling:** events emitted past the current block boundary are parked by the graph runner and released in their target block.
- **Signals:** 16-byte `SignalEvent` (`double`) buffers are separate from 8-byte `MidiEvent`s. Signal cables participate in topological sorting, rejecting feedback cycles at compile time.
- **Lua heap (known limitation):** `ScriptNode`'s Lua allocator currently uses `malloc` with a 4 MB cap and allocation-dosed GC stepping per block. Strict realtime safety will come from backing `Heap::allocate` with a fixed pool rather than rewriting built-in nodes in C++.
