import { useState } from "react";

import { formatParamValue, hostReadout, macroTargetValue } from "../format";
import type { MopsNode } from "../graphModel";
import type { MacroDefinition, MacroTarget, ParamDescriptor } from "../types";

interface Props {
  index: number;
  macro: MacroDefinition;
  nodes: MopsNode[];
  onRename: (name: string) => void;
  onRange: (target: number, min: number, max: number) => void;
  onUnmap: (target: number) => void;
  onClear: () => void;
  onSelectNode: (nodeId: string) => void;
}

/** Where a macro is worked on. The right-hand panel already switches on what is
    selected; a macro is one more thing that can be. */
export function MacroInspector({
  index, macro, nodes, onRename, onRange, onUnmap, onClear, onSelectNode,
}: Props) {
  const resolved = macro.targets.map((target) => ({
    target,
    node: nodes.find((node) => node.id === target.node),
    parameter: parameterOf(nodes, target),
  }));

  return (
    <div className="inspector">
      <div className="inspector__body">
        <h2 className="inspector__name">{macro.name || `Macro ${index + 1}`}</h2>
        <p className="inspector__kind">Macro {index + 1} of 16 · what the DAW sees</p>

        <div className="control">
          <label className="control__label">Name</label>
          <DraftField
            value={macro.name}
            placeholder={`Macro ${index + 1}`}
            onCommit={(text) => {
              if (text !== macro.name) onRename(text);
            }}
          />
        </div>

        <div className="control">
          <div className="control__head">
            <label className="control__label">Value</label>
            <span className="control__value">{Math.round(macro.value * 100)} %</span>
          </div>
          <p className="hint hint--small">
            {/* The one thing people will look for: does the DAW show something useful. */}
            The DAW shows this as{" "}
            <strong>{laneReadout(macro, resolved[0]?.parameter)}</strong>.
          </p>
        </div>

        {macro.targets.length === 0 && (
          <p className="hint">
            Nothing mapped yet. Select a node, and choose M{index + 1} in the small field
            beside the control it should move.
          </p>
        )}

        {resolved.length > 0 && (
          <div className="group">
            <h3 className="group__title">Targets</h3>

            {resolved.map(({ target, node, parameter }, position) => (
              <div className="mapping" key={`${target.node}:${target.param}`}>
                <div className="mapping__head">
                  <button
                    type="button"
                    className="mapping__name"
                    title="Show this node"
                    onClick={() => onSelectNode(target.node)}
                  >
                    {node?.data.descriptor.name ?? target.node} ·{" "}
                    {parameter?.name ?? target.param}
                  </button>

                  <button
                    type="button"
                    className="textAction"
                    title="Remove this mapping"
                    onClick={() => onUnmap(position)}
                  >
                    ×
                  </button>
                </div>

                {parameter && (
                  <>
                    <div className="mapping__range">
                      <RangeField
                        value={target.min ?? parameter.min ?? 0}
                        parameter={parameter}
                        onChange={(value) => onRange(position, value, target.max ?? parameter.max ?? 1)}
                      />
                      <span className="mapping__arrow">→</span>
                      <RangeField
                        value={target.max ?? parameter.max ?? 1}
                        parameter={parameter}
                        onChange={(value) => onRange(position, target.min ?? parameter.min ?? 0, value)}
                      />
                    </div>

                    <p className="hint hint--small">
                      now{" "}
                      {formatParamValue(parameter, macroTargetValue(parameter, target, macro.value))}
                    </p>
                  </>
                )}
              </div>
            ))}
          </div>
        )}

        {macro.targets.length > 1 && (
          <p className="hint hint--small">
            Several targets have no single language between them, so the DAW shows this
            macro as a percentage. Map one thing only and it reads in that parameter's
            own units.
          </p>
        )}
      </div>

      {macro.targets.length > 0 && (
        <footer className="inspector__foot">
          <button type="button" className="textAction" onClick={onClear}>
            Clear all mappings
          </button>
        </footer>
      )}
    </div>
  );
}

//==============================================================================
/**
    A field that commits when you leave it, not as you type.

    Two reasons, and both bite. Every commit is a round trip to the engine that comes
    back and replaces this value, so committing per keystroke loses characters. And a
    half-typed number is not a number: `-` on its own reads as zero, which would make a
    negative bound impossible to enter.
*/
function DraftField({
  value, placeholder, numeric, onCommit,
}: {
  value: string;
  placeholder?: string;
  numeric?: { min: number; max: number; step: number | "any" };
  onCommit: (text: string) => void;
}) {
  const [draft, setDraft] = useState(value);
  const [editing, setEditing] = useState(false);

  const finish = (commit: boolean) => {
    setEditing(false);
    if (commit) onCommit(draft.trim());
  };

  return (
    <input
      className="field"
      type={numeric ? "number" : "text"}
      value={editing ? draft : value}
      placeholder={placeholder}
      min={numeric?.min}
      max={numeric?.max}
      step={numeric?.step}
      onFocus={() => {
        setDraft(value);
        setEditing(true);
      }}
      onChange={(event) => setDraft(event.target.value)}
      onBlur={() => finish(true)}
      onKeyDown={(event) => {
        if (event.key === "Enter") event.currentTarget.blur();
        if (event.key === "Escape") {
          setDraft(value);
          finish(false);
        }
      }}
    />
  );
}

function RangeField({
  value, parameter, onChange,
}: {
  value: number;
  parameter: ParamDescriptor;
  onChange: (value: number) => void;
}) {
  const lowest = Math.min(parameter.min ?? 0, parameter.max ?? 1);
  const highest = Math.max(parameter.min ?? 0, parameter.max ?? 1);

  return (
    <label className="mapping__field" title={formatParamValue(parameter, value)}>
      <DraftField
        value={String(value)}
        numeric={{
          min: lowest,
          max: highest,
          step: parameter.step && parameter.step > 0 ? parameter.step : "any",
        }}
        onCommit={(text) => {
          const parsed = Number(text);

          // An empty or half-typed field leaves the bound as it was rather than
          // reading as zero.
          if (text !== "" && Number.isFinite(parsed)) {
            onChange(Math.min(Math.max(parsed, lowest), highest));
          }
        }}
      />
      <span className="mapping__reading">{formatParamValue(parameter, value)}</span>
    </label>
  );
}

function parameterOf(nodes: MopsNode[], target: MacroTarget): ParamDescriptor | undefined {
  return nodes
    .find((node) => node.id === target.node)
    ?.data.descriptor.parameters.find((parameter) => parameter.id === target.param);
}

/** What the host's automation lane reads. One target speaks that target's language;
    several have nothing in common to speak, so they read as a percentage. */
function laneReadout(macro: MacroDefinition, parameter: ParamDescriptor | undefined): string {
  if (macro.targets.length !== 1 || !parameter) return `${Math.round(macro.value * 100)} %`;

  return hostReadout(parameter, macroTargetValue(parameter, macro.targets[0], macro.value));
}
