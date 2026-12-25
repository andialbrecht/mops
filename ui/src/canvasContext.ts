import { createContext, useContext } from "react";

/**
 * What a node on the canvas needs to know that is not in the node: which macros reach
 * it, and whether something is wrong with it.
 *
 * A context rather than node data, because neither is part of the patch document -- a
 * mapping belongs to the macros, an error to the engine -- and writing either into the
 * node list would turn every status poll into a canvas that thinks it changed.
 */
export interface CanvasFacts {
  /** For each node id, the macros mapped onto any of its controls, as 0-based indexes. */
  macrosOf: Record<string, number[]>;
  /** The nodes something is wrong with. */
  troubled: Set<string>;
}

export const CanvasContext = createContext<CanvasFacts>({ macrosOf: {}, troubled: new Set() });

export const useCanvasFacts = () => useContext(CanvasContext);
