import type { MacroDefinition, MacroTarget, ParamDescriptor, ParamValue } from "../types";
import { macroCount } from "../types";
import { controllerName, formatParamValue, isTextual, macroTargetValue, noteName } from "../format";
import { isScriptNode, libraryTypeOf, type MopsNode } from "../graphModel";
import { keyLabel } from "../keys";

interface Props {
  node: MopsNode | null;
  scriptError?: string;
  macros: MacroDefinition[];
  onNumberChange: (nodeId: string, paramId: string, value: number) => void;
  onTextChange: (nodeId: string, paramId: string, value: string) => void;
  onMap: (nodeId: string, paramId: string, macroIndex: number | null) => void;
  onSelectMacro: (index: number) => void;
  onDelete?: (nodeId: string) => void;
  /** Open this node's script in the middle of the window. Absent where the script is
      already on screen. */
  onOpenScript?: () => void;
  /** What to say with no node to show. */
  emptyHint?: string;
}

/** What kind of node this is, in the words the rest of the editor uses for it. Which of
    the two kinds of script a node is decides what editing it costs, and the inspector is
    where somebody looks before they open anything. */
function kindOf(node: MopsNode): string {
  const { descriptor } = node.data;

  if (libraryTypeOf(node)) return `${descriptor.category} · your script · ${descriptor.type}`;
  if (isScriptNode(node)) return `${descriptor.category} · script in this patch`;

  return `${descriptor.category} · built in`;
}

/**
 * The selected node: what it is, what it does, and its controls.
 *
 * Never its code, which has a dock of its own beside this one: the loop of writing a
 * `Knob(...)`, applying it and turning it is this panel beside that one.
 */
export function Inspector({
  node, scriptError, macros, onNumberChange, onTextChange, onMap, onSelectMacro, onDelete,
  onOpenScript, emptyHint,
}: Props) {
  if (!node) {
    return (
      <div className="inspector">
        <p className="hint">{emptyHint ?? "Select a node to see its controls."}</p>
      </div>
    );
  }

  const { descriptor, params } = node.data;
  const canDelete = descriptor.role === "normal" && onDelete !== undefined;
  const parameters = descriptor.parameters.filter((parameter) => parameter.type !== "code");
  const script = isScriptNode(node);

  /** Which macro drives this parameter, if any. One parameter has at most one: two
      authorities on one value would make the patch depend on which moved last. */
  const macroFor = (paramId: string) =>
    macros.findIndex((macro) =>
      macro.targets.some((target) => target.node === node.id && target.param === paramId),
    );

  return (
    <div className="inspector">
      <div className="inspector__body">
        <h2 className="inspector__name">{descriptor.name}</h2>
        <p className="inspector__kind">{kindOf(node)}</p>
        {descriptor.description && <p className="inspector__about">{descriptor.description}</p>}

        {scriptError && <pre className="problem">{scriptError}</pre>}

        {parameters.length === 0 && (
          <p className="hint">{script ? "This script declares no controls yet." : "This node has no settings."}</p>
        )}

        {parameters.map((parameter) => {
          const driver = macroFor(parameter.id);

          // The mapping itself, not just which macro holds it: a macro can drive the
          // same parameter id on two different nodes, and this one is ours.
          const target =
            driver < 0
              ? undefined
              : macros[driver].targets.find(
                  (entry) => entry.node === node.id && entry.param === parameter.id,
                );

          return (
            <ParamControl
              key={`${node.id}:${parameter.id}`}
              parameter={parameter}
              value={params[parameter.id]}
              macros={macros}
              driver={driver >= 0 ? driver : null}
              target={target}
              onNumber={(value) => onNumberChange(node.id, parameter.id, value)}
              onText={(value) => onTextChange(node.id, parameter.id, value)}
              onMap={(index) => onMap(node.id, parameter.id, index)}
              onSelectMacro={onSelectMacro}
            />
          );
        })}
      </div>

      {onOpenScript || canDelete ? (
        <footer className="inspector__foot">
          {onOpenScript && (
            <button
              type="button"
              className="textAction"
              title={`Open this script in the middle of the window (${keyLabel("Enter")} on the canvas, or double-click the node)`}
              onClick={onOpenScript}
            >
              {script ? "Edit script" : "Read script"}
            </button>
          )}
          {canDelete && (
            <button type="button" className="textAction" onClick={() => onDelete!(node.id)}>
              Remove
            </button>
          )}
        </footer>
      ) : null}
    </div>
  );
}

//==============================================================================
export interface ControlProps {
  parameter: ParamDescriptor;
  value: ParamValue | undefined;
  macros: MacroDefinition[];
  driver: number | null;
  target: MacroTarget | undefined;
  onNumber: (value: number) => void;
  onText: (value: string) => void;
  onMap: (macroIndex: number | null) => void;
  onSelectMacro: (index: number) => void;
}

/** Few enough short choices to stand side by side as one row of buttons: every option
    visible and one press away, which a menu is not. More than that is a menu. */
const segmentable = (choices: string[]) =>
  choices.length >= 2 && choices.length <= 4 && choices.every((choice) => choice.length <= 9);

