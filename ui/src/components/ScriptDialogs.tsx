import { useEffect, useRef, useState } from "react";

import * as backend from "../backend";
import type { Catalog, LibraryChange, ScriptEntry, ScriptLocation } from "../types";

/** What a new script starts as: the two lines that name it, and the handler everything
    else is written around. */
export const blankScript = [
  'node.name  = "My node"',
  'node.about = "What it does."',
  "",
  "function on.note(n)",
  "  -- the notes coming in are yours; change them, or emit your own",
  "end",
  "",
].join("\n");

/** A name is a file and a node type, so it is letters, digits and the three characters
    that join them. This is the suggestion, not the rule -- the engine is what refuses
    a name, and it refuses the same ones. */
export function suggestName(text: string): string {
  const cleaned = text
    .trim()
    .toLowerCase()
    .replace(/[^a-z0-9._-]+/g, "-")
    .replace(/^[.\-]+/, "")
    .replace(/[.\-]+$/, "");

  return cleaned || "script";
}

/** Somewhere to land that is not on top of something. */
export function freeName(base: string, taken: ScriptEntry[]): string {
  const used = new Set(taken.map((entry) => entry.name));

  if (!used.has(base)) return base;

  for (let n = 2; n < 100; ++n) {
    if (!used.has(`${base}-${n}`)) return `${base}-${n}`;
  }

  return base;
}

//==============================================================================
/** The one thing a dialog is for: a name to type, or a question to answer. Held as
    data rather than as a callback, so what is being asked survives a re-render. */
export type DialogKind = "saveAs" | "rename" | "replace" | "delete" | "discard";

export interface Dialog {
  kind: DialogKind;
  /** What the name field starts as, or which script would be replaced. */
  name?: string;
}

/** Escape leaves the question, and a question is always the innermost thing on screen:
    the editor underneath stops listening for the key while one is open, precisely so
    that this can have it. Held in a ref because the caller's `onCancel` is written
    inline, and re-subscribing to the window once per render is not free. */
function useEscape(onCancel: () => void) {
  const cancel = useRef(onCancel);
  cancel.current = onCancel;

  useEffect(() => {
    const key = (event: KeyboardEvent) => {
      if (event.key === "Escape" && !event.defaultPrevented) cancel.current();
    };

    window.addEventListener("keydown", key);
    return () => window.removeEventListener("keydown", key);
  }, []);
}

//==============================================================================
/** One question at a time, over the editor. A name to type, or a yes. */
export function Ask({
  dialog, usage, scriptName, onAnswer, onCancel,
}: {
  dialog: Dialog;
  usage: number;
  scriptName: string;
  onAnswer: (answer: string) => void;
  onCancel: () => void;
}) {
  const naming = dialog.kind === "saveAs" || dialog.kind === "rename";
  const [value, setValue] = useState(dialog.name ?? "");

  useEscape(onCancel);

  const text = {
    saveAs: { title: "Save a copy", confirm: "Save" },
    rename: { title: `Rename ${scriptName}`, confirm: "Rename" },
    replace: { title: `Replace ${dialog.name}?`, confirm: "Replace" },
    delete: { title: `Delete ${scriptName}?`, confirm: "Delete" },
    discard: { title: "Leave without saving?", confirm: "Discard" },
  }[dialog.kind];

  const destructive = dialog.kind === "replace" || dialog.kind === "delete" || dialog.kind === "discard";

  return (
    <div className="dialog" onMouseDown={onCancel}>
      <form
        className="dialog__panel"
        onMouseDown={(event) => event.stopPropagation()}
        onSubmit={(event) => {
          event.preventDefault();
          if (!naming || value.trim()) onAnswer(value.trim());
        }}
      >
        <h3 className="dialog__title">{text.title}</h3>

        {naming ? (
          <>
            <input
              className="textInput"
              autoFocus
              value={value}
              spellCheck={false}
              onChange={(event) => setValue(event.target.value)}
            />
            <NameHint value={value} />
          </>
        ) : (
          <p className="hint hint--small">
            {dialog.kind === "replace" && "There is already a script of that name. What it says now is what would be lost."}
            {dialog.kind === "delete" &&
              (usage > 0
                ? `${usage} node${usage === 1 ? "" : "s"} in this patch ${usage === 1 ? "is" : "are"} this script, and would have no node type to be.`
                : "It goes from the palette, and from the folder it lives in.")}
            {dialog.kind === "discard" && "What is in the editor has not been saved."}
          </p>
        )}

        <div className="dialog__buttons">
          <button type="button" className="linkButton" onClick={onCancel}>
            Cancel
          </button>
          {/* Focused when there is no field to focus, so Return answers the question
              instead of going back to whatever was pressed to ask it. */}
          <button
            type="submit"
            className={`button${destructive ? " button--bad" : ""}`}
            autoFocus={!naming}
          >
            {text.confirm}
          </button>
        </div>
      </form>
    </div>
  );
}

