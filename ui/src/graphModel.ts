import type { Edge, Node } from "@xyflow/react";
import type {
  Catalog,
  NodeTypeDescriptor,
  ParamValue,
  PipelineDocument,
} from "./types";
import { isTextual } from "./format";

export type MopsNodeData = {
  descriptor: NodeTypeDescriptor;
  params: Record<string, ParamValue>;
};

export type MopsNode = Node<MopsNodeData, "mops">;

//==============================================================================
export const inputHandleId = (index: number) => `in-${index}`;
export const outputHandleId = (index: number) => `out-${index}`;

/** Signal ports have their own handles because they have their own numbering: outlet 0
    and output 0 are different ports on the same node. The prefix is what the canvas
    reads back to know which kind of cable is being drawn. */
export const inletHandleId = (index: number) => `sin-${index}`;
export const outletHandleId = (index: number) => `sout-${index}`;

export function portIndexFromHandle(handle: string | null | undefined): number {
  if (!handle) return 0;
  const index = Number.parseInt(handle.split("-")[1] ?? "0", 10);
  return Number.isFinite(index) ? index : 0;
}

export function isSignalHandle(handle: string | null | undefined): boolean {
  return handle?.startsWith("sin-") === true || handle?.startsWith("sout-") === true;
}

//==============================================================================
/** Whether this node is one somebody writes a script in. Two kinds answer yes and the
    difference matters everywhere else: the patch's own **Script** node carries its code
    as a parameter, and a node whose *type* is a script of the user's carries none --
    the library has it. Both open the same editor, which is the point. */
export function isScriptNode(node: MopsNode | null | undefined): boolean {
  return (
    node?.data.descriptor.parameters.some((parameter) => parameter.type === "code") ||
    node?.data.descriptor.script?.editable === true
  );
}

/** The node type of the user's script this node is, when it is one. */
export function libraryTypeOf(node: MopsNode | null | undefined): string | null {
  return node?.data.descriptor.script?.editable ? node.data.descriptor.type : null;
}

//==============================================================================
export function descriptorFor(catalog: Catalog, type: string): NodeTypeDescriptor | undefined {
  return catalog.nodeTypes.find((entry) => entry.type === type);
}

/** Fills in whatever the document leaves out, so the inspector always has a value
    to show even for parameters added after the patch was saved.

    What it never does is *drop* a stored value, including one this descriptor knows
    nothing about. A Script node declares its parameters in its script, and the
    catalogue entry for `script` has only the code in it — the descriptor carrying the
    rest arrives a moment later, from the engine (`applyNodeInterfaces`). Filtering by
    the descriptor in that gap is how a patch lost every control a script declared,
    every time the window came back to the front and the library was read again: the
    values went, the defaults went into the document behind them, and the text somebody
    had typed was gone for good. A value with nobody to show it costs nothing; a value
    thrown away costs the patch. */
export function withDefaults(
  descriptor: NodeTypeDescriptor,
  params: Record<string, ParamValue>,
): Record<string, ParamValue> {
  const result: Record<string, ParamValue> = { ...params };

  for (const parameter of descriptor.parameters) {
    if (result[parameter.id] !== undefined) continue;

    result[parameter.id] = isTextual(parameter)
      ? (parameter.defaultText ?? "")
      : (parameter.default ?? 0);
  }

  return result;
}

//==============================================================================
export function documentToFlow(
  document: PipelineDocument,
  catalog: Catalog,
): { nodes: MopsNode[]; edges: Edge[]; unknownTypes: string[] } {
  const unknownTypes: string[] = [];
  const nodes: MopsNode[] = [];

  for (const entry of document.nodes ?? []) {
    const descriptor = descriptorFor(catalog, entry.type);

    if (!descriptor) {
      unknownTypes.push(entry.type);
      continue;
    }

    nodes.push({
      id: entry.id,
      type: "mops",
      position: entry.position ?? { x: 0, y: 0 },
      data: { descriptor, params: withDefaults(descriptor, entry.params ?? {}) },
    });
  }

  const edges: Edge[] = (document.connections ?? []).map((connection, index) => {
    const signal = connection.kind === "signal";

    return {
      id: `e${index}-${connection.from}:${connection.fromPort}-${connection.to}:${connection.toPort}`,
      source: connection.from,
      target: connection.to,
      sourceHandle: signal ? outletHandleId(connection.fromPort) : outputHandleId(connection.fromPort),
      targetHandle: signal ? inletHandleId(connection.toPort) : inputHandleId(connection.toPort),
      className: signal ? "edge--signal" : undefined,
    };
  });

  return { nodes, edges, unknownTypes };
}

export function flowToDocument(nodes: MopsNode[], edges: Edge[]): PipelineDocument {
  return {
    version: 1,
    nodes: nodes.map((node) => ({
      id: node.id,
      type: node.data.descriptor.type,
      position: { x: Math.round(node.position.x), y: Math.round(node.position.y) },
      params: node.data.params,
    })),
    connections: edges.map((edge) => ({
      from: edge.source,
      fromPort: portIndexFromHandle(edge.sourceHandle),
      to: edge.target,
      toPort: portIndexFromHandle(edge.targetHandle),
      ...(isSignalHandle(edge.sourceHandle) ? { kind: "signal" as const } : {}),
    })),
  };
}

