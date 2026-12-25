// What the script editor shows when the assistant has offered a script: which offer, and
// how many changes there are in it to step through. The editor is the big surface and the
// chat the small one, so a mistake here is a diff shown for the wrong script, or no diff
// for the right one -- and nothing else on screen would say so.

import { describe, expect, it, vi } from "vitest";

// The real one reaches the plugin, and imports JUCE's bridge to do it.
vi.mock("./backend", () => ({}));

import { diffChanges, diffLines, emptyChat, openScriptProposal, type AiProposal } from "./ai";

const proposal = (id: string, target: string, extra: Partial<AiProposal> = {}): AiProposal => ({
  id,
  kind: "script",
  target,
  summary: "",
  source: "new",
  previousSource: "old",
  accepted: false,
  discarded: false,
  undone: false,
  canUndo: false,
  ...extra,
});

const chatWith = (...proposals: AiProposal[]) => ({ ...emptyChat("node:script-1"), proposals });

describe("the proposal the editor shows", () => {
  it("is the newest one still open for that script", () => {
    const chat = chatWith(proposal("p1", "script-1"), proposal("p2", "script-1"));

    expect(openScriptProposal(chat, "script-1")?.id).toBe("p2");
  });

  it("is never one for another script, or a patch", () => {
    const chat = chatWith(
      proposal("p1", "script-2"),
      proposal("p2", "script-1", { kind: "patch" }),
    );

    expect(openScriptProposal(chat, "script-1")).toBeNull();
  });

  it("is never one that has been decided", () => {
    const chat = chatWith(
      proposal("p1", "script-1"),
      proposal("p2", "script-1", { accepted: true }),
      proposal("p3", "script-1", { discarded: true }),
    );

    // The newest open one is the oldest here, and still the one to show.
    expect(openScriptProposal(chat, "script-1")?.id).toBe("p1");
  });

  it("leaves out what was put aside, without forgetting the one before it", () => {
    const chat = chatWith(proposal("p1", "script-1"), proposal("p2", "script-1"));

    expect(openScriptProposal(chat, "script-1", (entry) => entry.id === "p2")?.id).toBe("p1");
  });
});

describe("the changes in a diff", () => {
  it("counts runs, not lines", () => {
    const lines = diffLines("a\nb\nc\nd\ne", "a\nB\nc\nd\nE\nF");

    // b -> B is one change; e -> E, F is one more, however many lines it has.
    expect(diffChanges(lines)).toHaveLength(2);
    expect(lines[diffChanges(lines)[0]].text).toBe("b");
  });

  it("counts a script written from nothing as one change", () => {
    expect(diffChanges(diffLines("", "one\ntwo"))).toHaveLength(1);
  });

  it("finds nothing when nothing changed", () => {
    expect(diffChanges(diffLines("same", "same"))).toHaveLength(0);
  });
});
