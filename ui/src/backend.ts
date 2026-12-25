/**
 * The bridge to the plugin.
 *
 * Inside the plugin these calls land in the native functions registered by the
 * editor. Opened in a plain browser (npm run dev, without the plugin) they fall back
 * to a small stub so the layout can be worked on without a DAW -- the stub is
 * deliberately thin, since the real thing is only a rebuild away.
 */

import * as Juce from "juce-framework-frontend";
import { macroCount } from "./types";
import type { AiChat, AiChatSummary, AiConfig } from "./ai";
import type {
  ApplyResult,
  Catalog,
  MacroDefinition,
  PipelineDocument,
  ScriptSource,
  Status,
} from "./types";

interface JuceBackend {
  addEventListener: (eventId: string, fn: (payload: unknown) => void) => [string, number];
  removeEventListener: (handle: [string, number]) => void;
}

interface JuceGlobal {
  backend: JuceBackend;
  initialisationData?: { __juce__functions?: string[] };
}

function juceGlobal(): JuceGlobal | undefined {
  return (window as unknown as { __JUCE__?: JuceGlobal }).__JUCE__;
}

// Importing the JUCE frontend module installs a placeholder __JUCE__ object when there
// is no plugin behind the page, so presence alone proves nothing -- ask whether our
// native functions actually made it across.
const hasNativeBackend =
  juceGlobal()?.initialisationData?.__juce__functions?.includes("getCatalog") ?? false;

function nativeCall(name: string, ...args: unknown[]): Promise<unknown> {
  const fn = Juce.getNativeFunction(name) as (...a: unknown[]) => Promise<unknown>;
  return fn(...args);
}

/** JUCE hands values back as parsed JSON, but be forgiving about strings. */
function coerce<T>(value: unknown): T {
  if (typeof value === "string") {
    try {
      return JSON.parse(value) as T;
    } catch {
      /* fall through and return it as-is */
    }
  }

  return value as T;
}

//==============================================================================
const stubCatalog: Catalog = {
  nodeTypes: [
    {
      type: "midi.in",
      name: "MIDI In",
      category: "I/O",
      description: "Stub entry point (browser preview only).",
      role: "source",
      inputs: [],
      outputs: [{ name: "out" }],
      parameters: [],
    },
    {
      type: "transpose",
      name: "Transpose",
      category: "Pitch",
      description: "Stub node (browser preview only).",
      role: "normal",
      inputs: [{ name: "in" }],
      outputs: [{ name: "out" }],
      parameters: [
        { id: "semitones", name: "Semitones", type: "integer", min: -48, max: 48, default: 0, unit: "st" },
      ],
    },
    {
      // Carried by the stub because it is the one node with an editor worth looking at
      // on its own -- the code editor cannot be worked on without something to open.
      type: "script",
      name: "Script",
      category: "Scripts",
      description: "Stub script node (browser preview only).",
      role: "normal",
      // No inlets or outlets: the real descriptor declares none either, because a script
      // has signal ports only if it says so. Giving the stub some drew the preview two
      // handles the plugin does not have.
      inputs: [{ name: "in" }],
      outputs: [{ name: "out" }],
      parameters: [
        {
          id: "code",
          name: "Script",
          type: "code",
          defaultText: [
            "-- Transposes what comes in, and adds a fifth on top for as long as you",
            "-- hold the key.",
            "",
            'params.semis = Knob("Transpose").range(-24, 24).step(1).unit("st")',
            'params.fifth = Toggle("Add fifth")',
            "",
            "function on.note(n)",
            "  n.pitch = n.pitch + params.semis",
            "",
            "  if params.fifth then",
            '    emit.note { pitch = n.pitch + fifth, vel = mp, dur = "gate" }',
            "  end",
            "end",
          ].join("\n"),
        },
        // What the script above declares. In the plugin these arrive from the engine,
        // which has read the script; the stub carries them by hand so the preview shows
        // a script node the way the plugin does -- an editor with its own controls
        // beside it, which is the layout those controls are laid out for.
        {
          id: "semis",
          name: "Transpose",
          type: "integer",
          min: -24,
          max: 24,
          step: 1,
          default: 0,
          unit: "st",
        },
        { id: "fifth", name: "Add fifth", type: "toggle", default: 0 },
      ],
    },
    {
      type: "midi.out",
      name: "MIDI Out",
      category: "I/O",
      description: "Stub exit point (browser preview only).",
      role: "sink",
      inputs: [{ name: "in" }],
      outputs: [],
      parameters: [],
    },
  ],
};

let stubMacros: MacroDefinition[] = Array.from({ length: macroCount }, () => ({
  name: "",
  value: 0,
  targets: [],
}));

let stubDocument: PipelineDocument = {
  version: 1,
  nodes: [
    { id: "in", type: "midi.in", position: { x: 80, y: 200 }, params: {} },
    { id: "out", type: "midi.out", position: { x: 620, y: 200 }, params: {} },
  ],
  connections: [{ from: "in", fromPort: 0, to: "out", toPort: 0 }],
};

