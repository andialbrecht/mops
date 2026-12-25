import { describe, expect, it } from "vitest";

import { controlValues, declaredControls } from "./controls";
import type { MopsNode } from "./graphModel";
import type { MacroDefinition } from "./types";

describe("the lines that declare controls", () => {
  it("are found where they are written", () => {
    const source = [
      "-- params.not = this",
      'params.amount = Knob("Amount")',
      "",
      '  params.mode  = Choice("Mode").options("a", "b")',
    ].join("\n");

    expect(declaredControls(source)).toEqual([
      { id: "amount", line: 2 },
      { id: "mode", line: 4 },
    ]);
  });

  it("are not the lines that read them", () => {
    expect(declaredControls("if params.amount == 1 then\nlocal x = params.amount\nparams.amount == 2")).toEqual([]);
  });
});

describe("where the controls stand", () => {
  const node = {
    id: "n",
    type: "mops",
    position: { x: 0, y: 0 },
    data: {
      descriptor: {
        parameters: [
          { id: "semis", name: "Semitones", type: "integer", min: -12, max: 12, default: 0, unit: "st" },
          { id: "fifth", name: "Add fifth", type: "toggle", default: 0 },
          { id: "code", name: "Script", type: "code" },
        ],
      },
      params: { semis: 7, code: "..." },
    },
  } as unknown as MopsNode;

  it("is said in the control's own words, defaults included, and never for text", () => {
    expect(controlValues(node, [])).toEqual({ semis: "+7st", fifth: "off" });
  });

  it("is the macro's value when one is driving", () => {
    const macros: MacroDefinition[] = [
      { name: "", value: 0, targets: [] },
      { name: "", value: 1, targets: [{ node: "n", param: "semis" }] },
    ];

    expect(controlValues(node, macros).semis).toBe("M2 · +12st");
  });
});
