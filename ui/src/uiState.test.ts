// What comes back out of the settings file. Every field is read by hand there, so one
// forgotten in `coerceUiState` is not a type error -- it is a dock that quietly forgets
// where it was left, and the only place that can notice is here.

import { describe, expect, it, vi } from "vitest";

const settings = vi.hoisted(() => ({ stored: undefined as unknown }));

// The real one reaches the plugin, and imports JUCE's bridge to do it.
vi.mock("./backend", () => ({ getUiState: async () => settings.stored }));

import {
  coerceUiState,
  defaultUiState,
  fitColumns,
  libraryWidthRange,
  loadUiState,
  minCanvasWidth,
  rightWidthRange,
  splitterWidth,
  toggleAllDocks,
  wantedColumns,
} from "./uiState";

describe("the stored layout", () => {
  it("keeps what it says", async () => {
    settings.stored = {
      ...defaultUiState,
      patch: { ...defaultUiState.patch, monitor: true, monitorTab: "problems" },
      script: { ...defaultUiState.script, rightPanel: "assistant" },
    };

    const state = await loadUiState();

    expect(state.patch.monitor).toBe(true);
    expect(state.patch.monitorTab).toBe("problems");
    expect(state.script.rightPanel).toBe("assistant");
  });

  it("defaults what it does not mention, and what it gets wrong", () => {
    const state = coerceUiState({ rightWidth: 400, patch: { monitorTab: "nonsense" } });

    expect(state.rightWidth).toBe(400);
    expect(state.patch.monitorTab).toBe(defaultUiState.patch.monitorTab);
    expect(state.script).toEqual(defaultUiState.script);
  });

  it("shows the script to a layout stored before there was one, and remembers it shut", () => {
    const { code: _, ...before } = defaultUiState.patch;

    expect(coerceUiState({ patch: { ...before, library: false } }).patch).toMatchObject({ library: false, code: true });
    expect(coerceUiState({ patch: { code: false }, codeHeight: 240 })).toMatchObject({
      codeHeight: 240,
      patch: { code: false },
    });
  });

  it("is the defaults when there is nothing to read", async () => {
    settings.stored = undefined;

    expect(await loadUiState()).toEqual(defaultUiState);
  });
});

//==============================================================================
// Before the docks: three columns, a palette that folded to a rail, and two columns on
// the right. An update must not cost anybody the window they had.
describe("a settings file from the three-column editor", () => {
  it("keeps the palette folded and the monitor open", () => {
    const state = coerceUiState({ paletteWidth: 240, paletteCollapsed: true, monitorOpen: true });

    expect(state.libraryWidth).toBe(240);
    expect(state.patch.library).toBe(false);
    expect(state.patch.monitor).toBe(true);
  });

  it("turns two right-hand columns into one dock", () => {
    const assistantOnly = coerceUiState({ inspectorOpen: false, assistantOpen: true });

    expect(assistantOnly.patch.right).toBe(true);
    expect(assistantOnly.patch.rightPanel).toBe("assistant");

    const both = coerceUiState({ inspectorOpen: true, assistantOpen: true, inspectorWidth: 340 });

    expect(both.patch.rightPanel).toBe("inspector");
    expect(both.rightWidth).toBe(340);

    expect(coerceUiState({ inspectorOpen: false, assistantOpen: false }).patch.right).toBe(false);
  });

  it("keeps whether the log was open under a script", () => {
    expect(coerceUiState({ monitorOpen: false, focusOutputOpen: false }).script.monitor).toBe(false);
  });

  it("forgets zen mode, which is no longer a mode", () => {
    const state = coerceUiState({ zenMode: true, paletteWidth: 210 });

    expect(state).not.toHaveProperty("zenMode");
    expect(state.patch.library).toBe(true);
  });
});

//==============================================================================
describe("closing every dock at once", () => {
  it("remembers what was open, and opens exactly that again", () => {
    const open = { ...defaultUiState.patch, library: false, monitor: true };
    const shut = toggleAllDocks(open, "patch", null);

    expect(shut.layout).toMatchObject({ library: false, code: false, right: false, monitor: false });

    const back = toggleAllDocks(shut.layout, "patch", shut.remembered);

    expect(back.layout).toEqual(open);
    expect(back.remembered).toBeNull();
  });

  it("opens the view's own defaults when nothing is remembered", () => {
    const shut = { ...defaultUiState.script, right: false, monitor: false };

    expect(toggleAllDocks(shut, "script", null).layout.monitor).toBe(true);
  });

  it("counts the script under the canvas", () => {
    const layout = { ...defaultUiState.patch, library: false, right: false, monitor: false };

    expect(layout.code).toBe(true);
    expect(toggleAllDocks(layout, "patch", null).layout.code).toBe(false);
  });

  it("does not count the library beside a script", () => {
    // It is not drawn there, so an open one is not a reason to shut anything.
    const layout = { ...defaultUiState.script, library: true, right: false, monitor: false };

    expect(toggleAllDocks(layout, "script", null).layout.right).toBe(true);
  });
});

//==============================================================================
describe("fitting the docks into the window", () => {
  const wide = { library: 200, right: 380 };
  const width = (columns: typeof wide) => columns.library + columns.right + 2 * splitterWidth;

  it("draws what was asked for when there is room", () => {
    expect(fitColumns(width(wide) + minCanvasWidth + 50, wide)).toEqual(wide);
  });

  it("narrows the right dock first, then the library", () => {
    const fitted = fitColumns(width(wide) + minCanvasWidth - 140, wide);

    // 120 is all the right dock has above its floor; the other 20 come out of the next.
    expect(fitted.right).toBe(rightWidthRange.min);
    expect(fitted.library).toBe(200 - 20);
  });

  it("never goes below a floor, and never closes anything", () => {
    const fitted = fitColumns(300, wide);

    expect(fitted.right).toBe(rightWidthRange.min);
    expect(fitted.library).toBe(libraryWidthRange.min);
  });

  it("asks for no library beside a script", () => {
    const state = { ...defaultUiState, script: { ...defaultUiState.script, library: true } };

    expect(wantedColumns(state, "script").library).toBe(0);
    expect(wantedColumns(state, "patch").library).toBe(defaultUiState.libraryWidth);
  });

  it("asks for nothing that is shut", () => {
    const state = { ...defaultUiState, patch: { ...defaultUiState.patch, right: false } };

    expect(wantedColumns(state, "patch").right).toBe(0);
  });
});