//==============================================================================
/**
 * Naming a script, and writing it.
 *
 * The one step between something that is only an idea -- or only a node in one patch --
 * and a script of your own: everything mops can open in the editor exists in the library
 * first, so this is where every script starts.
 *
 * It writes as well as asks, because the two cannot be told apart from outside: a name
 * already taken is only found out by trying, and the way past it is the same dialog
 * saying so.
 */
export function NameScript({
  location, entries, suggestion, source, title, hint, onSaved, onCancel,
}: {
  location: ScriptLocation;
  entries: ScriptEntry[];
  suggestion: string;
  source: string;
  title: string;
  /** What saving this one means here, when that is not obvious from the title. */
  hint?: string;
  onSaved: (change: LibraryChange, catalog: Catalog) => void;
  onCancel: () => void;
}) {
  const [value, setValue] = useState(() => freeName(suggestName(suggestion), entries));
  const [refusal, setRefusal] = useState("");
  const [clash, setClash] = useState("");
  const [busy, setBusy] = useState(false);

  useEscape(onCancel);

  const write = async (overwrite: boolean) => {
    const name = value.trim();

    if (!name) return;

    setBusy(true);
    const result = await backend.saveScript(location.id, name, source, overwrite);
    setBusy(false);

    const change = result?.library;

    if (!change?.ok) {
      if (change?.clash) setClash(name);
      else setRefusal(change?.error ?? "the plugin did not answer");

      return;
    }

    onSaved(change, result);
  };

  return (
    <div className="dialog" onMouseDown={onCancel}>
      <form
        className="dialog__panel"
        onMouseDown={(event) => event.stopPropagation()}
        onSubmit={(event) => {
          event.preventDefault();
          void write(clash === value.trim());
        }}
      >
        <h3 className="dialog__title">{title}</h3>

        <input
          className="textInput"
          autoFocus
          value={value}
          spellCheck={false}
          onChange={(event) => {
            setValue(event.target.value);
            setClash("");
            setRefusal("");
          }}
        />

        <NameHint value={value} />
        {hint && <p className="hint hint--small">{hint}</p>}

        {clash === value.trim() && (
          <p className="hint hint--small hint--bad">
            There is already a script called {clash}. Saving now replaces what it says.
          </p>
        )}

        {refusal && <p className="hint hint--small hint--bad">{refusal}</p>}

        <div className="dialog__buttons">
          <button type="button" className="linkButton" onClick={onCancel}>
            Cancel
          </button>
          <button
            type="submit"
            className={`button${clash === value.trim() ? " button--bad" : ""}`}
            disabled={busy || !value.trim()}
          >
            {clash === value.trim() ? "Replace" : "Save"}
          </button>
        </div>
      </form>
    </div>
  );
}

//==============================================================================
/** Said wherever a script is being named, because the name is not only a file name:
    it is what the palette will call the node type. */
function NameHint({ value }: { value: string }) {
  return (
    <p className="hint hint--small">
      The file, and the node type: <code>user.{value.trim() || "…"}</code>. Letters,
      digits, dots, dashes and underscores.
    </p>
  );
}