export function ParamControl({
  parameter, value, macros, driver, target, onNumber, onText, onMap, onSelectMacro,
}: ControlProps) {
  if (isTextual(parameter)) {
    const text = typeof value === "string" ? value : "";

    // A textarea is a text field with room in it, so the two share everything but the
    // element. Changing either rebuilds the node -- see `structureSignature` -- which
    // is why neither is a control you would automate.
    return (
      <div className="control">
        <label className="control__label">{parameter.name}</label>
        {parameter.type === "textarea" ? (
          <textarea
            className="field field--area"
            rows={8}
            spellCheck={false}
            value={text}
            onChange={(event) => onText(event.target.value)}
          />
        ) : (
          <input className="field" type="text" value={text} onChange={(event) => onText(event.target.value)} />
        )}
        {parameter.description && <p className="hint hint--small">{parameter.description}</p>}
      </div>
    );
  }

  // A macro owns what it drives: the control shows the value and stops taking one, so
  // there is never a question of which of the two the patch is playing.
  const driven = driver !== null && target !== undefined;
  const number = driven
    ? macroTargetValue(parameter, target, macros[driver].value)
    : Number(value ?? parameter.default ?? 0);

  const mapping = <MacroPicker macros={macros} driver={driver} onMap={onMap} onSelectMacro={onSelectMacro} />;

  const drivenNote = driven && (
    <p className="hint hint--small">
      Driven by {macros[driver].name || `Macro ${driver + 1}`}, from{" "}
      {formatParamValue(parameter, target.min ?? parameter.min ?? 0)} to{" "}
      {formatParamValue(parameter, target.max ?? parameter.max ?? 1)}.
    </p>
  );

  const about = parameter.description && <p className="hint hint--small">{parameter.description}</p>;

  if (parameter.type === "toggle") {
    const on = number >= 0.5;

    return (
      <div className="control control--row">
        <button
          type="button"
          role="switch"
          aria-checked={on}
          className={`switch${on ? " switch--on" : ""}`}
          disabled={driven}
          onClick={() => onNumber(on ? 0 : 1)}
        >
          <span className="switch__lamp" />
          {parameter.name}
        </button>
        {mapping}
        {drivenNote}
        {about}
      </div>
    );
  }

  if (parameter.type === "choice" || parameter.type === "channel") {
    const options =
      parameter.type === "choice"
        ? (parameter.choices ?? []).map((choice, index) => ({ value: index, label: choice }))
        : [
            ...((parameter.min ?? 0) <= 0 ? [{ value: 0, label: "All channels" }] : []),
            ...Array.from({ length: 16 }, (_, index) => ({ value: index + 1, label: `Channel ${index + 1}` })),
          ];
    const current = Math.round(number);

    return (
      <div className="control">
        <div className="control__head">
          <label className="control__label">{parameter.name}</label>
          {mapping}
        </div>

        {parameter.type === "choice" && segmentable(parameter.choices ?? []) ? (
          <div className="segments" role="radiogroup" aria-label={parameter.name}>
            {options.map((option) => (
              <button
                type="button"
                role="radio"
                aria-checked={option.value === current}
                key={option.label}
                className={`segments__item${option.value === current ? " segments__item--on" : ""}`}
                disabled={driven}
                onClick={() => onNumber(option.value)}
              >
                {option.label}
              </button>
            ))}
          </div>
        ) : (
          <select
            className="select"
            value={String(current)}
            disabled={driven}
            onChange={(event) => onNumber(Number(event.target.value))}
          >
            {options.map((option) => (
              <option value={option.value} key={option.label}>
                {option.label}
              </option>
            ))}
          </select>
        )}
        {drivenNote}
        {about}
      </div>
    );
  }

  const min = parameter.min ?? 0;
  const max = parameter.max ?? 1;
  const step = parameter.step && parameter.step > 0 ? parameter.step : (max - min) / 200;
  const display =
    parameter.type === "note"
      ? noteName(number)
      : parameter.type === "cc"
        ? controllerName(number)
        : parameter.type === "integer"
          ? String(Math.round(number))
          : number.toFixed(2);

  return (
    <div className="control">
      <div className="control__head">
        <label className="control__label">{parameter.name}</label>
        <span className="control__value">
          {display}
          {parameter.unit ? ` ${parameter.unit}` : ""}
        </span>
        {mapping}
      </div>

      <input
        className="fader"
        type="range"
        aria-label={parameter.name}
        min={min}
        max={max}
        step={step}
        value={number}
        disabled={driven}
        onChange={(event) => onNumber(Number(event.target.value))}
      />

      {drivenNote}
      {about}
    </div>
  );
}

//==============================================================================
/** The whole of mapping: pick a macro, or pick none. No modes, no arming. A small field
    beside each control that says `M3` or `—`, so what is mapped reads down the column. */
function MacroPicker({
  macros, driver, onMap, onSelectMacro,
}: {
  macros: MacroDefinition[];
  driver: number | null;
  onMap: (macroIndex: number | null) => void;
  onSelectMacro: (index: number) => void;
}) {
  return (
    <span className={`macroPicker${driver !== null ? " macroPicker--mapped" : ""}`}>
      {driver !== null && (
        <button
          type="button"
          className="macroPicker__go"
          title={`Show ${macros[driver].name || `Macro ${driver + 1}`}`}
          onClick={() => onSelectMacro(driver)}
        >
          →
        </button>
      )}

      <select
        className="macroPicker__select"
        value={driver === null ? "" : String(driver)}
        title="Which macro drives this"
        aria-label="Macro"
        onChange={(event) => onMap(event.target.value === "" ? null : Number(event.target.value))}
      >
        <option value="">—</option>
        {Array.from({ length: macroCount }, (_, index) => (
          <option value={index} key={index}>
            {`M${index + 1}${macros[index]?.name ? ` ${macros[index].name}` : ""}`}
          </option>
        ))}
      </select>
    </span>
  );
}
