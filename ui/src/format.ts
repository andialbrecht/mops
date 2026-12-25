import type { MacroTarget, ParamDescriptor, ParamValue } from "./types";

const noteNames = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

/** Middle C is note 60 and called C3, matching JUCE's own naming. */
export function noteName(note: number): string {
  const clamped = Math.max(0, Math.min(127, Math.round(note)));
  return `${noteNames[clamped % 12]}${Math.floor(clamped / 12) - 2}`;
}

const controllerNames: Record<number, string> = {
  1: "Mod wheel",
  2: "Breath",
  4: "Foot",
  7: "Volume",
  8: "Balance",
  10: "Pan",
  11: "Expression",
  64: "Sustain",
  65: "Portamento",
  66: "Sostenuto",
  67: "Soft pedal",
  68: "Legato",
};

/** The same names the script API uses, so the inspector and the script agree. */
export function controllerName(number: number): string {
  const clamped = Math.max(0, Math.min(127, Math.round(number)));
  return controllerNames[clamped] ?? `CC ${clamped}`;
}

export function formatParamValue(parameter: ParamDescriptor, value: ParamValue | undefined): string {
  if (value === undefined) return "";

  switch (parameter.type) {
    case "toggle":
      return Number(value) >= 0.5 ? parameter.name : "";

    case "choice":
      return parameter.choices?.[Number(value)] ?? String(value);

    case "note":
      return noteName(Number(value));

    case "cc":
      return controllerName(Number(value));

    case "channel":
      return Number(value) <= 0 ? "all ch" : `ch ${Number(value)}`;

    case "integer": {
      const number = Math.round(Number(value));
      const sign = number > 0 && (parameter.min ?? 0) < 0 ? "+" : "";
      return `${sign}${number}${parameter.unit ?? ""}`;
    }

    case "number": {
      const number = Number(value);
      const text = Math.abs(number) >= 100 ? number.toFixed(0) : number.toFixed(2);
      return `${text}${parameter.unit ? ` ${parameter.unit}` : ""}`;
    }

    default:
      return "";
  }
}

//==============================================================================
/** A parameter whose value is a string rather than a number: not automatable, not
    drivable by a macro, and read once when the node is built. Mirrors
    `ParamDescriptor::isTextual` in `engine/Parameters.h`. */
export function isTextual(parameter: ParamDescriptor): boolean {
  return parameter.type === "text" || parameter.type === "textarea"
      || parameter.type === "code";
}

/** The grid a parameter snaps to, zero meaning continuous. Mirrors `parameterStep`
    in `engine/Macros.cpp`, which is where it is decided. */
export function parameterStep(parameter: ParamDescriptor): number {
  if (parameter.step && parameter.step > 0) return parameter.step;
  return parameter.type === "number" || isTextual(parameter) ? 0 : 1;
}

/** What a macro at `normalised` puts into the parameter it drives.

    Mirrors `macroTargetValue` in `engine/Macros.cpp`. The engine is the authority --
    this is here so the editor can show the value without asking for it once a frame,
    and the two are meant to agree exactly. */
export function macroTargetValue(
  parameter: ParamDescriptor,
  target: MacroTarget,
  normalised: number,
): number {
  const low = target.min ?? parameter.min ?? 0;
  const high = target.max ?? parameter.max ?? 1;
  const step = parameterStep(parameter);

  let value = low + Math.min(Math.max(normalised, 0), 1) * (high - low);

  if (step > 0) value = low + Math.round((value - low) / step) * step;

  const lowest = Math.min(parameter.min ?? 0, parameter.max ?? 1);
  const highest = Math.max(parameter.min ?? 0, parameter.max ?? 1);

  return Math.min(Math.max(value, lowest), highest);
}

/** What the host's automation lane shows for a value.

    Mirrors `formatParameterValue` in `MacroParameter.cpp`, which is what the DAW
    actually calls -- deliberately not `formatParamValue` above, which is the editor's
    own and says a toggle by naming it rather than with on/off. */
export function hostReadout(parameter: ParamDescriptor, value: number): string {
  switch (parameter.type) {
    case "toggle":
      return value >= 0.5 ? "on" : "off";

    case "channel":
      return value < 1 ? "all ch" : `ch ${Math.round(value)}`;

    default:
      return formatParamValue(parameter, value);
  }
}

//==============================================================================
const midiTypeNames: Record<number, string> = {
  0x80: "note off",
  0x90: "note on",
  0xa0: "poly at",
  0xb0: "cc",
  0xc0: "program",
  0xd0: "aftertouch",
  0xe0: "bend",
};

export function describeMidi(status: number, data1: number, data2: number): string {
  const type = status & 0xf0;
  const name = midiTypeNames[type] ?? "?";

  if (type === 0x90 && data2 === 0) return `note off ${noteName(data1)}`;
  if (type === 0x90 || type === 0x80) return `${name} ${noteName(data1)} v${data2}`;
  if (type === 0xb0) return `cc ${data1} = ${data2}`;
  if (type === 0xe0) return `bend ${data1 | (data2 << 7)}`;

  return `${name} ${data1}`;
}
