/**
 * How the editor is arranged -- which docks are open, how wide, how big the code is.
 *
 * A property of the person, not of the patch: it deliberately does not live in the
 * document, or loading somebody else's preset would rearrange your window. It goes to a
 * settings file beside the plugin's other preferences, through the only two calls that
 * reach the plugin and cannot change what it plays.
 *
 * The window shows the whole idea at once: the library things come from, the patch they
 * are put into, the script the selected node is, and the controls that script declares.
 * The script can also take the middle for itself, for writing. Which docks are open is
 * remembered for each of the two on its own, because they are different jobs: beside the
 * canvas the monitor is diagnostics and starts shut, under a script with the middle to
 * itself the log is half of writing and starts open.
 */

import * as backend from "./backend";

export type RightPanel = "inspector" | "assistant";
export type MonitorTab = "midi" | "log" | "problems";
export type View = "patch" | "script";

/** What is open around one view. */
export interface ViewLayout {
  /** The library on the left. Only ever drawn beside the patch: nothing in it can be
      put anywhere while a script has the middle. */
  library: boolean;
  /** The selected node's script, under the canvas. Only ever read beside the patch: in
      the script view the code has the middle already. */
  code: boolean;
  right: boolean;
  /** The right dock shows one panel at a time, and this is which. */
  rightPanel: RightPanel;
  monitor: boolean;
  monitorTab: MonitorTab;
}

export interface UiState {
  libraryWidth: number;
  /** One width for the right dock, whichever panel it shows: switching between the
      inspector and the assistant must not move the middle of the window. */
  rightWidth: number;
  /** How tall the script under the canvas is. */
  codeHeight: number;
  patch: ViewLayout;
  script: ViewLayout;
  /** The sixteen macros along the top. Shown in both views, because it is the front of
      the instrument rather than a panel of either. */
  macroStrip: boolean;
  minimap: boolean;
  /** How big the code is, in pixels. Every Lua editor at once, because it answers how
      well somebody reads rather than which editor they are in. */
  editorFontSize: number;
}

/** Everything that explains what mops is starts open: where nodes come from, the patch,
    the script a node is and the controls it declares. The monitor starts shut beside
    them -- it is diagnostic, and its empty state is not information -- and open on the
    log under a script. */
export const defaultUiState: UiState = {
  libraryWidth: 200,
  rightWidth: 300,
  codeHeight: 320,
  patch: { library: true, code: true, right: true, rightPanel: "inspector", monitor: false, monitorTab: "midi" },
  script: { library: false, code: false, right: true, rightPanel: "inspector", monitor: true, monitorTab: "log" },
  macroStrip: true,
  minimap: false,
  editorFontSize: 11.5,
};

export const libraryWidthRange = { min: 160, max: 360 };
/** Wide enough for a slider with its label, and for a conversation to be read in. */
export const rightWidthRange = { min: 260, max: 760 };
/** The floor is a few lines of code; what the canvas needs caps it from above when it is
    drawn. The stylesheet has the floors of both. */
export const codeHeightRange = { min: 120, max: 1600 };
/** Small enough to fit a long line, large enough to be read from across the room while
    playing. Below the floor Lua stops being legible. */
export const editorFontSizeRange = { min: 9, max: 24 };
/** What the middle keeps -- the canvas, or the code -- whatever the docks are dragged to. */
export const minCanvasWidth = 320;
/** The edge between a dock and the middle: a hairline, with a wider hit area laid over
    it rather than beside it. `.splitter` in the stylesheet says the same. */
export const splitterWidth = 1;

export const clamp = (value: number, min: number, max: number) =>
  Math.min(Math.max(value, min), max);

/** One rung up or down, landing on whole pixels: the default sits between two of them,
    and a ladder of 11.5, 12.5, 13.5 would keep it there forever. */
export const stepFontSize = (size: number, direction: 1 | -1) =>
  clamp(
    direction > 0 ? Math.floor(size + 1) : Math.ceil(size - 1),
    editorFontSizeRange.min,
    editorFontSizeRange.max,
  );

//==============================================================================
/** How wide each side dock is drawn, 0 for one that is not there. */
export interface Columns {
  library: number;
  right: number;
}

/** What the docks asked for is not always what the window has room for: the window is
    the host's to size. The stored widths are left alone -- make the window bigger and
    they come back -- and what is drawn is narrowed instead: the right dock first, then
    the library, each down to its floor and never below it. Nothing is closed to make
    room. A dock that disappears because the window got smaller is a panel moving on its
    own, which this editor does not do. */
export function fitColumns(total: number, wanted: Columns): Columns {
  const fitted = { ...wanted };
  const edges = (wanted.library > 0 ? 1 : 0) + (wanted.right > 0 ? 1 : 0);

  let over = wanted.library + wanted.right + edges * splitterWidth + minCanvasWidth - total;

  const give = (column: keyof Columns, floor: number) => {
    if (over <= 0 || fitted[column] <= floor) return;

    const cut = Math.min(over, fitted[column] - floor);
    fitted[column] -= cut;
    over -= cut;
  };

  if (wanted.right > 0) give("right", rightWidthRange.min);
  if (wanted.library > 0) give("library", libraryWidthRange.min);

  return fitted;
}

/** The side docks the stored layout asks for in one view. */
export function wantedColumns(state: UiState, view: View): Columns {
  const layout = state[view];

  return {
    library: view === "patch" && layout.library ? state.libraryWidth : 0,
    right: layout.right ? state.rightWidth : 0,
  };
}

