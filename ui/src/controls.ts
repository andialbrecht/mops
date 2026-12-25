/**
 * What ties a script to the controls beside it.
 *
 * A control is a line of the script -- `params.amount = Knob("Amount")` -- and the
 * inspector draws one for each. The code says where each one stands, on the line that
 * made it, so the two panels read as two sides of one thing.
 */

import { hostReadout, isTextual, macroTargetValue } from "./format";
import type { MopsNode } from "./graphModel";
import type { MacroDefinition } from "./types";

/** The parameter each line of a script declares. Lines are 1-based, as an editor counts.

    Read off the text rather than asked of the engine, which knows the parameters but not
    where they were written. A declaration laid out some other way simply goes unmarked. */
export function declaredControls(source: string): { id: string; line: number }[] {
  return source.split("\n").flatMap((text, index) => {
    const match = text.match(/^\s*params\.([A-Za-z_]\w*)\s*=(?!=)/);
    return match ? [{ id: match[1], line: index + 1 }] : [];
  });
}

/** Where every control of a node stands, in words. A macro's value where one is driving,
    because that is what the script is reading. */
export function controlValues(node: MopsNode, macros: MacroDefinition[]): Record<string, string> {
  const values: Record<string, string> = {};

  for (const parameter of node.data.descriptor.parameters) {
    if (isTextual(parameter)) continue;

    const driver = macros.findIndex((macro) =>
      macro.targets.some((target) => target.node === node.id && target.param === parameter.id),
    );
    const target = macros[driver]?.targets.find(
      (entry) => entry.node === node.id && entry.param === parameter.id,
    );

    values[parameter.id] = target
      ? `M${driver + 1} · ${hostReadout(parameter, macroTargetValue(parameter, target, macros[driver].value))}`
      : hostReadout(parameter, Number(node.data.params[parameter.id] ?? parameter.default ?? 0));
  }

  return values;
}
