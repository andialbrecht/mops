// The command palette's one piece of logic: which entries a few typed letters mean, and
// in what order. Wrong here is a palette that answers "tra" with Velocity first.

import { describe, expect, it } from "vitest";

import { findCommands, matchScore, type Command } from "./commands";

const command = (label: string, group = "Nodes", keywords?: string): Command => ({
  id: label,
  label,
  group,
  keywords,
  run: () => {},
});

describe("matching what was typed", () => {
  it("prefers the start of the name, then the start of a word, then anywhere", () => {
    expect(matchScore("Transpose", "tra")).toBe(0);
    expect(matchScore("Velocity to CC", "cc")).toBe(1);
    expect(matchScore("Humanize", "man")).toBe(2);
  });

  it("finds letters in order with gaps, and nothing out of order", () => {
    expect(matchScore("Velocity to CC", "vcc")).toBe(3);
    expect(matchScore("Delay", "yad")).toBeNull();
  });
});

describe("finding commands", () => {
  const list = [
    command("Velocity", "Nodes"),
    command("Transpose", "Nodes"),
    command("Show the monitor", "Docks", "log midi"),
    command("Delay", "Nodes"),
  ];

  it("is everything, in order, for nothing typed", () => {
    expect(findCommands(list, "  ")).toEqual(list);
  });

  it("puts the best name first, and the letters-in-order ones after it", () => {
    // "the monitoR" has a t and then an r in it, which is a match -- a weak one.
    expect(findCommands(list, "tr").map((entry) => entry.label)).toEqual(["Transpose", "Show the monitor"]);
  });

  it("answers to words that are not in the label, after ones that are", () => {
    const found = findCommands([command("Logic", "Nodes"), ...list], "log").map((entry) => entry.label);

    expect(found).toEqual(["Logic", "Show the monitor"]);
  });
});