/** Whether anything is open around a view. Every dock shut is the quiet state -- what
    zen mode used to be, reached by closing things rather than by a mode of its own. */
export const anyDockOpen = (layout: ViewLayout, view: View) =>
  (view === "patch" && (layout.library || layout.code)) || layout.right || layout.monitor;

/**
 * One command for all the docks, both ways. Shutting them remembers what was open, and
 * the same command opens exactly that again; with nothing remembered it opens the docks
 * the view starts with, so the key is never one that does nothing.
 */
export function toggleAllDocks(
  layout: ViewLayout,
  view: View,
  remembered: ViewLayout | null,
): { layout: ViewLayout; remembered: ViewLayout | null } {
  if (anyDockOpen(layout, view)) {
    return {
      layout: { ...layout, library: false, code: false, right: false, monitor: false },
      remembered: layout,
    };
  }

  const back = remembered ?? defaultUiState[view];

  return {
    layout: { ...layout, library: back.library, code: back.code, right: back.right, monitor: back.monitor },
    remembered: null,
  };
}

//==============================================================================
type Raw = Record<string, unknown>;

const number = (value: unknown, fallback: number, min: number, max: number) =>
  typeof value === "number" && Number.isFinite(value) ? clamp(value, min, max) : fallback;
const boolean = (value: unknown, fallback: boolean) => (typeof value === "boolean" ? value : fallback);
const oneOf = <T extends string>(value: unknown, options: readonly T[], fallback: T): T =>
  options.includes(value as T) ? (value as T) : fallback;

function viewLayout(raw: unknown, fallback: ViewLayout): ViewLayout {
  const entry = raw && typeof raw === "object" ? (raw as Raw) : {};

  return {
    library: boolean(entry.library, fallback.library),
    code: boolean(entry.code, fallback.code),
    right: boolean(entry.right, fallback.right),
    rightPanel: oneOf(entry.rightPanel, ["inspector", "assistant"] as const, fallback.rightPanel),
    monitor: boolean(entry.monitor, fallback.monitor),
    monitorTab: oneOf(entry.monitorTab, ["midi", "log", "problems"] as const, fallback.monitorTab),
  };
}

/**
 * A settings file written by the editor before it had docks: three columns, a palette
 * that folded to a rail, the inspector and the assistant as two columns of their own, and
 * the monitor folding under each view. Read into the new shape rather than dropped, so an
 * update costs nobody the window they had arranged.
 */
function fromColumns(raw: Raw): Partial<UiState> {
  if (!("paletteWidth" in raw || "inspectorOpen" in raw || "monitorOpen" in raw || "paletteCollapsed" in raw)) {
    return {};
  }

  const inspector = boolean(raw.inspectorOpen, true);
  const assistant = boolean(raw.assistantOpen, false);
  // Two columns become one dock. The inspector wins a tie: it is what a selection shows.
  const rightPanel: RightPanel = assistant && !inspector ? "assistant" : "inspector";
  const right = inspector || assistant;

  return {
    libraryWidth: number(raw.paletteWidth, defaultUiState.libraryWidth, libraryWidthRange.min, libraryWidthRange.max),
    rightWidth: number(raw.inspectorWidth, defaultUiState.rightWidth, rightWidthRange.min, rightWidthRange.max),
    patch: {
      ...defaultUiState.patch,
      library: !boolean(raw.paletteCollapsed, false),
      right,
      rightPanel,
      monitor: boolean(raw.monitorOpen, defaultUiState.patch.monitor),
    },
    script: {
      ...defaultUiState.script,
      right,
      rightPanel,
      monitor: boolean(raw.focusOutputOpen, defaultUiState.script.monitor),
    },
  };
}

/** Anything unreadable is the defaults. A settings file that has gone bad may cost you
    your dock widths; it may not stop the editor loading. */
export function coerceUiState(stored: unknown): UiState {
  if (!stored || typeof stored !== "object") return defaultUiState;

  const raw = stored as Raw;
  const base = { ...defaultUiState, ...fromColumns(raw) };

  return {
    libraryWidth: number(raw.libraryWidth, base.libraryWidth, libraryWidthRange.min, libraryWidthRange.max),
    rightWidth: number(raw.rightWidth, base.rightWidth, rightWidthRange.min, rightWidthRange.max),
    codeHeight: number(raw.codeHeight, base.codeHeight, codeHeightRange.min, codeHeightRange.max),
    patch: viewLayout(raw.patch, base.patch),
    script: viewLayout(raw.script, base.script),
    macroStrip: boolean(raw.macroStrip, base.macroStrip),
    minimap: boolean(raw.minimap, base.minimap),
    editorFontSize: number(
      raw.editorFontSize,
      base.editorFontSize,
      editorFontSizeRange.min,
      editorFontSizeRange.max,
    ),
  };
}

export async function loadUiState(): Promise<UiState> {
  return coerceUiState(await backend.getUiState());
}

/** Written at most this often while a splitter is being dragged. */
const writeDelayMs = 1000;

let pending: UiState | null = null;
let timer: number | undefined;

export function storeUiState(state: UiState) {
  pending = state;

  if (timer !== undefined) return;

  timer = window.setTimeout(() => {
    timer = undefined;

    if (pending) void backend.setUiState(pending);
    pending = null;
  }, writeDelayMs);
}

/** For unmount, where waiting out the delay would lose the last drag. */
export function flushUiState() {
  if (timer !== undefined) window.clearTimeout(timer);

  timer = undefined;

  if (pending) void backend.setUiState(pending);
  pending = null;
}