//==============================================================================
export const isConnectedToPlugin = hasNativeBackend;

export async function getCatalog(): Promise<Catalog> {
  if (!hasNativeBackend) return stubCatalog;
  return coerce<Catalog>(await nativeCall("getCatalog"));
}

/** Reads the script locations again, so a script just written is a node type without
    reloading the plugin. The engine recompiles the patch and hands back the new
    catalogue. */
export async function rescanScripts(): Promise<Catalog> {
  if (!hasNativeBackend) return stubCatalog;
  return coerce<Catalog>(await nativeCall("rescanScripts"));
}

//==============================================================================
/**
 * The library: keeping a script in mops rather than in a folder somewhere.
 *
 * All three writes answer with the catalogue the change left behind -- a `library`
 * section saying what happened, and the recompile under `apply` -- so a script saved is
 * a node type in the palette without a second round trip. There is nothing to save into
 * in browser preview, and saying so is the whole of the stub.
 */
const noPlugin = (): Catalog => ({
  ...stubCatalog,
  library: { ok: false, error: "There is no plugin behind this page to save into.", type: "", name: "" },
});

export async function saveScript(
  location: string,
  name: string,
  source: string,
  overwrite = false,
): Promise<Catalog> {
  if (!hasNativeBackend) return noPlugin();
  return coerce<Catalog>(await nativeCall("saveScript", location, name, source, overwrite));
}

export async function renameScript(type: string, name: string): Promise<Catalog> {
  if (!hasNativeBackend) return noPlugin();
  return coerce<Catalog>(await nativeCall("renameScript", type, name));
}

export async function deleteScript(type: string): Promise<Catalog> {
  if (!hasNativeBackend) return noPlugin();
  return coerce<Catalog>(await nativeCall("deleteScript", type));
}

/** One script's source, to open it in the editor. */
export async function readScript(type: string): Promise<ScriptSource> {
  if (!hasNativeBackend) {
    return { type, name: "", source: "", editable: false, error: "no plugin behind this page" };
  }

  return coerce<ScriptSource>(await nativeCall("readScript", type));
}

//==============================================================================
export async function getDocument(): Promise<PipelineDocument> {
  if (!hasNativeBackend) return stubDocument;
  return coerce<PipelineDocument>(await nativeCall("getDocument"));
}

export async function applyDocument(document: PipelineDocument): Promise<ApplyResult> {
  if (!hasNativeBackend) {
    stubDocument = document;
    return { ok: true, errors: [] };
  }

  return coerce<ApplyResult>(await nativeCall("applyDocument", document));
}

/** Stores the patch without rebuilding the graph -- for layout changes. */
export async function saveDocument(document: PipelineDocument): Promise<void> {
  if (!hasNativeBackend) {
    stubDocument = document;
    return;
  }

  await nativeCall("saveDocument", document);
}

/** Parses a script without applying it, so the editor can report a syntax error while
    it is being typed. Empty when the script parses. */
export async function checkScript(source: string): Promise<string> {
  if (!hasNativeBackend) return "";

  const result = coerce<{ error?: string }>(await nativeCall("checkScript", source));
  return result?.error ?? "";
}

export async function setParam(nodeId: string, paramId: string, value: number): Promise<void> {
  if (!hasNativeBackend) return;
  await nativeCall("setParam", nodeId, paramId, value);
}

//==============================================================================
export async function getMacros(): Promise<MacroDefinition[]> {
  if (!hasNativeBackend) return stubMacros;
  return coerce<MacroDefinition[]>(await nativeCall("getMacros"));
}

/** Replaces names and mappings. The values are not in here: the host owns those, and
    the engine hands back whatever survived being resolved against the graph. */
export async function setMacros(macros: MacroDefinition[]): Promise<MacroDefinition[]> {
  if (!hasNativeBackend) {
    stubMacros = macros.map((macro) => ({ ...macro, targets: [...macro.targets] }));
    return stubMacros;
  }

  return coerce<MacroDefinition[]>(await nativeCall("setMacros", macros));
}

export async function setMacro(index: number, value: number): Promise<void> {
  if (!hasNativeBackend) {
    stubMacros[index] = { ...stubMacros[index], value };
    return;
  }

  await nativeCall("setMacro", index, value);
}

/** Brackets a drag so the host records the sweep rather than a straight line. */
export async function beginMacroGesture(index: number): Promise<void> {
  if (!hasNativeBackend) return;
  await nativeCall("beginMacroGesture", index);
}

export async function endMacroGesture(index: number): Promise<void> {
  if (!hasNativeBackend) return;
  await nativeCall("endMacroGesture", index);
}

export async function getStatus(): Promise<Status> {
  if (!hasNativeBackend) {
    return {
      scripts: [],
      logs: [],
      midi: [],
      overflow: false,
      macros: stubMacros.map((macro) => macro.value),
      graph: { nodes: stubDocument.nodes.length, connections: stubDocument.connections.length },
    };
  }

  return coerce<Status>(await nativeCall("getStatus"));
}

