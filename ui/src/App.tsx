import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import {
  addEdge,
  Background,
  BackgroundVariant,
  MiniMap,
  ReactFlow,
  useEdgesState,
  useNodesState,
  useReactFlow,
  useViewport,
  type Connection,
  type Edge,
  type NodeTypes,
  type OnSelectionChangeParams,
} from "@xyflow/react";
import "@xyflow/react/dist/style.css";

import * as ai from "./ai";
import * as backend from "./backend";
import { CanvasContext, type CanvasFacts } from "./canvasContext";
import type { Command } from "./commands";
import { AiSettings } from "./components/AiSettings";
import { Assistant } from "./components/Assistant";
import { EditorFontSize } from "./components/CodeEditor";
import { Finder } from "./components/Finder";
import { Inspector } from "./components/Inspector";
import { MacroInspector } from "./components/MacroInspector";
import { MacroStrip } from "./components/MacroStrip";
import { monitorRowLimit, MonitorDock, type Problem } from "./components/Monitor";
import { Palette } from "./components/Palette";
import { ProposalReview } from "./components/ProposalReview";
import { PipelineNode } from "./components/PipelineNode";
import { ScriptView } from "./components/ScriptView";
import { blankScript, NameScript, suggestName } from "./components/ScriptDialogs";
import { Splitter } from "./components/Splitter";
import { StatusBar, type EngineState } from "./components/StatusBar";
import { TitleBar, type Crumb } from "./components/TitleBar";
import { keyLabel, keys, matches } from "./keys";
import { controlValues } from "./controls";
import { drafts } from "./drafts";
import { useBuiltInScript, useLibraryScript } from "./libraryScript";
import { useAiChat } from "./useAiChat";
import { hostReadout, macroTargetValue } from "./format";
import {
  anyDockOpen,
  clamp,
  codeHeightRange,
  defaultUiState,
  fitColumns,
  flushUiState,
  libraryWidthRange,
  loadUiState,
  minCanvasWidth,
  rightWidthRange,
  splitterWidth,
  stepFontSize,
  storeUiState,
  toggleAllDocks,
  wantedColumns,
  type Columns,
  type RightPanel,
  type UiState,
  type View,
  type ViewLayout,
} from "./uiState";
import {
  descriptorFor,
  documentToFlow,
  flowToDocument,
  isScriptNode,
  isSignalHandle,
  libraryTypeOf,
  makeNodeId,
  quickScriptPatch,
  quickScriptSlot,
  scriptKey,
  scriptSignature,
  scriptTexts,
  structureSignature,
  withDefaults,
  type MopsNode,
} from "./graphModel";
import { macroCount } from "./types";
import type {
  Catalog,
  GraphErrorEntry,
  LogEntry,
  MacroDefinition,
  MonitorEvent,
  NodeInterface,
  NodeTypeDescriptor,
} from "./types";

const emptyMacros = (): MacroDefinition[] =>
  Array.from({ length: macroCount }, () => ({ name: "", value: 0, targets: [] }));

const nodeTypes: NodeTypes = { mops: PipelineNode };

/** Long enough that a burst of edits -- or typing, with Auto Apply on -- is one rebuild. */
const rebuildDelayMs = 600;
const layoutSaveDelayMs = 800;
/** Short enough to read as an answer to what was just typed rather than as an event. */
const syntaxCheckDelayMs = 250;
const statusPollMs = 200;

/** What the canvas keeps above the script. `.stage` in the stylesheet says the same. */
const minStageHeight = 140;

const plural = (count: number, word: string) => `${count} ${word}${count === 1 ? "" : "s"}`;

/** Where focus is somewhere a key is text rather than a command. */
const typingIn = (target: EventTarget | null) =>
  target instanceof HTMLElement &&
  (target.isContentEditable || ["INPUT", "TEXTAREA", "SELECT"].includes(target.tagName));

