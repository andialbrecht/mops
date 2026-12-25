// The editor's model of a patch: what a document becomes on the canvas, what the canvas
// gives back, and which of those changes the engine has to be told about.
//
// This is the layer nothing else can see. The C++ tests end at the JSON -- `JsonTests`
// compiles UI-shaped documents -- and everything above it is here. The reload below is
// in this file because it went wrong in the plugin first: a Script node lost every
// parameter its script declared whenever the window came back to the front, and no test
// in the tree was in a position to notice.

import { describe, expect, it } from "vitest";

import {
  documentToFlow,
  flowToDocument,
  scriptKey,
  scriptSignature,
  scriptTexts,
  structureSignature,
  withDefaults,
} from "./graphModel";
import type { Catalog, NodeTypeDescriptor, PipelineDocument } from "./types";

/** The catalogue's entry for the patch's own Script node: one parameter, the code. What
    the script *declares* is not in here and cannot be -- the engine has to compile the
    script to find out, and it says so afterwards through `interfaces`. */
const scriptType: NodeTypeDescriptor = {
  type: "script",
  name: "Script",
  category: "Scripts",
  description: "",
  role: "normal",
  inputs: [{ name: "in" }],
  outputs: [{ name: "out" }],
  parameters: [{ id: "code", name: "Script", type: "code", defaultText: "-- empty" }],
};

/** ...and what the engine publishes once it has: the code, and everything the script
    asked for. This is the descriptor the node gets a moment after it was drawn. */
const declared: NodeTypeDescriptor = {
  ...scriptType,
  parameters: [
    ...scriptType.parameters,
    { id: "chords", name: "Chords", type: "textarea", defaultText: "C7 |" },
    { id: "low", name: "Low", type: "note", min: 0, max: 127, default: 60 },
    { id: "busy", name: "Busyness", type: "number", min: 0, max: 1, default: 0.35 },
  ],
};

const catalog: Catalog = { nodeTypes: [scriptType] };

const patch: PipelineDocument = {
  version: 1,
  nodes: [
    {
      id: "script-1",
      type: "script",
      position: { x: 0, y: 0 },
      params: { code: "-- walk", chords: "Dm7 | G7 | CM7 |", low: 28, busy: 0.8 },
    },
  ],
  connections: [],
};

describe("withDefaults", () => {
  it("fills in what a patch predates", () => {
    const filled = withDefaults(declared, { code: "-- walk" });

    expect(filled.chords).toBe("C7 |");
    expect(filled.low).toBe(60);
    expect(filled.busy).toBe(0.35);
  });

  it("keeps a value the descriptor has not heard of yet", () => {
    // The whole bug in one line: at this moment the descriptor is the catalogue's, and
    // filtering by it is what threw the patch away.
    expect(withDefaults(scriptType, patch.nodes[0].params).chords).toBe("Dm7 | G7 | CM7 |");
  });
});

describe("reloading a patch", () => {
  // Coming back to the window rescans the library and reloads the patch. A Script node
  // is drawn from the catalogue first and told what it really has second, and nothing
  // in between may lose what the person typed.
  const flow = documentToFlow(patch, catalog);
  const params = flow.nodes[0].data.params;

  it("keeps every control the script declared", () => {
    expect(params.chords).toBe("Dm7 | G7 | CM7 |");
    expect(params.low).toBe(28);
    expect(params.busy).toBe(0.8);
  });

  it("saves them again rather than the defaults", () => {
    // The save is debounced and fires before the engine has said anything, so what it
    // writes is what the patch will be next time it is opened. Compared against the
    // document that went in, not against what came out of it, or the two would agree
    // about having lost the same thing.
    expect(flowToDocument(flow.nodes, flow.edges).nodes[0].params).toEqual(patch.nodes[0].params);
  });

  it("does not reset them when the engine's descriptor arrives", () => {
    const after = withDefaults(declared, params);

    expect(after).toEqual(params);
  });
});

describe("signatures", () => {
  const flow = documentToFlow(patch, catalog);
  const settled = flow.nodes.map((node) => ({
    ...node,
    data: { descriptor: declared, params: withDefaults(declared, node.data.params) },
  }));

  it("do not move when the descriptor catches up", () => {
    // A signature that moved here would rebuild the graph on every window focus, and a
    // rebuild releases every note that is sounding.
    expect(structureSignature(settled, flow.edges)).toBe(structureSignature(flow.nodes, flow.edges));
  });

  it("put the chart in the structure and the script body outside it", () => {
    // Text rebuilds the graph as soon as it changes; a half-typed script does not, which
    // is the whole reason there are two of these.
    expect(structureSignature(flow.nodes, flow.edges)).toContain("Dm7");
    expect(structureSignature(flow.nodes, flow.edges)).not.toContain("-- walk");
    expect(scriptSignature(flow.nodes)).toContain("-- walk");
  });

  it("ignore where the nodes are", () => {
    const moved = flow.nodes.map((node) => ({ ...node, position: { x: 900, y: 900 } }));

    expect(structureSignature(moved, flow.edges)).toBe(structureSignature(flow.nodes, flow.edges));
  });

  it("ignores selection when serialising the persisted document", () => {
    // Clicking a node mutates `node.selected` on the canvas list; the serialised document
    // must stay identical so selection never schedules a redundant saveDocument call.
    const selected = flow.nodes.map((node) => ({ ...node, selected: true }));

    expect(JSON.stringify(flowToDocument(selected, flow.edges))).toBe(
      JSON.stringify(flowToDocument(flow.nodes, flow.edges)),
    );
  });
});

describe("the script the engine was handed", () => {
  // What the editor holds a half-written script up against, so that Apply and Reset can
  // say whether what is being read is what is being played -- and put it back.
  const flow = documentToFlow(patch, catalog);

  it("is kept by node and by parameter", () => {
    expect(scriptTexts(flow.nodes)).toEqual({ [scriptKey("script-1", "code")]: "-- walk" });
  });

  it("is the code and nothing else the node is carrying", () => {
    // The chart is a textarea, not a script: changing it rebuilds the graph on the spot,
    // so there is never a version of it waiting to be applied for Reset to go back to.
    const settled = flow.nodes.map((node) => ({
      ...node,
      data: { descriptor: declared, params: withDefaults(declared, node.data.params) },
    }));

    expect(Object.values(scriptTexts(settled))).toEqual(["-- walk"]);
  });
});
