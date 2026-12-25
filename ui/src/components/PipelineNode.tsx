import { Handle, Position, type NodeProps } from "@xyflow/react";
import {
  inletHandleId,
  inputHandleId,
  outletHandleId,
  outputHandleId,
  type MopsNode,
} from "../graphModel";
import { useCanvasFacts } from "../canvasContext";
import { formatParamValue, isTextual } from "../format";
import type { PortDescriptor } from "../types";
import { CategoryMark } from "./CategoryMark";

/** One row of ports, left and right, with whichever of the two is there. Both kinds of
    port are laid out this way; what differs is the handle id and the mark drawn. */
function PortRow({
  input,
  output,
  inputHandle,
  outputHandle,
  signal,
}: {
  input?: PortDescriptor;
  output?: PortDescriptor;
  inputHandle: string;
  outputHandle: string;
  signal?: boolean;
}) {
  const handleClass = `node__handle${signal ? " node__handle--signal" : ""}`;

  return (
    <div className="node__portRow">
      <span className="node__port node__port--in">
        {input && (
          <>
            <Handle type="target" position={Position.Left} id={inputHandle} className={handleClass} />
            <span className="node__portName">{input.name}</span>
          </>
        )}
      </span>

      <span className="node__port node__port--out">
        {output && (
          <>
            <span className="node__portName">{output.name}</span>
            <Handle type="source" position={Position.Right} id={outputHandle} className={handleClass} />
          </>
        )}
      </span>
    </div>
  );
}

/**
 * One module on the sheet. Ports are laid out as rows, so a node with four inputs and
 * one output needs no special casing -- the row count follows the descriptor.
 *
 * Signal ports get their own block underneath, drawn differently: what travels there is
 * a decision rather than music, and a glance at the node should say which is which -- by
 * shape, a diamond and a dashed cable, since colour is spoken for.
 *
 * The line at the bottom is what somebody would otherwise open the inspector to read:
 * the first two values, and which macros reach in.
 */
export function PipelineNode({ id, data, selected }: NodeProps<MopsNode>) {
  const { descriptor, params } = data;
  const { macrosOf, troubled } = useCanvasFacts();
  const macros = macrosOf[id] ?? [];
  // The two ends of the patch are the frame rather than the picture, and look it.
  const end = descriptor.role !== "normal";
  const inlets = descriptor.inlets ?? [];
  const outlets = descriptor.outlets ?? [];

  const signalRows = Math.max(inlets.length, outlets.length);

  // A node with no MIDI ports keeps one empty row, so it still looks like a node --
  // unless it has signal ports, which are what it is instead.
  const midiRows = Math.max(descriptor.inputs.length, descriptor.outputs.length,
                            signalRows > 0 ? 0 : 1);

  const rows = (count: number) => Array.from({ length: count }, (_, index) => index);

  const summary = descriptor.parameters
    .filter((parameter) => !isTextual(parameter))
    .slice(0, 2)
    .map((parameter) => formatParamValue(parameter, params[parameter.id]))
    .filter(Boolean)
    .join(" · ");

  return (
    <div
      className={[
        "node",
        selected ? "node--selected" : "",
        end ? "node--end" : "",
        troubled.has(id) ? "node--trouble" : "",
      ].join(" ").trim()}
      title={descriptor.description}
    >
      <header className="node__header">
        <CategoryMark category={descriptor.category} />
        <span className="node__title">{descriptor.name}</span>
        {!end && <span className="node__category">{descriptor.category}</span>}
      </header>

      {midiRows > 0 && (
        <div className="node__ports">
          {rows(midiRows).map((row) => (
            <PortRow
              key={row}
              input={descriptor.inputs[row]}
              output={descriptor.outputs[row]}
              inputHandle={inputHandleId(row)}
              outputHandle={outputHandleId(row)}
            />
          ))}
        </div>
      )}

      {signalRows > 0 && (
        <div className="node__ports node__ports--signal">
          {rows(signalRows).map((row) => (
            <PortRow
              key={row}
              signal
              input={inlets[row]}
              output={outlets[row]}
              inputHandle={inletHandleId(row)}
              outputHandle={outletHandleId(row)}
            />
          ))}
        </div>
      )}

      {(summary || macros.length > 0) && (
        <footer className="node__summary">
          <span className="node__values">{summary}</span>
          {macros.map((index) => (
            <span className="node__macro" key={index}>
              M{index + 1}
            </span>
          ))}
        </footer>
      )}
    </div>
  );
}