export default function App() {
  const [catalog, setCatalog] = useState<Catalog | null>(null);
  const [loaded, setLoaded] = useState(false);

  const [nodes, setNodes, onNodesChange] = useNodesState<MopsNode>([]);
  const [edges, setEdges, onEdgesChange] = useEdgesState<Edge>([]);

  // Off by default: a script recompiled on every keystroke spends most of its time being
  // a broken node, and the graph is swapped under the player each time it does.
  const [autoApply, setAutoApply] = useState(false);

  const [errors, setErrors] = useState<GraphErrorEntry[]>([]);
  const [scriptErrors, setScriptErrors] = useState<Record<string, string>>({});
  const [monitorEvents, setMonitorEvents] = useState<MonitorEvent[]>([]);
  const [logs, setLogs] = useState<LogEntry[]>([]);
  const nextRowId = useRef(1);
  const [overflow, setOverflow] = useState(false);
  const [engineGraph, setEngineGraph] = useState<{ nodes: number; connections: number } | null>(null);

  // The macros are the engine's, not the canvas's: it prunes mappings whose target has
  // gone and hands back what survived, so every edit goes there and comes back.
  const [macros, setMacros] = useState<MacroDefinition[]>(emptyMacros);
  const [selectedMacro, setSelectedMacro] = useState<number | null>(null);

  /** Which macro is being dragged, if any. The status poll must not write over a knob
      the user has hold of -- the value it carries is always a little behind. */
  const draggingMacro = useRef<number | null>(null);

  // How the window is arranged. Stored beside the plugin's settings rather than in the
  // patch: a preset carries what the plugin plays, not where somebody put their panels.
  const [ui, setUi] = useState<UiState>(defaultUiState);
  const [uiLoaded, setUiLoaded] = useState(false);
  const app = useRef<HTMLDivElement>(null);
  const desk = useRef<HTMLDivElement>(null);

  /** How wide the window is, which is what the columns have to fit into. The host sizes
      the window, not this editor, so it is measured rather than assumed. */
  const [appWidth, setAppWidth] = useState(1100);

  /** Lines that have arrived while the monitor was folded away. The count is all the
      notice they get -- nothing here opens a panel by itself. */
  const [unread, setUnread] = useState(0);
  const monitorOpen = useRef(false);

  /** Whether MIDI came in, or went out, since the last look -- the two dots on the status bar. */
  const [activity, setActivity] = useState({ in: false, out: false });

  /** Emptying one of the lists, from wherever it is being read -- the dock and the script
      editor show the same two, so there is one of each of these rather than a pair per
      place. The overflow badge goes with the MIDI, being about events that would have
      been in that list, and the count on the fold goes with either: whatever it was
      counting is not there to be read any more. */
  const clearMidi = useCallback(() => {
    setMonitorEvents([]);
    setOverflow(false);
    setUnread(0);
  }, []);

  const clearLogs = useCallback(() => {
    setLogs([]);
    setUnread(0);
  }, []);

  /** Which script has the window, if any. Deliberately not stored: it is a place you
      are, and reopening a patch into a full-screen text editor would be a surprise. */
  const [focusId, setFocusId] = useState<string | null>(null);

  // The assistant's settings, which are a place you visit rather than stay -- so not
  // stored. Whether its column is open is, with the rest of the layout.
  const [aiSettingsOpen, setAiSettingsOpen] = useState(false);

  /** Stable, so that the memo on the assistant panel means something: a new arrow every
      render is a new prop every render, and the panel would redraw whenever MIDI did. */
  const openAiSettings = useCallback(() => setAiSettingsOpen(true), []);

  /** A script of the user's opened on its own -- from the palette, rather than from a
      node in the patch. The editor is the same one either way; this says which script it
      is about when the canvas is not the one saying. */
  const [editingType, setEditingType] = useState<string | null>(null);

  /** A script on its way into the library, and the node it came from when it came from
      one. Every script is named before it is written, so this is the only door in. */
  const [naming, setNaming] = useState<{ nodeId: string | null; source: string; copy?: boolean } | null>(null);

  /** The three ways the big editor is opened and shut. One at a time on purpose: it
      shows one script, and which one is either a node on the canvas or a script in the
      library -- never both, and never one left pointing at the other. */
  /** Opening a script puts a macro down: beside the code the inspector column is about
      the script, and a macro left selected would keep it about something else. */
  const openNode = useCallback((nodeId: string) => {
    setEditingType(null);
    setSelectedMacro(null);
    setFocusId(nodeId);
  }, []);

  const openScript = useCallback((type: string) => {
    setFocusId(null);
    setSelectedMacro(null);
    setEditingType(type);
  }, []);

  const closeEditor = useCallback(() => {
    setFocusId(null);
    setEditingType(null);
  }, []);

  /** Which of the two views the window is in, for whatever has to ask from outside a
      render -- picking a macro opens the right dock of the view it was picked in. */
  const viewRef = useRef<View>("patch");

  /** One view's docks changed, and nothing else. */
  const setLayout = useCallback((view: View, change: Partial<ViewLayout>) => {
    setUi((current) => ({ ...current, [view]: { ...current[view], ...change } }));
  }, []);

  //============================================================================
  /** Which node is selected belongs to the canvas rather than being copied out of it:
      React Flow keeps `selected` on the node and reports every change back through
      `onNodesChange`, so reading the node list is reading the only answer there is.
      Keeping a second copy here is what made the editor spin -- two writers of one
      fact, each undoing the other, once per render. */
  const selectedNode = useMemo(() => nodes.find((node) => node.selected) ?? null, [nodes]);
  const selectedId = selectedNode?.id ?? null;

  /** Selecting a node is writing it to the canvas, and nowhere else. The right-hand
      column shows a node or a macro and never both, so the two are made exclusive here
      rather than watched for afterwards: whichever is picked puts the other down. */
  const selectNode = useCallback(
    (nodeId: string | null) => {
      setNodes((current) => {
        let changed = false;

        const next = current.map((node) => {
          const selected = node.id === nodeId;

          if (!!node.selected === selected) return node;

          changed = true;

          return { ...node, selected };
        });

        return changed ? next : current;
      });

      if (nodeId !== null) setSelectedMacro(null);
    },
    [setNodes],
  );

  /** Picking a macro is asking to see it, so the inspector opens for it -- the one dock
      that opens without its own switch, and only ever on a click. */
  const selectMacro = useCallback(
    (index: number) => {
      setSelectedMacro(index);
      setLayout(viewRef.current, { right: true, rightPanel: "inspector" });
      selectNode(null);
    },
    [selectNode, setLayout],
  );

  /** Picking a node on the canvas is the one way in that cannot go through `selectNode`,
      so it is the one place the macro has to be put down from outside. Stable on
      purpose: React Flow runs this whenever the prop's identity changes, and an inline
      function changes on every render -- which is what turned a disagreement about the
      selection into a loop rather than a wrong answer. */
  const canvasSelectionChanged = useCallback(({ nodes: selection }: OnSelectionChangeParams) => {
    if (selection.length > 0) setSelectedMacro(null);
  }, []);

  //============================================================================
  useEffect(() => {
    void loadUiState().then((stored) => {
      setUi(stored);
      setUiLoaded(true);
    });

    return flushUiState;
  }, []);

  useEffect(() => {
    if (uiLoaded) storeUiState(ui);
  }, [ui, uiLoaded]);

  // The window's width, followed as the host resizes it. Only once there is a window:
  // until the catalogue arrives the editor is a loading line and has no columns.
  const ready = catalog !== null;

  useEffect(() => {
    const element = app.current;

    if (!element) return;

    const observer = new ResizeObserver(() => setAppWidth(element.clientWidth));
    observer.observe(element);
    setAppWidth(element.clientWidth);

    return () => observer.disconnect();
  }, [ready]);

  const { screenToFlowPosition } = useReactFlow();

  // A script node's name, its controls and its ports all come from the script it is
  // running, so what the inspector shows and what the canvas draws for it are not what
  // the catalogue says its type has. The engine reports the difference; applying it to
  // the node's descriptor is all it takes.
  const applyNodeInterfaces = useCallback(
    (published: NodeInterface[] | undefined) => {
      if (!published?.length) return;

      setNodes((current) => {
        let changed = false;

        const next = current.map((node) => {
          const entry = published.find((p) => p.nodeId === node.id);

          if (!entry) return node;

          // Only what the node claimed of its own: a node that says nothing about its
          // ports is described by its type, and overwriting them with nothing would
          // erase the ports of every node that is not a script.
          const own = {
            ...(entry.name ? { name: entry.name } : {}),
            ...(entry.category ? { category: entry.category } : {}),
            ...(entry.description ? { description: entry.description } : {}),
            ...(entry.parameters ? { parameters: entry.parameters } : {}),
            ...(entry.inputs ? { inputs: entry.inputs } : {}),
            ...(entry.outputs ? { outputs: entry.outputs } : {}),
            ...(entry.inlets ? { inlets: entry.inlets } : {}),
            ...(entry.outlets ? { outlets: entry.outlets } : {}),
          };

          const descriptor = { ...node.data.descriptor, ...own };

          if (JSON.stringify(node.data.descriptor) === JSON.stringify(descriptor)) return node;

          changed = true;

          return { ...node, data: { descriptor, params: withDefaults(descriptor, node.data.params) } };
        });

        return changed ? next : current;
      });
    },
    [setNodes],
  );

  // Kept in refs so the debounced callbacks always send the latest state.
  const nodesRef = useRef(nodes);
  const edgesRef = useRef(edges);
  nodesRef.current = nodes;
  edgesRef.current = edges;

  //============================================================================
  const load = useCallback(async () => {
    const loadedCatalog = await backend.getCatalog();
    const document = await backend.getDocument();
    const flow = documentToFlow(document, loadedCatalog);

    setCatalog(loadedCatalog);

    // The canvas owns the selection and the document knows nothing about it, so a reload
    // would put every panel on the right back to "select a node". Reading the library
    // again is not something a person did to the patch -- it happens when the window
    // comes back to the front -- and it has to leave what they had selected selected.
    // Asked of the canvas as it is when this lands: the click that brought the window to
    // the front is often a click on a node, and arrives while the library is being read.
    //
    // The measured size stays for the same click's sake: React Flow hides a node it has
    // not measured, and a node hidden under the pointer is a click on empty paper.
    setNodes((current) => {
      const before = new Map(current.map((node) => [node.id, node]));

      return flow.nodes.map((node) => {
        const same = before.get(node.id);
        return same ? { ...node, selected: same.selected, measured: same.measured } : node;
      });
    });
    setEdges(flow.edges);

    if (flow.unknownTypes.length > 0) {
      setErrors([
        { nodeId: "", message: `unknown node types in this patch: ${flow.unknownTypes.join(", ")}` },
      ]);
    } else {
      setErrors([]);
    }

    // The scripts just read back are the scripts the engine has just been given: every
    // reload follows an apply on the plugin's side -- a rescan, a script saved, a
    // proposal accepted -- and `tellEditorTheDocumentChanged` is only ever called after
    // one. Recorded so that a patch already playing does not arrive with Apply lit, and
    // so that Reset can never put a script back to a version nothing is running.
    //
    // The scripts only. What the *structure* baseline does is decided a screen down, by
    // the effect that rebuilds the graph, and a signature moved here would be a rebuild
    // -- every Lua state restarted, every sounding note released -- for having come back
    // to the window.
    setApplied((current) =>
      current === null
        ? current
        : { ...current, scripts: scriptSignature(flow.nodes), texts: scriptTexts(flow.nodes) },
    );

    setMacros(await backend.getMacros());
    setLoaded(true);
    applyNodeInterfaces(await backend.getStatus().then((status) => status?.interfaces));
  }, [applyNodeInterfaces, setEdges, setNodes]);

  /** Every change to a name or a mapping goes through the engine, because only it knows
      which targets still exist. What comes back is what is really there. */
  const commitMacros = useCallback(async (next: MacroDefinition[]) => {
    setMacros(next);
    setMacros(await backend.setMacros(next));
  }, []);

  const mapParameter = useCallback(
    (nodeId: string, paramId: string, macroIndex: number | null) => {
      const next = macros.map((macro) => ({
        ...macro,
        // Wherever it lands, it leaves everywhere else: one parameter has one macro.
        targets: macro.targets.filter(
          (target) => !(target.node === nodeId && target.param === paramId),
        ),
      }));

      if (macroIndex !== null) {
        next[macroIndex] = {
          ...next[macroIndex],
          // No range: the engine fills in the parameter's own, which is what mapping
          // something means before anything more specific has been said.
          targets: [...next[macroIndex].targets, { node: nodeId, param: paramId }],
        };

        selectMacro(macroIndex);
      }

      void commitMacros(next);
    },
    [commitMacros, macros, selectMacro],
  );

  useEffect(() => {
    void load();
    return backend.onDocumentChanged(() => void load());
  }, [load]);

  /** Whether anything on screen would be lost by reading the plugin's copy of the patch
      again: a script typed into a node and not applied. That text lives nowhere else, and
      a reload builds the canvas from what the plugin has.

      Deliberately not *unsaved library work*, which is safe: the editor holds that itself,
      and being told the file changed underneath it is exactly what somebody in that
      position needs to hear before they press Save.

      Written on every render, read from an effect that outlives them. */
  const unapplied = useRef(false);

  // A script the user has just written, or just fixed, becomes a node type here. The
  // engine has already recompiled the patch against the new catalogue by the time this
  // returns, so reloading is how the canvas catches up with it.
  const rescanScripts = useCallback(async () => {
    const rescanned = await backend.rescanScripts();
    await load();

    // A rescan that leaves the patch uncompilable keeps the old graph running, so the
    // reason has to be on screen -- load() has just cleared whatever was there.
    if (rescanned?.apply?.errors?.length) setErrors(rescanned.apply.errors);
  }, [load]);

  // The library is a folder, and a folder can be written to while mops is not looking:
  // a script edited in a text editor, or dropped in from somewhere. Coming back to the
  // window is when that has usually just happened, so it is when we look -- there is no
  // Rescan button any more, and nobody should have to know there was ever a reason for
  // one. It is cheap to be wrong about: a rescan that finds the library unchanged
  // rebuilds nothing and leaves every script in the patch running.
  //
  // Skipped while there is unapplied work on screen, because reloading the patch reads
  // the plugin's copy of it and that work is not in there yet.
  useEffect(() => {
    const look = () => {
      if (!unapplied.current) void rescanScripts();
    };

    window.addEventListener("focus", look);
    return () => window.removeEventListener("focus", look);
  }, [rescanScripts]);

  // Saving, renaming or deleting a script rescans on the plugin's side, so what comes
  // back is already the new catalogue: the same reload, and the same reason to keep
  // what the recompile said on screen.
  //
  // A rename is the one that would cost something. The node type the patch names has
  // stopped existing, and a patch naming a type that is not there loses those nodes when
  // it is read back -- so the patch on screen is rewritten to the new name first, before
  // anything reloads. Patches in other projects are not ours to fix, and still have to
  // be pointed at the new node type by hand.
  const libraryChanged = useCallback(
    async (changed: Catalog, renamed?: { from: string; to: string }) => {
      if (renamed) {
        const document = flowToDocument(nodesRef.current, edgesRef.current);

        if (document.nodes.some((node) => node.type === renamed.from)) {
          await backend.applyDocument({
            ...document,
            nodes: document.nodes.map((node) =>
              node.type === renamed.from ? { ...node, type: renamed.to } : node,
            ),
          });
        }
      }

      await load();
      if (changed?.apply?.errors?.length) setErrors(changed.apply.errors);
    },
    [load],
  );

  /** What a script node is holding, on its way into the library. Only the question here;
      what it becomes is `scriptNamed` below. */
  const saveToLibrary = useCallback((node: MopsNode) => {
    const code = node.data.descriptor.parameters.find((parameter) => parameter.type === "code");

    if (!code) return;

    setNaming({ nodeId: node.id, source: String(node.data.params[code.id] ?? "") });
  }, []);

  /**
   * A script has been written under a name for the first time.
   *
   * When it came from a node in the patch, that node *becomes* it: the type changes to
   * the new one and the code parameter goes, because the library holds the code now.
   * The alternative -- leaving a Script node behind with its own copy -- is what this
   * whole screen is for getting rid of. Two texts nobody asked for, drifting apart from
   * the moment they are made, and the editor unable to say which one you are in.
   *
   * The patch is applied before anything reloads, for the same reason renaming does it:
   * `load()` reads the document back from the plugin, and the plugin's copy is still the
   * old node until we have said otherwise.
   */
  const scriptNamed = useCallback(
    async (type: string, from: { nodeId: string | null; source: string }, changed: Catalog) => {
      setNaming(null);

      // The dialog has just written this file, and may have replaced one that had
      // unsaved text waiting for it.
      drafts.forget(type);

      const descriptor = from.nodeId === null ? undefined : descriptorFor(changed, type);

      if (from.nodeId === null || !descriptor) {
        await load();
        openScript(type);
        return;
      }

      const document = flowToDocument(nodesRef.current, edgesRef.current);

      await backend.applyDocument({
        ...document,
        nodes: document.nodes.map((node) =>
          node.id === from.nodeId
            ? { ...node, type, params: withDefaults(descriptor, node.params) }
            : node,
        ),
      });

      await load();

      // Straight back to writing it, where it was being written -- what changed is what
      // the editor says it is, which is the point of having done this. Under the canvas
      // it follows the selection, so there is nothing to open.
      if (viewRef.current === "script") openNode(from.nodeId);
    },
    [load, openNode, openScript],
  );

  /** How many nodes in the patch are each node type, so the library can say what
      renaming or deleting one is about to cost. */
  const typeUsage = useMemo(() => {
    const counts: Record<string, number> = {};

    for (const node of nodes) {
      counts[node.data.descriptor.type] = (counts[node.data.descriptor.type] ?? 0) + 1;
    }

    return counts;
  }, [nodes]);

  //============================================================================
  // Structure changes rebuild the graph; everything else only gets stored. Script bodies
  // are a structure change the person is in the middle of making, so they wait to be
  // applied -- unless they have asked for the old behaviour with Auto Apply.
  const structure = useMemo(() => structureSignature(nodes, edges), [nodes, edges]);
  const scripts = useMemo(() => scriptSignature(nodes), [nodes]);
  const [applied, setApplied] = useState<{
    structure: string;
    scripts: string;
    /** The code as the engine got it, which is what lets the editor say whether what is
        being read is what is being played -- and put it back when it is not. */
    texts: Record<string, string>;
  } | null>(null);

  const apply = useCallback(async () => {
    const currentNodes = nodesRef.current;
    const currentEdges = edgesRef.current;

    // Recorded before the round trip: what is on its way to the engine is applied as far
    // as anything editing meanwhile is concerned.
    setApplied({
      structure: structureSignature(currentNodes, currentEdges),
      scripts: scriptSignature(currentNodes),
      texts: scriptTexts(currentNodes),
    });

    const result = await backend.applyDocument(flowToDocument(currentNodes, currentEdges));
    setErrors(result?.errors ?? []);
    applyNodeInterfaces(result?.interfaces);

    // A structural edit can delete the node a macro drove, and a mapping dies with its
    // target -- so what the engine hands back is the list, not what we sent.
    if (result?.macros) setMacros(result.macros);
  }, [applyNodeInterfaces]);

  useEffect(() => {
    if (!loaded) return;

    if (applied === null) {
      setApplied({ structure, scripts, texts: scriptTexts(nodesRef.current) });
      return;
    }

    if (structure === applied.structure && !(autoApply && scripts !== applied.scripts)) return;

    const timer = window.setTimeout(() => void apply(), rebuildDelayMs);

    return () => window.clearTimeout(timer);
  }, [structure, scripts, applied, autoApply, loaded, apply]);

  // A structural edit carries the pending scripts along with it -- the engine is handed
  // the document as it stands -- so this is the only thing Apply is ever left to do.
  const scriptsPending = applied !== null && scripts !== applied.scripts;

  const applyScripts = useCallback(() => {
    if (scriptsPending) void apply();
  }, [apply, scriptsPending]);

  /** What the engine was last handed for one script, or nothing when it has been handed
      none -- a node added since the last apply, or a patch that has not compiled yet.
      The editor holds it up against what is on screen; that comparison is the whole of
      knowing whether the script being read is the script being played. */
  const appliedScript = useCallback(
    (nodeId: string, paramId: string) => applied?.texts[scriptKey(nodeId, paramId)],
    [applied],
  );

  // Selection is canvas-only and omitted from the saved document, so serialising here
  // keeps node clicks from scheduling redundant saveDocument calls.
  const persistedDocument = useMemo(
    () => (loaded ? JSON.stringify(flowToDocument(nodes, edges)) : ""),
    [nodes, edges, loaded],
  );

  useEffect(() => {
    if (!loaded) return;

    const timer = window.setTimeout(() => {
      void backend.saveDocument(flowToDocument(nodesRef.current, edgesRef.current));
    }, layoutSaveDelayMs);

    return () => window.clearTimeout(timer);
  }, [persistedDocument, loaded]);

  //============================================================================
  useEffect(() => {
    let cancelled = false;

    const poll = window.setInterval(async () => {
      const status = await backend.getStatus();

      if (cancelled || !status) return;

      const heard = {
        in: status.midi?.some((event) => event.dir === "in") ?? false,
        out: status.midi?.some((event) => event.dir === "out") ?? false,
      };

      setActivity((current) => (current.in === heard.in && current.out === heard.out ? current : heard));

      if (status.midi?.length) {
        const stamped = status.midi.map((event) => ({ ...event, id: nextRowId.current++ }));
        setMonitorEvents((current) => [...stamped, ...current].slice(0, monitorRowLimit));
      }

      if (status.logs?.length) {
        const stamped = status.logs.map((entry) => ({
          id: nextRowId.current++,
          text: `${entry.nodeId}: ${entry.message}`,
        }));
        setLogs((current) => [...stamped, ...current].slice(0, monitorRowLimit));
      }

      const arrived = (status.midi?.length ?? 0) + (status.logs?.length ?? 0);

      if (arrived > 0 && !monitorOpen.current) setUnread((current) => current + arrived);

      const nextErrors: Record<string, string> = {};

      for (const script of status.scripts ?? []) {
        if (script.error) nextErrors[script.nodeId] = script.error;
      }

      setScriptErrors((current) =>
        JSON.stringify(current) === JSON.stringify(nextErrors) ? current : nextErrors,
      );

      if (status.graph) {
        setEngineGraph((current) =>
          current && current.nodes === status.graph!.nodes && current.connections === status.graph!.connections
            ? current
            : status.graph!,
        );
      }

      applyNodeInterfaces(status.interfaces);

      // A lane the host is driving moves the macro, and the knob has to follow it. The
      // comparison needs slack: what comes back has been through a float parameter, so
      // it is never bit-for-bit what the slider sent and a plain !== would rebuild this
      // list five times a second for nothing.
      if (status.macros?.length) {
        const reported = status.macros;

        const settled = (index: number) =>
          index !== draggingMacro.current && reported[index] !== undefined;

        setMacros((current) =>
          current.some((macro, index) => settled(index) && Math.abs(macro.value - reported[index]) > 1e-4)
            ? current.map((macro, index) =>
                settled(index) ? { ...macro, value: reported[index] } : macro,
              )
            : current,
        );
      }

      if (status.overflow) setOverflow(true);
    }, statusPollMs);

    return () => {
      cancelled = true;
      window.clearInterval(poll);
    };
  }, [applyNodeInterfaces]);

  //============================================================================
  const addNode = useCallback(
    (descriptor: NodeTypeDescriptor, position?: { x: number; y: number }) => {
      const node: MopsNode = {
        id: makeNodeId(descriptor.type),
        type: "mops",
        position: position ?? { x: 260 + Math.random() * 200, y: 140 + Math.random() * 200 },
        data: { descriptor, params: withDefaults(descriptor, {}) },
      };

      // Added selected, which is all it takes to be the selection: the node list is
      // where the canvas keeps it, and where everything here reads it from.
      setNodes((current) => [
        ...current.map((entry) => (entry.selected ? { ...entry, selected: false } : entry)),
        { ...node, selected: true },
      ]);

      // The right-hand panel shows one or the other, so selecting a node has to let go
      // of the macro -- otherwise adding one leaves the macro inspector on screen and
      // the new node's controls nowhere.
      setSelectedMacro(null);
    },
    [setNodes],
  );

  const onConnect = useCallback(
    (connection: Connection) =>
      setEdges((current) =>
        addEdge(
          {
            ...connection,
            className: isSignalHandle(connection.sourceHandle) ? "edge--signal" : undefined,
          },
          current,
        ),
      ),
    [setEdges],
  );

  // A cable joins two ports of the same kind or it is not a cable. Refusing it here
  // means the wrong drag never becomes a document, rather than becoming one that fails
  // to compile a moment later.
  const isValidConnection = useCallback(
    (connection: Connection | Edge) =>
      isSignalHandle(connection.sourceHandle) === isSignalHandle(connection.targetHandle),
    [],
  );

  const handleNumberChange = useCallback(
    (nodeId: string, paramId: string, value: number) => {
      setNodes((current) =>
        current.map((node) =>
          node.id === nodeId
            ? { ...node, data: { ...node.data, params: { ...node.data.params, [paramId]: value } } }
            : node,
        ),
      );

      // Live parameters go straight to the engine: no rebuild, no interruption.
      void backend.setParam(nodeId, paramId, value);
    },
    [setNodes],
  );

  const handleTextChange = useCallback(
    (nodeId: string, paramId: string, value: string) => {
      setNodes((current) =>
        current.map((node) =>
          node.id === nodeId
            ? { ...node, data: { ...node.data, params: { ...node.data.params, [paramId]: value } } }
            : node,
        ),
      );
    },
    [setNodes],
  );

  const deleteNode = useCallback(
    (nodeId: string) => {
      setNodes((current) => current.filter((node) => node.id !== nodeId));
      setEdges((current) => current.filter((edge) => edge.source !== nodeId && edge.target !== nodeId));
    },
    [setEdges, setNodes],
  );

  //============================================================================
  // What the assistant may be asked about here. Derived from what is on screen and then
  // shown as a word you can read, never silently guessed: acting on the wrong scope is
  // the worst thing this feature can do.
  const aiAvailable = catalog?.ai?.available ?? false;

  const scopesFor = useCallback(
    (node: MopsNode | null | undefined, scriptType?: string | null) => {
      const list: { scope: string; label: string }[] = [];

      if (catalog?.ai?.patchScope !== false) {
        list.push({ scope: ai.patchScope(), label: "the whole patch" });
      }

      if (node?.data.descriptor.parameters.some((parameter) => parameter.type === "code")) {
        list.push({ scope: ai.nodeScope(node.id), label: `this script · ${node.id}` });
      }

      // The *node type*, when the type is a script of yours: a different conversation
      // about a different thing, because a node type outlives the patch it is used in.
      // Asked of the script being written rather than only of the node, since one can be
      // open with no node in the patch to be about.
      const library = scriptType ?? libraryTypeOf(node);

      if (library) {
        list.push({ scope: ai.libraryScope(library), label: `the node type · ${library}` });
      }

      // No fallback. An empty list is a real answer -- "let it see the whole patch" is
      // off and there is no script in front of you -- and filling it in with the patch
      // would hand the model the one thing that setting exists to withhold.
      return list;
    },
    [catalog],
  );

  const focusNode = focusId ? nodes.find((node) => node.id === focusId) : undefined;

  /** A script opened from the palette is still about the patch when the patch uses it:
      the first node of that type gets its controls, its log and its MIDI beside the
      code. There is only one copy of the script, so any of them would do. */
  const editingNode = editingType
    ? (nodes.find((node) => node.data.descriptor.type === editingType) ?? null)
    : null;

  /** The node the script view is about, when it has the middle. */
  const editorNode = (focusNode ?? editingNode) ?? null;
  const editorOpen = focusNode !== undefined || editingType !== null;

  /** The two views have their docks each, so which ones are open depends on which view
      has the middle. */
  const view: View = editorOpen ? "script" : "patch";
  const layout = ui[view];
  viewRef.current = view;
  monitorOpen.current = layout.monitor;

  /** The code on screen, wherever it is: the node it belongs to, and which of the three
      kinds of script it is. Under the canvas it is simply the selected node's. */
  const codeDocked = !editorOpen && layout.code;
  const codeNode = editorOpen ? editorNode : codeDocked ? selectedNode : null;
  const libraryType = editorOpen && !focusId ? editingType : libraryTypeOf(codeNode);
  const builtInType = codeNode && !isScriptNode(codeNode) ? codeNode.data.descriptor.type : null;
  const builtInScript = useBuiltInScript(builtInType);

  /** The right dock shows one panel; with no assistant configured that is the inspector,
      whatever was last chosen. */
  const rightPanel: RightPanel = aiAvailable ? layout.rightPanel : "inspector";

  /** The docks as drawn: what the layout asks for, fitted to the window. */
  const columns = fitColumns(appWidth, wantedColumns(ui, view));

  /** Dragging an edge moves one dock and the middle takes the difference, down to the
      point where it would stop being usable. It starts from the width as drawn rather
      than as stored, so that a dock the window has narrowed does not first have to be
      dragged through the width nobody can see before it moves. */
  const resize = useCallback(
    (edge: keyof Columns, dx: number) => {
      setUi((current) => {
        const total = app.current?.clientWidth ?? 1100;
        const drawn = fitColumns(total, wantedColumns(current, view));
        const edges = (drawn.library > 0 ? 1 : 0) + (drawn.right > 0 ? 1 : 0);
        const slack = total - drawn.library - drawn.right - edges * splitterWidth - minCanvasWidth;
        const range = edge === "library" ? libraryWidthRange : rightWidthRange;
        // The library's edge is on its right and the right dock's on its left, so the
        // same drag means opposite things to them.
        const wanted = drawn[edge] + (edge === "library" ? dx : -dx);
        const width = clamp(wanted, range.min, Math.max(range.min, Math.min(range.max, drawn[edge] + slack)));

        return { ...current, [`${edge}Width`]: width };
      });
    },
    [view],
  );

  /** The same for the edge between the canvas and the script under it. */
  const resizeCode = useCallback((dy: number) => {
    setUi((current) => {
      const room = (desk.current?.clientHeight ?? 600) - minStageHeight - splitterWidth;
      const max = Math.max(codeHeightRange.min, Math.min(codeHeightRange.max, room));

      return {
        ...current,
        codeHeight: clamp(Math.min(current.codeHeight, max) - dy, codeHeightRange.min, max),
      };
    });
  }, []);

  const userLocation = catalog?.scripts?.locations.find((location) => location.editable);
  const userScripts = userLocation?.scripts ?? [];

  /** The script under the editor, when what is under it is one of the user's. Everything
      that writes to the library goes through this and nothing else. */
  const libraryScript = useLibraryScript(libraryType, {
    location: userLocation,
    entries: userScripts,
    usage: libraryType ? (typeUsage[libraryType] ?? 0) : 0,
    onChanged: libraryChanged,
    // Under the canvas a renamed script is still the selected node's, and still there.
    onOpen: (type, why) => {
      if (why === "copy" || editorOpen) openScript(type);
    },
    onClosed: closeEditor,
    catalog,
  });

  //============================================================================
  // Which conversation each assistant is showing. Two, because they are two places: the
  // one in the inspector column follows what is selected on the canvas, and the one
  // beside the code is about the code it is beside.
  const [aiScope, setAiScope] = useState<string>("");
  const [codeScope, setCodeScope] = useState<string>("");

  useEffect(() => {
    setAiScope(
      selectedNode && isScriptNode(selectedNode) && !libraryTypeOf(selectedNode)
        ? ai.nodeScope(selectedNode.id)
        : ai.patchScope(),
    );
    // Keyed on the id rather than on the node. `selectedNode` is a new object whenever
    // anything in the node list changes, so depending on it would put the scope back to
    // the selection every time somebody turned a knob -- undoing a scope they had
    // switched by hand. Changing *which* node is selected is the only thing that should.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [selectedId]);

  const inspectorScopes = useMemo(() => scopesFor(selectedNode), [scopesFor, selectedNode]);
  const codeScopes = useMemo(
    () => scopesFor(editorNode, libraryType),
    [scopesFor, editorNode, libraryType],
  );

  // A script of yours is a node type, and that is what the conversation beside it is
  // about; anything else in the big editor is about the node it belongs to.
  useEffect(() => {
    if (libraryType) setCodeScope(ai.libraryScope(libraryType));
    else if (editorNode) setCodeScope(ai.nodeScope(editorNode.id));
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [editorNode?.id, libraryType]);

  // Whatever the two above chose, it has to be a scope that is actually on offer: patch
  // scope can be switched off in the settings, and a node can stop being a script under
  // you. Empty is a legitimate result, and the panel says so rather than falling back to
  // the patch. Both run after the effects that set a scope, so they get the last word.
  useEffect(() => {
    setAiScope((current) =>
      inspectorScopes.some((entry) => entry.scope === current)
        ? current
        : (inspectorScopes[0]?.scope ?? ""),
    );
  }, [inspectorScopes]);

  useEffect(() => {
    setCodeScope((current) =>
      codeScopes.some((entry) => entry.scope === current) ? current : (codeScopes[0]?.scope ?? ""),
    );
  }, [codeScopes]);

  //============================================================================
  // A script the assistant has offered for the one in the big editor is shown there, as a
  // diff over the code, rather than only as a card in the chat. Offers come from the
  // conversation beside the code, or from the patch's when it named this script.
  const editorTarget = libraryType ?? editorNode?.id ?? null;
  const reviewScopes = editorOpen && aiAvailable;
  const patchOffered = codeScopes.some((entry) => entry.scope === ai.patchScope());

  const [codeChat, setCodeChat] = useAiChat(reviewScopes ? codeScope : "");
  const [patchChat, setPatchChat] = useAiChat(reviewScopes && patchOffered ? ai.patchScope() : "");

  /** Offers put aside with Later, as `scope|id`. Not stored: an offer is answered in the
      sitting it was made in, and the chat still has every one of them. */
  const [setAside, setSetAside] = useState<string[]>([]);

  const review = (() => {
    // Docked, there is still a target, and the chats are only emptied by an effect: without
    // the first half an offer would show in the dock for a frame on the way back there.
    if (!reviewScopes || !editorTarget) return null;

    for (const [chat, setChat] of [
      [codeChat, setCodeChat],
      [patchChat, setPatchChat],
    ] as const) {
      const proposal = ai.openScriptProposal(chat, editorTarget, (entry) =>
        setAside.includes(`${chat.scope}|${entry.id}`),
      );

      if (proposal) return { scope: chat.scope, proposal, error: chat.error, setChat };
    }

    return null;
  })();

  /** What the editor holds: what accepting would replace, and so what the diff is from.
      A script of yours not read yet has no answer, and nothing is shown until it does. */
  const codeParameter = editorNode?.data.descriptor.parameters.find((p) => p.type === "code");
  const editorText = libraryType
    ? libraryScript?.ready
      ? libraryScript.source
      : null
    : codeParameter && editorNode
      ? String(editorNode.data.params[codeParameter.id] ?? "")
      : null;

  const userScriptsRef = useRef(userScripts);
  userScriptsRef.current = userScripts;

  /** Whether a proposed script has an editor to be read in: a script node in this patch,
      or a script in the library. Read through refs so that the assistant column, which
      is memoised, is not redrawn every time a knob turns. */
  const canReview = useCallback(
    (proposal: ai.AiProposal) =>
      isScriptNode(nodesRef.current.find((node) => node.id === proposal.target)) ||
      userScriptsRef.current.some((entry) => entry.type === proposal.target),
    [],
  );

  const reviewProposal = useCallback(
    (scope: string, proposal: ai.AiProposal) => {
      setSetAside((current) => current.filter((key) => key !== `${scope}|${proposal.id}`));

      if (isScriptNode(nodesRef.current.find((node) => node.id === proposal.target))) {
        selectNode(proposal.target);
        openNode(proposal.target);
      } else {
        openScript(proposal.target);
      }
    },
    [openNode, openScript, selectNode],
  );

  // A node deleted closes the big editor rather than leaving it open over nothing.
  useEffect(() => {
    if (focusId && !nodesRef.current.some((node) => node.id === focusId)) {
      setFocusId(null);
    }
  }, [focusId, nodes]);

  /** Back to the canvas, from any kind of script. Unsaved work in the library is the one
      thing leaving can cost -- what is typed into the patch's own scripts is in the patch
      already -- and only when leaving puts it out of sight: the script of the selected
      node is still there under the canvas. */
  const leaveEditor = () => {
    const staysOnScreen = ui.patch.code && libraryType !== null && libraryTypeOf(selectedNode) === libraryType;

    if (libraryScript && !staysOnScreen) libraryScript.leave(closeEditor);
    else closeEditor();
  };

  const closeToPatch = useRef(leaveEditor);
  closeToPatch.current = leaveEditor;

  //============================================================================
  /** Whose script is being written: the one in the middle when there is one, and the
      selected node when there is not. Read rather than mirrored -- keeping the selection
      pointed at the open script made it a second writer of something the canvas already
      owned, and the two undid each other once per render. */
  const editedNode = editorNode ?? selectedNode;

  // Whether a script parses is not something applying it has to answer: the engine will
  // read it without running it, so a missing `end` is reported as it is typed rather
  // than saved up for the rebuild.
  const scriptParam = editedNode?.data.descriptor.parameters.find((p) => p.type === "code");
  const scriptText =
    scriptParam && editedNode ? String(editedNode.data.params[scriptParam.id] ?? "") : null;

  const [syntaxError, setSyntaxError] = useState("");

  // Cleared outright when another script is opened: the message belongs to the script it
  // came from, and waiting out the delay would show it against somebody else's code.
  useEffect(() => setSyntaxError(""), [editedNode?.id]);

  useEffect(() => {
    if (scriptText === null) return;

    let cancelled = false;

    const timer = window.setTimeout(async () => {
      const message = await backend.checkScript(scriptText);

      // Each keystroke cancels the check before it, so the last answer is the only one
      // that can still arrive -- and it is the one about the text on screen.
      if (!cancelled) setSyntaxError(message);
    }, syntaxCheckDelayMs);

    return () => {
      cancelled = true;
      window.clearTimeout(timer);
    };
  }, [scriptText]);

  unapplied.current = scriptsPending;

  /** What to show against one node's code. A script that does not parse has nothing else
      worth saying about it, and the engine's report is about the last version applied
      rather than the one being written -- so the check comes first, for the one node it
      was run against. */
  const scriptErrorFor = (node: MopsNode | null | undefined) =>
    node ? (node.id === editedNode?.id ? syntaxError : "") || scriptErrors[node.id] : undefined;

  /** The quickstart. Offered only while the canvas holds nothing but its two ends, which
      is what makes it a click rather than a question: there is no patch to lose, so
      nothing has to ask whether you meant it. Gone the moment there is one. */
  const quickSlot = useMemo(
    () => (catalog ? quickScriptSlot(nodes, catalog) : null),
    [catalog, nodes],
  );

  const quickScript = useCallback(() => {
    if (!quickSlot) return;

    const patch = quickScriptPatch(quickSlot);

    // The script arrives selected, for the same reason adding a node does: the node list
    // is where the selection lives, so writing it anywhere else would not survive.
    setNodes(patch.nodes.map((node) => ({ ...node, selected: node.id === patch.scriptId })));
    setEdges(patch.edges);
    setSelectedMacro(null);
    setEditingType(null);

    // Being selected is being on screen, code and controls and all -- unless the script
    // dock is shut, and then this was still asking to write one.
    if (!ui.patch.code) setFocusId(patch.scriptId);
  }, [quickSlot, setEdges, setNodes, ui.patch.code]);

  /** What the DAW's lane reads for each macro, which is what the strip shows while a
      knob is being turned. One target speaks that target's language; several have
      nothing in common to speak, so they read as a percentage. */
  const readouts = useMemo(
    () =>
      macros.map((macro) => {
        const percent = `${Math.round(macro.value * 100)} %`;

        if (macro.targets.length !== 1) return percent;

        const target = macro.targets[0];
        const parameter = nodes
          .find((node) => node.id === target.node)
          ?.data.descriptor.parameters.find((entry) => entry.id === target.param);

        return parameter
          ? hostReadout(parameter, macroTargetValue(parameter, target, macro.value))
          : percent;
      }),
    [macros, nodes],
  );

  //============================================================================
  /** Everything wrong, in one list. The monitor's Problems tab reads it, the status bar
      counts it and the canvas marks the nodes in it -- three readings of one answer,
      so they cannot disagree. */
  const problems = useMemo<Problem[]>(() => {
    const list: Problem[] = [];
    const seen = new Set<string>();
    const nameOf = (nodeId: string) =>
      nodes.find((node) => node.id === nodeId)?.data.descriptor.name ?? nodeId;

    const add = (nodeId: string, message: string) => {
      if (!message || seen.has(`${nodeId}|${message}`)) return;

      seen.add(`${nodeId}|${message}`);
      list.push({ nodeId, where: nodeId ? nameOf(nodeId) : "Patch", message });
    };

    // What is being typed first: it is the newest news, and the engine's report is
    // about the version before it.
    if (editedNode && syntaxError) add(editedNode.id, syntaxError);
    for (const error of errors) add(error.nodeId, error.message);
    for (const [nodeId, message] of Object.entries(scriptErrors)) add(nodeId, message);

    return list;
  }, [nodes, editedNode, syntaxError, errors, scriptErrors]);

  /** Which macros reach which node. Keyed on the mappings rather than on the macros, which
      move five times a second while a lane plays -- and every node on the canvas reads
      this. */
  const mappings = macros.map((macro) => macro.targets.map((target) => target.node).join(",")).join("|");

  const facts = useMemo<CanvasFacts>(() => {
    const macrosOf: Record<string, number[]> = {};

    mappings.split("|").forEach((targets, index) => {
      for (const nodeId of targets ? targets.split(",") : []) {
        const list = (macrosOf[nodeId] ??= []);
        if (!list.includes(index)) list.push(index);
      }
    });

    return { macrosOf, troubled: new Set(problems.map((problem) => problem.nodeId).filter(Boolean)) };
  }, [mappings, problems]);

  /** What the engine is doing, in the words of somebody about to press play. It runs the
      last patch it accepted, so the question is whether that is the one on screen. */
  const engineInSync =
    engineGraph !== null && engineGraph.nodes === nodes.length && engineGraph.connections === edges.length;

  const engine: EngineState = !backend.isConnectedToPlugin
    ? { text: "preview · no engine", tone: "off", title: "This page is not running inside the plugin" }
    : engineGraph === null
      ? { text: "starting", tone: "off" }
      : scriptsPending
        ? { text: "changes not applied", tone: "pending", title: `${keyLabel(keys.apply)} plays them` }
        : !engineInSync
          ? {
              text: "running the previous patch",
              tone: "pending",
              title: `The engine has ${plural(engineGraph.nodes, "node")} and ${plural(engineGraph.connections, "cable")}`,
            }
          : { text: `${plural(engineGraph.nodes, "node")} · running`, tone: "on" };

  //============================================================================
  /** The docks of whichever view is showing. */
  const toggleDock = useCallback((dock: "library" | "code" | "right" | "monitor") => {
    setUi((current) => {
      const at = viewRef.current;
      return { ...current, [at]: { ...current[at], [dock]: !current[at][dock] } };
    });

    if (dock === "monitor") setUnread(0);
  }, []);

  /** One of the right dock's two panels: shown if it was not, and the dock put away if it
      already was -- the same key opens and shuts, as every other dock's does. */
  const showPanel = useCallback((panel: RightPanel) => {
    setUi((current) => {
      const at = viewRef.current;
      const layout = current[at];
      const shown = layout.right && layout.rightPanel === panel;

      return { ...current, [at]: { ...layout, right: !shown, rightPanel: panel } };
    });
  }, []);

  const showProblems = useCallback(() => {
    setLayout(viewRef.current, { monitor: true, monitorTab: "problems" });
    setUnread(0);
  }, [setLayout]);

  /** What "hide all docks" put away, per view, so the same key brings exactly that back. */
  const rememberedDocks = useRef<Record<View, ViewLayout | null>>({ patch: null, script: null });

  const toggleEverything = useCallback(() => {
    setUi((current) => {
      const at = viewRef.current;
      const next = toggleAllDocks(current[at], at, rememberedDocks.current[at]);

      rememberedDocks.current[at] = next.remembered;
      return { ...current, [at]: next.layout };
    });
  }, []);

  const textSize = useCallback(
    (direction: -1 | 0 | 1) =>
      setUi((current) => ({
        ...current,
        editorFontSize: direction === 0 ? defaultUiState.editorFontSize : stepFontSize(current.editorFontSize, direction),
      })),
    [],
  );

  //============================================================================
  /** The one floating thing: everything mops can do by name, or the node types at the
      place a node is wanted. Same list, same keys, two ways in. */
  const [finder, setFinder] = useState<{ kind: "commands" } | { kind: "add"; at: { x: number; y: number } } | null>(
    null,
  );

  /** Where the pointer last was over the canvas, which is where Space puts a node. */
  const pointer = useRef<{ x: number; y: number } | null>(null);

  const openAddFinder = useCallback((at: { x: number; y: number }) => setFinder({ kind: "add", at }), []);
  const { fitView, zoomTo } = useReactFlow();

  /** Every key that means something everywhere. Each one also has a command and, where
      it opens something, a switch in the status bar -- a shortcut is the fast way to a
      thing, never the only one. */
  useEffect(() => {
    const press = (event: KeyboardEvent) => {
      if (event.defaultPrevented || finder || naming || aiSettingsOpen) return;

      const toggles: [string, () => void][] = [
        [keys.commands, () => setFinder({ kind: "commands" })],
        [keys.library, () => toggleDock("library")],
        // With the middle to itself, the script goes back to where this key keeps it.
        [keys.script, () => (editorOpen ? closeToPatch.current() : toggleDock("code"))],
        [keys.rightDock, () => toggleDock("right")],
        [keys.monitor, () => toggleDock("monitor")],
        [keys.inspector, () => showPanel("inspector")],
        [keys.allDocks, toggleEverything],
        [keys.panic, () => void backend.panic()],
        ...(aiAvailable ? [[keys.assistant, () => showPanel("assistant")] as [string, () => void]] : []),
        // The code editor takes this key first when it has focus, and says so.
        ...(scriptsPending ? [[keys.apply, applyScripts] as [string, () => void]] : []),
      ];

      for (const [spec, run] of toggles) {
        if (matches(event, spec)) {
          event.preventDefault();
          run();
          return;
        }
      }

      if (editorOpen || typingIn(event.target) || event.metaKey || event.ctrlKey || event.altKey) return;
      // A button somebody tabbed to takes Space itself. One that was merely clicked keeps
      // focus too, and must not swallow the key for the canvas under the pointer.
      if (event.target instanceof HTMLButtonElement && event.target.matches(":focus-visible")) return;

      if (event.key === " " && pointer.current) {
        event.preventDefault();
        openAddFinder(pointer.current);
      } else if (event.key === "Enter" && selectedNode) {
        event.preventDefault();
        openNode(selectedNode.id);
      }
    };

    window.addEventListener("keydown", press);
    return () => window.removeEventListener("keydown", press);
  }, [
    finder, naming, aiSettingsOpen, aiAvailable, scriptsPending, editorOpen, selectedNode, applyScripts,
    toggleDock, showPanel, toggleEverything, openAddFinder, openNode,
  ]);

  //============================================================================
  if (!catalog) {
    return <div className="loading">Loading…</div>;
  }

  // No editable location -- browser preview, mainly -- means there is nowhere to keep a
  // script, and every way in is left out rather than shown and refused.
  const hasLibrary = userLocation !== undefined;

  const renameMacro = (index: number, name: string) =>
    void commitMacros(macros.map((macro, at) => (at === index ? { ...macro, name } : macro)));

  /** Where you are, said once, at the top. */
  const crumbs: Crumb[] = editorOpen
    ? [
        { label: "Patch", onClick: leaveEditor },
        { label: libraryType ? `${libraryScript?.name ?? libraryType}.lua` : (editorNode?.data.descriptor.name ?? "Script") },
      ]
    : [{ label: "Patch" }];

  /** Everything, by name. Built when the palette opens rather than kept: it is a list of
      what can be done right now, and right now is when it is asked for. */
  const commands = (): Command[] => {
    const list: Command[] = [];
    const add = (group: string, id: string, label: string, run: () => void, detail?: string, keywords?: string) =>
      list.push({ id, label, group, run, detail, keywords });

    if (scriptsPending) add("Patch", "apply", "Apply changes", applyScripts, keyLabel(keys.apply), "play run");
    if (quickSlot) add("Patch", "quick", "Start with a script", quickScript, undefined, "quick new");
    if (selectedNode && !editorOpen) {
      add("Patch", "edit", `Open the script of ${selectedNode.data.descriptor.name}`, () => openNode(selectedNode.id), keyLabel("Enter"), "script edit read code");
    }
    if (editorOpen) add("Patch", "back", "Back to the patch", leaveEditor, keyLabel(keys.back), "close leave");
    if (selectedNode && selectedNode.data.descriptor.role === "normal") {
      add("Patch", "remove", `Remove ${selectedNode.data.descriptor.name}`, () => deleteNode(selectedNode.id), undefined, "delete");
    }
    add("Patch", "panic", "All notes off", () => void backend.panic(), keyLabel(keys.panic), "panic stuck");
    if (hasLibrary) add("Patch", "new", "New script…", () => setNaming({ nodeId: null, source: blankScript }), undefined, "library");

    const shown = (on: boolean) => (on ? "Hide" : "Show");
    if (view === "patch") add("View", "library", `${shown(layout.library)} the library`, () => toggleDock("library"), keyLabel(keys.library), "dock palette nodes");
    if (view === "patch") add("View", "script", `${shown(layout.code)} the script`, () => toggleDock("code"), keyLabel(keys.script), "dock code lua");
    add("View", "inspector", rightPanel === "inspector" && layout.right ? "Hide the inspector" : "Show the inspector", () => showPanel("inspector"), keyLabel(keys.inspector), "dock controls");
    if (aiAvailable) add("View", "assistant", rightPanel === "assistant" && layout.right ? "Hide the assistant" : "Show the assistant", () => showPanel("assistant"), keyLabel(keys.assistant), "dock ai chat");
    add("View", "monitor", `${shown(layout.monitor)} the monitor`, () => toggleDock("monitor"), keyLabel(keys.monitor), "dock midi log");
    add("View", "problems", "Show problems", showProblems, undefined, "errors");
    add("View", "docks", anyDockOpen(layout, view) ? "Hide all docks" : "Show the docks again", toggleEverything, keyLabel(keys.allDocks), "zen focus");
    add("View", "macros", `${shown(ui.macroStrip)} the macro strip`, () => setUi((current) => ({ ...current, macroStrip: !current.macroStrip })), undefined, "macros host");
    if (view === "patch") {
      add("View", "minimap", `${shown(ui.minimap)} the minimap`, () => setUi((current) => ({ ...current, minimap: !current.minimap })), undefined, "overview map");
      add("View", "fit", "Fit the patch in the window", () => void fitView({ padding: 0.2 }), undefined, "zoom");
      add("View", "zoom", "Zoom to 100 %", () => void zoomTo(1), undefined, "actual size");
    }
    add("View", "bigger", "Bigger code", () => textSize(1), keyLabel("Mod-="), "font text size");
    add("View", "smaller", "Smaller code", () => textSize(-1), keyLabel("Mod--"), "font text size");
    add("View", "default", "Default code size", () => textSize(0), keyLabel("Mod-0"), "font text size");
    add("View", "clearMidi", "Clear the MIDI list", clearMidi, undefined, "monitor");
    add("View", "clearLog", "Clear the log", clearLogs, undefined, "monitor");

    for (const entry of userScripts) {
      add("Your scripts", `open:${entry.type}`, `Open ${entry.name}.lua`, () => openScript(entry.type), entry.type, "edit library");
    }

    if (backend.isConnectedToPlugin) {
      add("Assistant", "ai", aiAvailable ? "Assistant settings…" : "Set up the assistant…", openAiSettings, undefined, "model ai key");
    }

    for (const descriptor of catalog.nodeTypes.filter((entry) => entry.role === "normal")) {
      add("Add", `add:${descriptor.type}`, `Add ${descriptor.name}`, () => addNode(descriptor), descriptor.category, "node");
    }

    return list;
  };

  /** The node types, for a node wanted at one place on the canvas. */
  const addCommands = (at: { x: number; y: number }): Command[] =>
    catalog.nodeTypes
      .filter((entry) => entry.role === "normal")
      .map((descriptor) => ({
        id: descriptor.type,
        label: descriptor.name,
        detail: descriptor.category,
        group: descriptor.category,
        keywords: descriptor.type,
        run: () => addNode(descriptor, screenToFlowPosition(at)),
      }));

  const rightDock = (
    <aside className="rightDock">
      <header className="dockHead">
        {/* One panel at a time, each a tab. With no assistant there is one panel, and
            its name is a name rather than a tab. */}
        <button
          type="button"
          className={`dockHead__tab${rightPanel === "inspector" ? " dockHead__tab--on" : ""}`}
          title={`Inspector (${keyLabel(keys.inspector)})`}
          onClick={() => setLayout(view, { rightPanel: "inspector" })}
        >
          Inspector
        </button>
        {aiAvailable && (
          <button
            type="button"
            className={`dockHead__tab${rightPanel === "assistant" ? " dockHead__tab--on" : ""}`}
            title={`Assistant (${keyLabel(keys.assistant)})`}
            onClick={() => setLayout(view, { rightPanel: "assistant" })}
          >
            Assistant
          </button>
        )}
      </header>

      {rightPanel === "assistant" ? (
        // One panel, two conversations: beside a script it is about that script, beside
        // the canvas about what is selected there -- each remembered on its own, so going
        // in and out of a script does not lose either.
        editorOpen ? (
          <Assistant
            scope={codeScope}
            available={codeScopes}
            onScope={setCodeScope}
            onOpenSettings={openAiSettings}
            reviewing={review ? `${review.scope}|${review.proposal.id}` : undefined}
            onReview={reviewProposal}
            canReview={canReview}
          />
        ) : (
          <Assistant
            scope={aiScope}
            available={inspectorScopes}
            onScope={setAiScope}
            onOpenSettings={openAiSettings}
            onReview={reviewProposal}
            canReview={canReview}
          />
        )
      ) : selectedMacro !== null ? (
        <MacroInspector
          index={selectedMacro}
          macro={macros[selectedMacro]}
          nodes={nodes}
          onRename={(name) => renameMacro(selectedMacro, name)}
          onRange={(target, min, max) =>
            void commitMacros(
              macros.map((macro, at) =>
                at === selectedMacro
                  ? {
                      ...macro,
                      targets: macro.targets.map((entry, position) =>
                        position === target ? { ...entry, min, max } : entry,
                      ),
                    }
                  : macro,
              ),
            )
          }
          onUnmap={(target) =>
            void commitMacros(
              macros.map((macro, at) =>
                at === selectedMacro
                  ? { ...macro, targets: macro.targets.filter((_, position) => position !== target) }
                  : macro,
              ),
            )
          }
          onClear={() =>
            void commitMacros(
              macros.map((macro, at) => (at === selectedMacro ? { ...macro, targets: [] } : macro)),
            )
          }
          onSelectNode={selectNode}
        />
      ) : editorOpen ? (
        <Inspector
          node={editorNode}
          // Said rather than left blank: the controls a script declares are a node's,
          // and this script has no node here to have them.
          emptyHint="No node in this patch is this script, so there are no controls to turn. It is in the library; add one and this fills up."
          scriptError={scriptErrorFor(editorNode)}
          macros={macros}
          onNumberChange={handleNumberChange}
          onTextChange={handleTextChange}
          onMap={mapParameter}
          onSelectMacro={selectMacro}
        />
      ) : (
        <Inspector
          node={selectedNode}
          emptyHint={"Select a node to see its controls.\nSpace adds one where the pointer is."}
          scriptError={scriptErrorFor(selectedNode)}
          macros={macros}
          onNumberChange={handleNumberChange}
          onTextChange={handleTextChange}
          onMap={mapParameter}
          onSelectMacro={selectMacro}
          onDelete={deleteNode}
          onOpenScript={selectedId && !layout.code ? () => openNode(selectedId) : undefined}
        />
      )}
    </aside>
  );

  return (
    <EditorFontSize
      size={ui.editorFontSize}
      onChange={(editorFontSize) => setUi((current) => ({ ...current, editorFontSize }))}
    >
      <CanvasContext.Provider value={facts}>
        <div className="app" ref={app}>
          <TitleBar
            crumbs={crumbs}
            preview={!backend.isConnectedToPlugin}
            onCommands={() => setFinder({ kind: "commands" })}
            onPanic={() => void backend.panic()}
          />

          {/* What the DAW sees, across the top of everything and the same in every view,
              so a mapped macro is always where it was. */}
          {ui.macroStrip && (
            <MacroStrip
              macros={macros}
              readouts={readouts}
              selected={selectedMacro}
              onSelect={selectMacro}
              onValue={(index, value) => {
                setMacros((current) => current.map((macro, at) => (at === index ? { ...macro, value } : macro)));
                void backend.setMacro(index, value);
              }}
              onGesture={(index, active) => {
                draggingMacro.current = active ? index : null;
                void (active ? backend.beginMacroGesture(index) : backend.endMacroGesture(index));
              }}
              onRename={renameMacro}
            />
          )}

          <div
            className="workspace"
            style={{
              // Each dock is its width and the edge beside it; the middle takes whatever
              // is left. A dock that is not there has no track at all.
              gridTemplateColumns: [
                columns.library > 0 ? `${columns.library}px auto` : "",
                "minmax(0, 1fr)",
                columns.right > 0 ? `auto ${columns.right}px` : "",
              ]
                .filter(Boolean)
                .join(" "),
            }}
          >
            {columns.library > 0 && (
              <>
                <Palette
                  catalog={catalog}
                  preview={!backend.isConnectedToPlugin}
                  onAdd={(descriptor) => addNode(descriptor)}
                  onEditScript={hasLibrary ? openScript : undefined}
                  onNewScript={hasLibrary ? () => setNaming({ nodeId: null, source: blankScript }) : undefined}
                />
                <Splitter
                  label="Library width"
                  onDrag={(dx) => resize("library", dx)}
                  onReset={() => setUi((current) => ({ ...current, libraryWidth: defaultUiState.libraryWidth }))}
                />
              </>
            )}

            <main className="middle">
              {/* The middle: the patch with the selected node's script under it, or a
                  script over all of it. */}
              <div className="desk" ref={desk}>
                <div
                  className="stage"
                  onPointerMove={(event) => (pointer.current = { x: event.clientX, y: event.clientY })}
                  onPointerLeave={() => (pointer.current = null)}
                >
                  <ReactFlow
                    nodes={nodes}
                    edges={edges}
                    nodeTypes={nodeTypes}
                    onNodesChange={onNodesChange}
                    onEdgesChange={onEdgesChange}
                    onConnect={onConnect}
                    isValidConnection={isValidConnection}
                    onSelectionChange={canvasSelectionChanged}
                    // More room for the script: the thing you double-click is the thing you
                    // want to read, or write.
                    onNodeDoubleClick={(_, node) => {
                      selectNode(node.id);
                      openNode(node.id);
                    }}
                    // Double-clicking empty paper asks what to put there. Zooming is the
                    // wheel's, and the status bar's.
                    zoomOnDoubleClick={false}
                    // Space is "add a node here". React Flow wants it for panning while held,
                    // and claims the key by preventing its default -- dragging the paper pans
                    // anyway.
                    panActivationKeyCode={null}
                    onDoubleClick={(event) => {
                      if ((event.target as Element).classList.contains("react-flow__pane")) {
                        openAddFinder({ x: event.clientX, y: event.clientY });
                      }
                    }}
                    onBeforeDelete={async ({ nodes: toDelete }) =>
                      // The entry and exit points are part of the frame, not the patch.
                      toDelete.every((node) => (node as MopsNode).data.descriptor.role === "normal")
                    }
                    onDragOver={(event) => {
                      event.preventDefault();
                      event.dataTransfer.dropEffect = "move";
                    }}
                    onDrop={(event) => {
                      event.preventDefault();
                      const type = event.dataTransfer.getData("application/mops-node");
                      const descriptor = type ? descriptorFor(catalog, type) : undefined;

                      if (descriptor) {
                        addNode(descriptor, screenToFlowPosition({ x: event.clientX, y: event.clientY }));
                      }
                    }}
                    deleteKeyCode={["Backspace", "Delete"]}
                    fitView
                    fitViewOptions={{ padding: 0.2, maxZoom: 1 }}
                    proOptions={{ hideAttribution: true }}
                  >
                    {/* Graph paper: a patch is drawn on it, and the heavier line every
                        fifth square gives a distance something to be measured against. */}
                    <Background id="fine" variant={BackgroundVariant.Lines} gap={16} lineWidth={1} color="var(--paper-fine)" />
                    <Background id="coarse" variant={BackgroundVariant.Lines} gap={80} lineWidth={1} color="var(--paper-coarse)" />
                    {ui.minimap && (
                      <MiniMap pannable zoomable className="miniMap" nodeStrokeWidth={0} />
                    )}
                  </ReactFlow>

                  {/* Where the emptiness it answers is: the canvas holds nothing but its two
                      ends, so there is no patch to lose and nothing has to ask. */}
                  {quickSlot && !editorOpen && (
                    <div className="emptyHint">
                      <p>
                        <kbd>Space</kbd> adds a node · <kbd>{keyLabel(keys.commands)}</kbd> for everything else
                      </p>
                      <button type="button" className="textAction" onClick={quickScript}>
                        Start with a script
                      </button>
                    </div>
                  )}

                </div>

                {codeDocked && (
                  <Splitter
                    label="Script height"
                    orientation="horizontal"
                    onDrag={resizeCode}
                    onReset={() => setUi((current) => ({ ...current, codeHeight: defaultUiState.codeHeight }))}
                  />
                )}

                {/* One editor, whichever way in was taken, whichever kind of script it
                    turned out to be, and whichever of its two places it is in. */}
                {(editorOpen || codeDocked) && (
                  <ScriptView
                    place={editorOpen ? "middle" : "dock"}
                    height={ui.codeHeight}
                    node={codeNode}
                    script={libraryScript}
                    builtIn={builtInScript}
                    values={codeNode ? controlValues(codeNode, macros) : undefined}
                    onExpand={() => codeNode && openNode(codeNode.id)}
                    // Not the two ends: what comes in and goes out is the frame's.
                    onEditCopy={
                      hasLibrary && codeNode?.data.descriptor.role === "normal" && builtInScript?.source
                        ? () => setNaming({ nodeId: codeNode.id, source: builtInScript.source, copy: true })
                        : undefined
                    }
                    scriptError={scriptErrorFor(codeNode)}
                    autoApply={autoApply}
                    scriptsPending={scriptsPending}
                    appliedScript={appliedScript}
                    onTextChange={handleTextChange}
                    onAutoApplyChange={setAutoApply}
                    onApplyScripts={applyScripts}
                    // Only for a script the patch carries. One that is in the library is
                    // kept; asking to keep it again is the question this no longer has.
                    onSaveToLibrary={
                      hasLibrary && codeNode && !libraryType ? () => saveToLibrary(codeNode) : undefined
                    }
                    review={
                      review && editorText !== null ? (
                        <ProposalReview
                          // A new offer starts at its first change, with nothing tried yet.
                          key={`${review.scope}|${review.proposal.id}`}
                          proposal={review.proposal}
                          current={editorText}
                          error={review.error}
                          onAccept={() => void ai.accept(review.scope, review.proposal.id).then(review.setChat)}
                          onDiscard={() => void ai.discard(review.scope, review.proposal.id).then(review.setChat)}
                          onLater={() =>
                            setSetAside((current) => [...current, `${review.scope}|${review.proposal.id}`])
                          }
                        />
                      ) : undefined
                    }
                    covered={naming !== null || aiSettingsOpen || finder !== null}
                    onClose={leaveEditor}
                  />
                )}
              </div>

              {/* Under the middle only: it is about what the middle is doing. */}
              {layout.monitor && (
                <MonitorDock
                  tab={layout.monitorTab}
                  events={monitorEvents}
                  logs={logs}
                  problems={problems}
                  overflow={overflow}
                  onTab={(monitorTab) => setLayout(view, { monitorTab })}
                  onClearMidi={clearMidi}
                  onClearLogs={clearLogs}
                  onProblem={(problem) => {
                    if (!problem.nodeId) return;

                    selectNode(problem.nodeId);
                    if (isScriptNode(nodes.find((node) => node.id === problem.nodeId))) openNode(problem.nodeId);
                  }}
                />
              )}
            </main>

            {columns.right > 0 && (
              <>
                <Splitter
                  label="Right dock width"
                  onDrag={(dx) => resize("right", dx)}
                  onReset={() => setUi((current) => ({ ...current, rightWidth: defaultUiState.rightWidth }))}
                />
                {rightDock}
              </>
            )}
          </div>

          <StatusBarHere
            view={view}
            library={layout.library}
            code={layout.code}
            right={layout.right}
            rightPanel={rightPanel}
            monitor={layout.monitor}
            unread={unread}
            problems={problems.length}
            engine={engine}
            midiIn={activity.in}
            midiOut={activity.out}
            assistant={aiAvailable}
            onAssistantSetup={backend.isConnectedToPlugin && !aiAvailable ? openAiSettings : undefined}
            onLibrary={() => toggleDock("library")}
            onCode={() => toggleDock("code")}
            onMonitor={() => toggleDock("monitor")}
            onInspector={() => showPanel("inspector")}
            onAssistant={() => showPanel("assistant")}
            onProblems={showProblems}
          />

          {finder?.kind === "commands" && (
            <Finder commands={commands()} placeholder="What do you want to do?" onClose={() => setFinder(null)} />
          )}
          {finder?.kind === "add" && (
            <Finder
              commands={addCommands(finder.at)}
              placeholder="Add a node"
              at={finder.at}
              onClose={() => setFinder(null)}
            />
          )}

          {/* Over the editor, because it is what the editor asked for. */}
          {naming && userLocation && (
            <NameScript
              location={userLocation}
              entries={userScripts}
              suggestion={
                naming.nodeId === null
                  ? "script"
                  : suggestName(
                      nodes.find((node) => node.id === naming.nodeId)?.data.descriptor.name ?? "script",
                    )
              }
              source={naming.source}
              title={naming.nodeId === null ? "New script" : naming.copy ? "Edit a copy" : "Keep this script"}
              hint={
                naming.nodeId === null
                  ? "It appears in the library as soon as it is saved."
                  : "The node becomes this script: one text, in your library, that every patch using it gets."
              }
              onSaved={(change, changed) => void scriptNamed(change.type, naming, changed)}
              onCancel={() => setNaming(null)}
            />
          )}
  
          {/* Over everything, because it is the one thing reachable when nothing else
              about the assistant is. */}
          {aiSettingsOpen && (
            <AiSettings
              onClose={() => setAiSettingsOpen(false)}
              // Whether there is an assistant at all is a property of the plugin, and it
              // may have just changed -- so the catalogue is read again rather than
              // guessed at from what was typed.
              onConfigured={() => void backend.getCatalog().then(setCatalog)}
            />
          )}
        </div>
      </CanvasContext.Provider>
    </EditorFontSize>
  );
}

//==============================================================================
/** The status bar, with the canvas's zoom in it beside the patch. Its own component so
    that following the viewport redraws one bar rather than the whole editor on every
    frame of a pan. */
function StatusBarHere(props: Omit<Parameters<typeof StatusBar>[0], "zoom">) {
  const { zoom } = useViewport();
  const { fitView, zoomTo } = useReactFlow();

  return (
    <StatusBar
      {...props}
      zoom={
        props.view === "patch"
          ? {
              percent: Math.round(zoom * 100),
              onFit: () => void fitView({ padding: 0.2, maxZoom: 1 }),
              onReset: () => void zoomTo(1),
            }
          : undefined
      }
    />
  );
}
