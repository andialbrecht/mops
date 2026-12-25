/** Mirrors what the C++ node registry publishes. Node types come from the script
    library, so adding one is adding a script -- nothing in the UI needs to know about
    it in advance. */

export type ParamType =
  | "number"
  | "integer"
  | "toggle"
  | "choice"
  | "note"
  | "channel"
  | "cc"
  | "text"
  | "textarea"
  | "code";

export interface ParamDescriptor {
  id: string;
  name: string;
  type: ParamType;
  min?: number;
  max?: number;
  step?: number;
  default?: number;
  defaultText?: string;
  choices?: string[];
  unit?: string;
  description?: string;
}

export interface PortDescriptor {
  name: string;
  description?: string;
}

export interface NodeTypeDescriptor {
  type: string;
  name: string;
  category: string;
  description: string;
  role: "normal" | "source" | "sink";
  inputs: PortDescriptor[];
  outputs: PortDescriptor[];
  /** The signal ports: what the node listens for, and what it announces. Optional
      because a plugin older than signals says nothing about them, and none is the
      right reading of that. */
  inlets?: PortDescriptor[];
  outlets?: PortDescriptor[];
  parameters: ParamDescriptor[];
  /** Present when a script defines this type: which location it came from, and
      whether that location is the user's to edit. */
  script?: { location: string; editable: boolean };
}

/** One script in a location. Two names, because they are two different things: `name`
    is the file, which is what renaming changes and what the library list shows, and
    `label` is what the script called itself, which is what the palette writes on the
    node. A script that does not compile declared nothing, so it has only the first. */
export interface ScriptEntry {
  type: string;
  name: string;
  label: string;
  error: string;
}

/** Where node types come from. The built-in location lives in the binary and has no
    directory; the user's is a folder they can drop scripts into. */
export interface ScriptLocation {
  id: string;
  name: string;
  directory: string;
  editable: boolean;
  scripts: ScriptEntry[];
}

export interface ScriptLibrary {
  locations: ScriptLocation[];
  /** Scripts that could not be read or did not compile, in words fit to show. */
  problems: string[];
}

/** What saving, renaming or deleting a script did. A refusal wrote nothing and says
    why; `clash` is the one refusal worth offering a way past, since replacing a script
    is a thing to mean rather than a thing to be stopped by. */
export interface LibraryChange {
  ok: boolean;
  error: string;
  type: string;
  name: string;
  clash?: boolean;
}

export interface Catalog {
  nodeTypes: NodeTypeDescriptor[];
  scripts?: ScriptLibrary;
  /** Only on the catalogue a rescan hands back: what recompiling the patch against the
      new node types had to say about it. */
  apply?: ApplyResult;
  /** Only on the one a library call hands back: what that call did. */
  library?: LibraryChange;
  /** Whether there is an assistant configured. Absent means no -- which is also what a
      plugin built before there was one says, and the right reading of it. */
  ai?: { available: boolean; patchScope: boolean };
}

/** One script as the editor opens it. */
export interface ScriptSource {
  type: string;
  name: string;
  source: string;
  editable: boolean;
  error: string;
}

/** What one node actually is, when that is not what its type declares. A script node
    builds both its controls and its ports from the script it was given, so neither the
    inspector nor the canvas can draw it from the catalogue alone.

    Every field but the id is optional: a node says only what it has of its own. */
export interface NodeInterface {
  nodeId: string;
  name?: string;
  category?: string;
  description?: string;
  parameters?: ParamDescriptor[];
  inputs?: PortDescriptor[];
  outputs?: PortDescriptor[];
  inlets?: PortDescriptor[];
  outlets?: PortDescriptor[];
}

export type ParamValue = number | boolean | string;

export interface DocumentNode {
  id: string;
  type: string;
  position: { x: number; y: number };
  params: Record<string, ParamValue>;
}

export interface DocumentConnection {
  from: string;
  fromPort: number;
  to: string;
  toPort: number;
  /** Absent means MIDI. A signal cable joins an outlet to an inlet, and the two port
      spaces are numbered separately. */
  kind?: "signal";
}

export interface PipelineDocument {
  version: number;
  nodes: DocumentNode[];
  connections: DocumentConnection[];
  /** Absent in every patch written before macros existed, which loads as empty ones. */
  macros?: MacroDefinition[];
}

/** One node parameter a macro drives. `min` and `max` are in that parameter's own
    units, and are absent until the engine has resolved the mapping against a graph --
    it is the only side that knows what the parameter's range is. `min` above `max`
    inverts; there is no separate flag. */
export interface MacroTarget {
  node: string;
  param: string;
  min?: number;
  max?: number;
}

export interface MacroDefinition {
  /** Empty means the editor and the host both call it "Macro n". */
  name: string;
  value: number;
  targets: MacroTarget[];
}

/** How many the plugin has, for good: the host caches its parameter list, so this
    cannot follow the patch around. Mirrors `numMacros` in the engine. */
export const macroCount = 16;

export interface GraphErrorEntry {
  nodeId: string;
  message: string;
}

export interface ApplyResult {
  ok: boolean;
  errors: GraphErrorEntry[];
  interfaces?: NodeInterface[];
  /** What survived being resolved against the graph that was just built. */
  macros?: MacroDefinition[];
}

export interface MonitorEvent {
  /** Monotonic UI row key, stamped when the event arrives from getStatus(). */
  id?: number;
  dir: "in" | "out";
  status: number;
  channel: number;
  data1: number;
  data2: number;
  offset: number;
}

export interface LogEntry {
  id: number;
  text: string;
}

export interface Status {
  scripts: { nodeId: string; error: string }[];
  logs: { nodeId: string; message: string }[];
  midi: MonitorEvent[];
  overflow: boolean;
  interfaces?: NodeInterface[];
  /** Where the macros stand, so a knob follows a lane the host is driving. */
  macros?: number[];
  /** The graph the engine is really running, which is not always the one on screen. */
  graph?: { nodes: number; connections: number };
}