//==============================================================================
/** The parameters of a node whose values are strings, which is exactly what the engine
    takes as text when a document reaches it (`documentToSpec`) — asked of the *values*
    rather than of the descriptor, because a Script node's descriptor arrives after its
    values do and a signature that changed when it landed rebuilt the graph for nothing
    every time the window came back to the front.

    `code` is the exception and has to be found by the descriptor: it is the one string
    that must not rebuild anything until it is applied. A Script node always carries it,
    so it is always there to be found. */
const isCodeParam = (node: MopsNode, id: string) =>
  node.data.descriptor.parameters.some((p) => p.id === id && p.type === "code");

function textualParts(node: MopsNode, wantCode: boolean): string[] {
  return Object.entries(node.data.params)
    .filter(([id, value]) => typeof value === "string" && isCodeParam(node, id) === wantCode)
    .map(([id, value]) => `${id}=${String(value)}`)
    .sort();
}

/** Everything the engine cares about except the scripts. Node positions are deliberately
    not in here: moving a node should never rebuild the graph. */
export function structureSignature(nodes: MopsNode[], edges: Edge[]): string {
  const nodeParts = nodes.map((node) =>
    [node.id, node.data.descriptor.type, ...textualParts(node, false)].join("|"),
  );

  const edgeParts = edges.map((edge) =>
    [edge.source, edge.sourceHandle, edge.target, edge.targetHandle].join("|"),
  );

  return JSON.stringify([nodeParts.sort(), edgeParts.sort()]);
}

/** Which script, of the several a patch can be carrying: a node and the parameter its
    code is in. */
export const scriptKey = (nodeId: string, paramId: string) => `${nodeId}|${paramId}`;

/** Every script in the patch, by that key. Kept rather than fingerprinted because the
    editor asks two questions a fingerprint cannot answer: whether the script in front of
    you is the one the engine is running, and -- when it is not -- what the engine's one
    said, so Reset has something to put back. */
export function scriptTexts(nodes: MopsNode[]): Record<string, string> {
  const texts: Record<string, string> = {};

  for (const node of nodes) {
    for (const [id, value] of Object.entries(node.data.params)) {
      if (typeof value === "string" && isCodeParam(node, id)) texts[scriptKey(node.id, id)] = value;
    }
  }

  return texts;
}

/** The script bodies on their own, because they are the one edit the engine is not told
    about as it happens -- a half-typed line is not a patch anybody meant to build. */
export function scriptSignature(nodes: MopsNode[]): string {
  const parts = nodes.map((node) => [node.id, ...textualParts(node, true)].join("|"));

  return JSON.stringify(parts.sort());
}

//==============================================================================
//==============================================================================
export type QuickScriptSlot = {
  source: MopsNode;
  sink: MopsNode;
  descriptor: NodeTypeDescriptor;
};

/** The patch that has not been started yet. The two
    ends cannot be deleted, so a patch of nothing but an entry and an exit is what an
    untouched one looks like -- and there is nothing in it to lose, which is what makes
    the quickstart a click rather than a question.

    The node for the middle is found by shape rather than by name: the node type carrying
    a code editor is the one whose script the patch owns, and the catalogue is where the UI learns there is one at all.

    Asked on every render, and separate from building the patch because building it mints
    a node id -- one per click, not one per keystroke somewhere else. */
export function quickScriptSlot(nodes: MopsNode[], catalog: Catalog): QuickScriptSlot | null {
  // No edges to read: with only the two ends on the canvas, the one cable there can be
  // is the one from the entry to the exit, and the script is about to stand in it.
  if (nodes.length !== 2) return null;

  const source = nodes.find((node) => node.data.descriptor.role === "source");
  const sink = nodes.find((node) => node.data.descriptor.role === "sink");
  const descriptor = catalog.nodeTypes.find(
    (entry) =>
      entry.role === "normal" && entry.parameters.some((parameter) => parameter.type === "code"),
  );

  return source && sink && descriptor ? { source, sink, descriptor } : null;
}

/** The patch that slot becomes: the script in the middle, and the two cables that are
    the one cable it replaced. */
export function quickScriptPatch(
  slot: QuickScriptSlot,
): { nodes: MopsNode[]; edges: Edge[]; scriptId: string } {
  const { source, sink, descriptor } = slot;

  const script: MopsNode = {
    id: makeNodeId(descriptor.type),
    type: "mops",
    // Between the ends it is about to sit between, rather than at the scatter a node
    // added by hand gets: this patch has a left and a right and nothing to collide with.
    position: {
      x: Math.round((source.position.x + sink.position.x) / 2),
      y: Math.round((source.position.y + sink.position.y) / 2),
    },
    data: { descriptor, params: withDefaults(descriptor, {}) },
  };

  return {
    nodes: [source, sink, script],
    edges: [
      {
        id: `e-quick-${script.id}-in`,
        source: source.id,
        target: script.id,
        sourceHandle: outputHandleId(0),
        targetHandle: inputHandleId(0),
      },
      {
        id: `e-quick-${script.id}-out`,
        source: script.id,
        target: sink.id,
        sourceHandle: outputHandleId(0),
        targetHandle: inputHandleId(0),
      },
    ],
    scriptId: script.id,
  };
}

//==============================================================================
let idCounter = 0;

export function makeNodeId(type: string): string {
  const base = type.replace(/[^a-zA-Z0-9]/g, "_");
  idCounter += 1;
  return `${base}_${Date.now().toString(36)}${idCounter}`;
}