export async function panic(): Promise<void> {
  if (!hasNativeBackend) return;
  await nativeCall("panic");
}

//==============================================================================
/**
 * How the editor is arranged, stored beside the plugin's other settings rather than in
 * the patch. These two are the only calls here that cannot change what the plugin plays:
 * the C++ side stores the object and hands it back, and never looks inside it.
 *
 * In browser preview there is no plugin to ask, so they fall back to `localStorage`.
 */
const uiStateKey = "mops.uiState";

export async function getUiState(): Promise<unknown> {
  if (!hasNativeBackend) {
    try {
      const stored = window.localStorage.getItem(uiStateKey);
      return stored ? JSON.parse(stored) : null;
    } catch {
      return null;
    }
  }

  return coerce<unknown>(await nativeCall("getUiState"));
}

export async function setUiState(state: unknown): Promise<void> {
  if (!hasNativeBackend) {
    try {
      window.localStorage.setItem(uiStateKey, JSON.stringify(state));
    } catch {
      /* a preview with storage turned off simply does not remember */
    }

    return;
  }

  await nativeCall("setUiState", state);
}

//==============================================================================
/**
 * The assistant.
 *
 * Every one of these is absent from the UI unless `getCatalog` said the plugin has one
 * configured, so the stubs below are what the browser preview needs to not crash rather
 * than a second implementation -- there is no model behind a page with no plugin behind
 * it either.
 *
 * `setAiConfig` takes the key as its own argument and `getAiConfig` never answers with
 * one: the plugin will say whether there is a key and where it came from, and nothing
 * more than that.
 */
const noAssistant = () => ({
  id: "",
  scope: "patch",
  messages: [],
  proposals: [],
  running: false,
  partial: "",
  partialReasoning: "",
  activity: "",
  error: "There is no plugin behind this page to ask.",
  promptTokens: 0,
  completionTokens: 0,
  elapsedMs: 0,
  endpoint: "",
  model: "",
  local: false,
  busy: false,
});

export async function getAiConfig(): Promise<AiConfig> {
  if (!hasNativeBackend) {
    return {
      endpoint: "",
      model: "",
      temperature: 0.7,
      maxTokens: 4096,
      contextTokens: 32000,
      tools: true,
      streaming: true,
      patchScope: true,
      keyFile: "",
      keyEnv: "",
      keySource: "",
      hasKey: false,
      local: false,
      configured: false,
      keyPath: "",
      skillsPath: "",
      chatsPath: "",
    };
  }

  return coerce<AiConfig>(await nativeCall("getAiConfig"));
}

export async function setAiConfig(
  config: Partial<AiConfig>,
  key: string,
  keyProvided: boolean,
): Promise<AiConfig> {
  if (!hasNativeBackend) return getAiConfig();
  return coerce<AiConfig>(await nativeCall("setAiConfig", config, key, keyProvided));
}

export async function getAiChat(scope: string): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("getAiChat", scope));
}

export async function sendAiMessage(
  scope: string,
  text: string,
  selection: string,
): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("sendAiMessage", scope, text, selection));
}

export async function cancelAiTurn(): Promise<void> {
  if (!hasNativeBackend) return;
  await nativeCall("cancelAiTurn");
}

export async function clearAiChat(scope: string): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("clearAiChat", scope));
}

export async function acceptAiProposal(scope: string, id: string): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("acceptAiProposal", scope, id));
}

export async function discardAiProposal(scope: string, id: string): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("discardAiProposal", scope, id));
}

export async function undoAiProposal(scope: string, id: string): Promise<AiChat> {
  if (!hasNativeBackend) return { ...noAssistant(), scope } as AiChat;
  return coerce<AiChat>(await nativeCall("undoAiProposal", scope, id));
}

export async function listAiChats(): Promise<AiChatSummary[]> {
  if (!hasNativeBackend) return [];
  return coerce<AiChatSummary[]>(await nativeCall("listAiChats"));
}

export async function deleteAiChat(id: string): Promise<AiChatSummary[]> {
  if (!hasNativeBackend) return [];
  return coerce<AiChatSummary[]>(await nativeCall("deleteAiChat", id));
}

/** Tokens as they arrive, and the turn ending. The payload is the whole conversation,
    so the panel never has to ask a second time to draw what just changed. */
export function onAiChanged(handler: (chat: AiChat) => void): () => void {
  if (!hasNativeBackend) return () => {};

  const backend = juceGlobal()?.backend;

  if (!backend) return () => {};

  const handle = backend.addEventListener("aiChanged", (payload) =>
    handler(coerce<AiChat>(payload)),
  );

  return () => backend.removeEventListener(handle);
}

/** Fires when the host loads a preset behind our back. */
export function onDocumentChanged(handler: () => void): () => void {
  if (!hasNativeBackend) return () => {};

  const backend = juceGlobal()?.backend;

  if (!backend) return () => {};

  const handle = backend.addEventListener("documentChanged", handler);
  return () => backend.removeEventListener(handle);
}
