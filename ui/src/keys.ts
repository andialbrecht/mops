/**
 * The editor's keys, in one place, and what they are called where they are read.
 *
 * Every command has a name in the command palette, and the palette is where its key is
 * shown; a key nobody can look up is a key nobody presses. Inside a plugin the host gets
 * the keyboard first and some of these will never arrive -- which is why each one is a
 * command with a name before it is a key.
 */

export const isMac = typeof navigator !== "undefined" && /Mac|iP(hone|ad)/.test(navigator.userAgent);

/** `Mod` is ⌘ on a Mac and Ctrl elsewhere, as CodeMirror spells it. */
export function keyLabel(spec: string): string {
  // A spec ending in "--" names the minus key itself, which a split on "-" would lose.
  const parts = spec.endsWith("--") ? [...spec.slice(0, -2).split("-"), "-"] : spec.split("-");
  const key = parts.pop() ?? "";
  const names: Record<string, string> = {
    "-": "−",
    Enter: "↵",
    Escape: "Esc",
    Backspace: "⌫",
    Space: "Space",
  };
  const shown = names[key] ?? key.toUpperCase();

  if (isMac) {
    const marks: Record<string, string> = { Mod: "⌘", Shift: "⇧", Alt: "⌥" };
    return parts.map((part) => marks[part] ?? part).join("") + shown;
  }

  return [...parts.map((part) => (part === "Mod" ? "Ctrl" : part)), shown].join("+");
}

/** Whether a keyboard event is the key `spec` names. */
export function matches(event: KeyboardEvent, spec: string): boolean {
  const parts = spec.split("-");
  const key = parts.pop() ?? "";
  const wantMod = parts.includes("Mod");
  const wantShift = parts.includes("Shift");
  const wantAlt = parts.includes("Alt");
  const mod = isMac ? event.metaKey : event.ctrlKey;

  if (mod !== wantMod || event.shiftKey !== wantShift || event.altKey !== wantAlt) return false;

  const pressed = key === "Space" ? " " : key;

  return event.key.toLowerCase() === pressed.toLowerCase();
}

/** The editor's own keys. Kept clear of what CodeMirror binds while code has focus:
    every one of these that matters while writing is checked before it gets there. */
export const keys = {
  commands: "Mod-k",
  library: "Mod-b",
  script: "Mod-e",
  rightDock: "Mod-r",
  monitor: "Mod-j",
  inspector: "Mod-i",
  assistant: "Mod-l",
  allDocks: "Mod-Shift-Enter",
  apply: "Mod-Enter",
  save: "Mod-s",
  panic: "Mod-.",
  back: "Escape",
} as const;
