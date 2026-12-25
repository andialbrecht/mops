# Working on mops

A MIDI plugin whose editor is a graph of nodes: JUCE for the plugin, React Flow for the
patch canvas, CodeMirror for scripts, Lua 5.4 for running them.

## Build and test

```bash
git submodule update --init --recursive   # external/JUCE and external/lua
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build                       # builds the web UI too, installs VST3
ctest --test-dir build --output-on-failure
```

- **Run build and all tests to the end after every change, with zero warnings.** Every
  target uses JUCE's recommended warnings (only test files are exempt from `-Wfloat-equal`).
  Test with both GCC and clang when possible; CI runs Linux (gcc, clang), macOS (AppleClang,
  only job checking AU), UI (`typecheck`, `test`, `build`), and Docs (`docs/dist/` → Pages).
- **Linux dev deps:** standard JUCE X11/ALSA/FreeType/GL packages plus `libcurl4-openssl-dev`,
  `libgtk-3-dev`, `libwebkit2gtk-4.1-dev` (full `apt` list in `docs/content/development.md`).
  `ctest` needs `xvfb-run` on Linux (`mops_processor_tests` initialises JUCE's GUI).
- **Eight test targets** — add tests to the layer you touched: `mops_tests` (engine),
  `mops_script_tests` (Lua API), `mops_library_tests` (registry & built-in scripts; these
  three share `tests/TestSupport.h`), `mops_example_tests` (`examples/` against the real
  engine), `mops_json_tests` (JSON bridge), `mops_processor_tests` (`AudioProcessor`),
  `mops_ai_tests` (assistant via fake `HttpTransport`, no sockets), `mops_ui_tests`
  (`ui/` TypeScript model via `npm test`).
- **Standalone & live UI:** fastest run is `build/mops_artefacts/*/Standalone/`. For UI
  hot reload, configure `-DMOPS_DEV_SERVER=1` and run `npm run dev` in `ui/`.
- **Headless standalone (Linux):** the browser preview serves a 4-node stub catalogue and
  uses `localStorage`, so it proves nothing about the plugin. Without a display (needs
  `xvfb`, `xdotool`, `scrot`/`imagemagick`, `x11-utils`), verify the real embedded UI,
  native calls, catalogue and settings file with:

  ```bash
  Xvfb :99 -screen 0 1280x900x24 &
  DISPLAY=:99 build/mops_artefacts/*/Standalone/mops &
  DISPLAY=:99 xdotool search --name '^mops$' windowsize 1100 700
  DISPLAY=:99 scrot shot.png
  pkill -x mops        # never -f (kills the launching shell)
  ```

  Without `/dev/snd/seq` there is no ALSA MIDI traffic, so an empty monitor there is the
  container, not the patch.

## Layers and boundaries

| Path | Responsibility |
|---|---|
| `scripts/` | All built-in node types, in Lua, bundled into the binary. |
| `src/engine/` | Graph runner, Lua, script registry. **No JUCE — keep it that way.** |
| `src/` | `AudioProcessor`, editor, `GraphJson`, `MacroParameter`, `UiSettings`. |
| `src/ai/` | Assistant (model, prompt, tools, chats). Deliberately on the JUCE side — engine never knows about networking. |
| `ui/` | Patch editor (React/TS). Talks to C++ only via native JSON functions. |
| `docs/` | Markdown → HTML + PDF (`cd docs && npm run build`). Pages grouped by frontmatter `group`. |

**Scripting API sync (3 code/prompt copies + docs):** any API addition must land in
`ScriptPrelude.cpp` / `ScriptNode.cpp`, `ui/src/scriptApi.ts` (editor completion),
`src/ai/PromptBuilder.cpp` (the full ~1190-token reference in the system prompt),
`docs/content/script-api.md` (and `scripting.md` if needed), and `tests/ScriptTests.cpp`.
Follow `.agents/skills/script-api-consistency/SKILL.md` and its `reference/settled.md`.

## Adding a node type and script editing

- Add `scripts/<type>.lua` and list `<type>` in `MOPS_BUNDLED_SCRIPTS` in
  `src/CMakeLists.txt` (that list controls palette order; filename = node type id).
- **One mechanism: every node type is a Lua script.** Never write a node in C++ or add
  node-specific UI; users must be able to read, copy and modify every built-in. User
  scripts live in `ScriptRegistry` location `user` (prefixed `user.`); adding another
  location is a `ScriptLocation`, not new machinery.
- Scripts declare metadata (`node.name`, `.category`, `.about`, `.inputs`, `.outputs`,
  `.inlets`, `.outlets`, `.role` `"source"`/`"sink"`). **Patch `Script` nodes self-describe
  the same way** (`Node::declaredNode()`, `declaredParameters()`, `declaredInterfacesToVar`),
  except `node.role` (library-only). A non-compiling script returns null from both
  accessors so reload never strips its name/ports/cables.
- **Signals** (`emit.signal`, `on.signal`) carry a `double` on separate buffers so
  `MidiEvent` stays 8 bytes and decisions never reach the host; they are ordinary graph
  edges (topologically ordered, cycles refused). Receivers keep state in `local`s; inlets
  have no starting defaults. Patch-wide globals (`global.x`) were rejected on the
  **palette test** (a library node must stand alone without depending on a patch namespace)
  and invisible-edge grounds; signals are nameless for the same reason (ports are the name,
  `Value` + signal cables shares a control). `MidiEvent::flags` stays reserved for
  orthogonal per-event provenance.
- **The window explains the principle:** library → patch → the selected node's script →
  the controls it declares, all on screen at once by default (`docs/screenshot.png` is that
  window; keep it possible to take). `ScriptView` is one element in two places — docked
  under the canvas following the selection, or over the middle (`Enter`, double-click) — so
  cursor and undo survive the move. Docked, it never takes focus on selection (Backspace
  and Space belong to the canvas). Built-ins show read-only with `Edit a copy…`;
  `controls.ts` finds the `params.x =` lines the value badges go on.
- **Script editor invariants** (one editor for both patch and library scripts; editing a
  library script edits the file for every patch; `Save to library` converts the node to
  `user.<name>` without leaving a copy):
  - Library scripts are named before creation (no untitled-file state), while the anonymous
    `Script` node stays for zero-friction patch-local experiments.
  - `applied.texts` baseline refreshes on every `load()` reload (not only on Apply), and
    `load()` preserves canvas selection *and `measured`* across focus rescans (an unmeasured
    node is hidden, and the click that focused the window would land on empty paper).
    Unsaved library text is kept per type (`drafts.ts`) when the
    selection moves on. `Revert` intentionally has no
    shortcut.
  - Focus rescans skip while a *patch* script has unapplied edits, but run for an unsaved
    *library* script and warn if the file changed on disk underneath.
  - `Save to library` and `Rename` apply the updated node type to the plugin *before*
    reloading.

## Audio thread (`process()`)

No allocation, no locks, no logging.

- Transposing, dropping or rerouting a **note-on** must go through `NoteRouter` so the
  matching note-off follows it (no stuck notes).
- Events with `sampleOffset` past block end are parked by the runner and released later.
- Handle **zero-sample blocks** without deferring events on them.
- Audio thread only *try-locks* `graphLock` (passes MIDI through if contended); message
  thread may hold it freely.

## Lua and `ScriptNode` invariants

- **PUC Lua 5.4 & C-call boundary:** everything restable runs via `lua_resume` on a
  pooled coroutine, never across a `lua_pcall` C trampoline (`attempt to yield across a
  C-call boundary`). Tracebacks wrap the body in yieldable Lua-level `pcall`. GC is
  stopped and stepped once per block in allocation-dosed increments under the 4 MB cap.
- **Lua registry, never main-state stack indices:** handlers run on coroutines frames deep
  where positive main-state stack indices hit unrelated slots (leaving the ramp curves
  table on the stack segfaulted). Anything reachable from a running script lives in the
  registry, and nested `pcall`s (e.g. curve functions) push their traceback handler.
- **`checkOutlet` upvalue contract:** reads the outlet-name table from `lua_upvalueindex(1)`,
  so every C function calling it — including `ramp.stop` — must be registered as a closure
  over that table, never `lua_pushcfunction`.
- **Per-line pool objects:** every callback argument table for a restable handler (`event`,
  `signal`, `note_end`) lives *per line* in the 32-line pool, never shared per node.
- **4-stream merge in `process()`:** signals, MIDI events, waking lines and ramps merge in
  offset order with ties broken strictly **`signal → event → line → ramp`**, re-querying
  all four streams after every dispatch. `lastPpq` advances immediately after the
  relocation check, *before* `startParts()`, so `now()` sees the current block on first
  breath. `every()` stays a Lua iterator (no C-yield continuations), compiles top-level
  `every(d, fn)` to a synthetic part (`every#N`), takes a 0-beat first rest on grid points
  so sample-0 events run first, and fires exact block-boundary points once. `rest.to(bar)`
  reads the host bar downbeat rather than `ppq % bar`.
- **`OwedNote` & `EndedNote`:** `OwedNote` stays POD (`char[24]` tag, no `luaL_ref`) so
  resets cannot leak. Endings queue into `EndedNote` (never dispatched inline from
  `releaseDueNotes`, `releaseGatedNotes` or `emit.note_off`) and drain in a multi-round
  `releaseDueNotes` loop whose write cursor resets *once per block* (queue ceiling bounds
  same-block recursion). `OwedNote::startsIn` ensures a scheduled note cancelled before
  sounding never fires `on.note_end`. Teardown/flush paths never invoke Lua.
- **Graph wiring & compile checks:** `Node::graphWired` (building `s.from`/`s.outlet`
  tables) runs strictly *after* topological reorder. Broken patch scripts report their own
  compile error before dangling-cable symptoms; `describeScript` fails on non-compiling
  scripts instead of returning default ports. Compile checks reject duplicate `on.*`
  handlers and 2+-char handler/part parameter names shadowing prelude vocabulary (via
  `lua_getlocal`; 1-char names like `p`/`f` are exempt).
- **Ramps:** scheduled by index (`i / n`) in beats (never an accumulator) so tempo changes
  stretch an in-flight ramp and `to` lands without drift. Curve names (`linear`, `ease_in`,
  `ease_out`, `ease`) are reserved to be shared with future macro curves.

## UI → engine bridge & editor invariants

- `setParam` — numeric atomic write. Immediate, no rebuild.
- `applyDocument` — recompiles and swaps graph (structural edits, script bodies).
- `saveDocument` — stores patch only (positions); must not rebuild.
- `checkScript` — parse-only syntax check while typing; changes nothing.
- `setMacros` — re-resolves routing under `graphLock` (**no rebuild**, so Lua states
  survive). `setMacro` — moves one host parameter for DAW recording.
- `saveScript` / `renameScript` / `deleteScript` / `readScript` — only `ScriptRegistry`
  touches disk; mutations write, rescan and recompile in one call, returning catalogue +
  `library` status (refusals write nothing).
- `rescanScripts` — called on window focus; compares library fingerprint and **rebuilds
  nothing when unchanged** (alt-tabbing must not reset Lua states).
- `getUiState` / `setUiState` — `UiSettings` persists layout in `editor.settings` (not
  `localStorage`, which Windows WebView2 wipes in temp). C++ never inspects it; keep layout
  out of `GraphJson` and never persist transient state (open script view, per-sitting
  `ProposalReview` dismissals).
- **No panel opens, closes or folds on its own.** Narrowing shrinks docks to floors and
  restores widths on widen; errors badge the status bar. A surface opens only in direct
  response to a user action/request: clicking a macro opens the inspector (`selectMacro` in
  `App.tsx`), and a script proposal opens `ProposalReview` in the script editor **without
  stealing keyboard focus**, staying all-or-nothing (no per-hunk accept outside
  `acceptAiProposal`).
- **One window:** script editor stays in-window (detached native window fights DAWs and
  needs a second WebView2 on Windows).
- **Never drop unknown parameter values on reload:** `withDefaults` in `ui/src/graphModel.ts`
  fills missing defaults and keeps all existing values (on reload a `Script` node only has
  the catalogue's `code` descriptor until `applyNodeInterfaces` arrives).

## The assistant

Optional: unconfigured, `getCatalog` reports unavailable and UI draws none of it. Nothing
in `src/ai/` may be reachable from `process()`, nothing is sent unasked (no background
indexing/telemetry), and the assistant never creates library node types directly.

- **Lives in C++** to avoid synthetic-origin CORS (`juce://juce.backend/` / `https://juce.backend/`)
  and plain-HTTP LAN blocking, isolate keys from the web view, let turns outlive editor
  close, and allow fake-`HttpTransport` unit tests.
- **`NEEDS_CURL TRUE` on the plugin target** (not `-DJUCE_USE_CURL=1`, which warns against
  JUCE's default): required for Linux TLS (`WebInputStream` falls back to raw sockets
  without it).
- **Worker thread only does network.** All document/registry/graph reads run on the message
  thread without cross-thread blocking (marshalling and blocking deadlocks destructors).
  `cancel()` is async; every turn has a monotonic generation guard dropping stale worker
  results, and synthetic tool-call IDs (`call_N`) are unique process-wide.
- **Nothing compiled in for `read_reference`:** serves only bundled built-in scripts and
  user Markdown skills. Tools earn a round trip only for large, optional data (the full
  API sits in the system prompt). Never refuse a repeated `read_reference` (trimmed context
  makes refusals false from the model's view; `turn.readSomethingTwice` detects low context
  instead). Put binary-contents claims in tests, asserting desired shape.
- **Proposal-only writes:** applying recompiles every script node mid-playback, canvas has
  no undo, and diffs teach Lua. `check_script` runs top-level Lua (`inspectScript`) under
  `maxHookCallsAtLoad` so infinite loops cannot freeze the DAW. `Accept` goes through
  `applyDocument` / `saveScript` and calls `tellEditorTheDocumentChanged()`.
- **State, privacy & status:** chats live on disk with only `chatId` in the document
  (`restoreChatId` re-injects it on editor saves; `liveIds` forks on DAW duplication).
  `patchScopeEnabled` is enforced in `AiService::send`, never only UI. `get_status` reads a
  rolling log copy + atomic MIDI counter without draining monitor queues.

## Macros

Sixteen fixed host parameters (`macro1`…`macro16`): `numMacros` and IDs are a permanent
DAW-project contract — never rename, reorder or hide dynamically. `MacroRouting` applies
once per block on the audio thread.

- **Routing table dies with its graph inside the same `graphLock`** (holds `ParameterSet*`
  into graph nodes).
- **Pruning:** `resolve()` checks node parameters (precedence: absent node → keep unrouted;
  failed script → keep unrouted; missing `paramId` → drop; textual → drop; already claimed
  → drop); `pruneMacrosToNodes` checks the *patch* on successful apply (never the lagging
  running graph).
- **`applyDocument` preserves macros when `macros` is omitted** (editor sends structural
  edits without `macros`; only documents carrying `macros` replace them).
- **Never write back to the host:** quantise only what the node sees (`setValueNotifyingHost`
  fights read-mode automation and is illegal on the audio thread). `getText` formats units.
  `setStateInformation` restores values as fallback; automation overwrites block 1.
- **Sync & UI pitfalls:** keep `Macros.cpp::mapped()` in sync with `ui/src/format.ts` (and
  toggles with `MacroParameter.cpp`). Match targets by `(nodeId, paramId)`, keep
  `beginChangeGesture`/`endChangeGesture` 1:1 (guard key auto-repeat and pointer release
  outside slider), don't block text inputs per keystroke, and don't let the 200 ms poll
  overwrite an active drag.
- **The line macros do not cross:** mops never reimplements DAW automation (no lanes,
  breakpoint editors, or "at bar 33" — answer timeline-automation requests with a macro
  mapping). Event-provoked gestures (e.g. a CC ramp on note-on) belong in scripts; scripts
  emit MIDI/signals and never write `params.*`.

## Rejected designs and boundaries (read before proposing)

- **Cross-instance communication (deliberately unbuilt):** host owns instance order and
  runs unrelated instances concurrently; `sampleOffset` is block-local, `ppqPosition`
  vanishes when stopped, and out-of-process sandboxing (Bitwig, Reaper, Cubase) silently
  breaks statics. Invisible side channels (bus, shared memory, virtual MIDI, OSC, shared
  `lua_State`, SysEx, file polling) cause bounce divergence, cannot reject A → B → A loops,
  and break self-contained presets; virtual MIDI also lacks a Windows creation API and
  needs a daemon. **Gates:** (1) single-instance multi-channel routing proven insufficient
  (Ableton Live flattening channels qualifies, pointing to host MIDI below, not a bus);
  (2) bus/side-channel needs slowly changing *state* (not per-note events), or host MIDI
  wiring is accepted; and for any bus/side-channel (not host MIDI): (3) defined answer for
  reversed execution order, (4) visible `"nobody is sending on X"` UI state. Try a
  host-MIDI Lua pair (`link.out`/`link.in`, zero C++) first; any bus must put channel name
  in a node parameter (palette test), never new Lua syntax.
- **Line pool & clock callbacks:** fixed 32-line pool (dynamic allocation turns loud
  refusal into 4 MB OOM). Never ban `rest()` via syntactic lint (`YieldReason::budget`
  stacks identically — guard on runtime state). Clock callbacks (`on.block`, `every`) own
  ≤ 1 line and drop missed ticks (no off-grid bursts); full pool passes incoming events
  through unprocessed (keeping note-offs via `NoteRouter`).
- **Scripting API:** no `after(d, fn)`/timers; no global `step`/`on.step`; no
  `every("name", d, fn)`; no `on.note_start`, closure `ended = fn`, or `why = "reset"`;
  ramps are not `line`+`rest` sugar, not pre-emitted `at` (256-event cap, unrecallable),
  and not `repeat = true` (use LFO); no standalone `chord.parse` (lead-sheet `progression`
  only); no feel/groove curves in the API.
- **Macros:** exclusive ownership (no knob+offset), no macro-to-macro mappings, no macro
  outputs.

## Debugging, plugin shape and style

- **Debug bottom-up:** (1) engine (`EngineTests.cpp`) → (2) JSON (`JsonTests.cpp`) →
  (3) processor (`ProcessorTests.cpp`) → (4) editor reload/round-trip (`ui/src/*.test.ts`)
  → (5) host (status bar shows what the engine is actually running — a yellow dot means
  it disagrees with the editor; empty monitor = no MIDI reaching plugin). Plugin-only
  issues belong in the headless standalone, not preview.
- **Plugin shape:** instrument with MIDI output by default (Cubase rejects audio-less VST3
  and routes MIDI only to instruments); `-DMOPS_AS_INSTRUMENT=OFF` builds pure MIDI effect
  for Logic/Live (changing requires DAW rescan).
- **Style:** JUCE C++ conventions (`foo (bar)`, `//====` dividers). Sparse comments
  explaining *why*, not what.
