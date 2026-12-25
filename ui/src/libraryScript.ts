import { useCallback, useEffect, useRef, useState } from "react";

import * as backend from "./backend";
import { freeName, suggestName, type Dialog } from "./components/ScriptDialogs";
import { drafts } from "./drafts";
import type { Catalog, ScriptEntry, ScriptLocation, ScriptSource } from "./types";

/** Short enough to read as an answer to what was just typed, as in the patch editor. */
const syntaxCheckDelayMs = 250;

/**
 * One script of the user's, open for editing.
 *
 * Everything about writing a script that is a *node type* rather than part of one patch:
 * where the text came from, whether it has been kept, and the four things that can be
 * done to it. The editor renders this; it never talks to the library itself.
 *
 * There is no "not saved anywhere yet" here on purpose. A script is named and written
 * before it is opened -- by the palette, or by a node in the patch being kept -- so the
 * thing on screen is always a file, and Save always means the same thing.
 */
export interface LibraryScript {
  /** The node type, e.g. `user.pulse`. */
  type: string;
  /** The file, without the `.lua`. */
  name: string;
  /** The folder it lives in, said once where somebody might want to go there. */
  directory: string;
  source: string;
  /** False until the source has arrived; the editor says so rather than showing empty
      code somebody could type into and lose. */
  ready: boolean;
  dirty: boolean;
  busy: boolean;
  /** Bumped when the editor is given somebody else's text, which is the one time it
      should forget where the cursor was and what could be undone. */
  revision: number;
  /** How many nodes in the patch are this script. */
  usage: number;
  /** What the last write did, in words fit to read. */
  note: string;
  /** Why the last one did not happen. */
  refusal: string;
  /** What parsing it says, while it is being typed. */
  syntax: string;
  /** Why this script is not a node type, when it is not one. Everything the engine can
      only find out by *running* the top level of a script lands here rather than in
      `syntax`, which is why a script can look fine and still not be in the palette.
      Empty as soon as the text has been touched: it is about the file as it stands. */
  problem: string;

  setSource: (text: string) => void;
  save: () => void;
  /** Opens one of the questions: renaming, deleting, or keeping a copy. */
  ask: (dialog: Dialog) => void;
  dialog: Dialog | null;
  answer: (value: string) => void;
  cancel: () => void;
  /** Runs `go`, or asks first when there is unsaved work to lose. */
  leave: (go: () => void) => void;
}

interface Options {
  /** Where editable scripts live. Nothing is written without one. */
  location: ScriptLocation | undefined;
  /** What is already in there, so a copy lands on a free name. */
  entries: ScriptEntry[];
  usage: number;
  /** Something was written: the catalogue that came back with it, and -- when the change
      was a rename -- which node type became which, so the patch can follow it. */
  onChanged: (catalog: Catalog, renamed?: { from: string; to: string }) => void;
  /** Another node type is what is being written now: a copy that was just made, or this
      same script under the name it was just given. */
  onOpen: (type: string, why: "copy" | "renamed") => void;
  /** The script is gone. There is nothing left for the editor to be about. */
  onClosed: () => void;
  /** The catalogue as it stands. A new one means the library has been read again, which
      is when the file under this editor may have changed underneath it. */
  catalog: Catalog | null;
}

/**
 * The script the big editor is writing, when what it is writing is one of the user's.
 *
 * `type` is the whole of the question: null while the editor is showing a script the
 * patch carries, one that is built in, or nothing at all.
 *
 * Beside the canvas that question changes with every click on a node, and a click on a
 * node is not a decision about unsaved work. So what was typed is kept, for as long as
 * the window is open, and is there again when its script is.
 */
export function useLibraryScript(type: string | null, options: Options): LibraryScript | null {
  const { location, entries, usage, onChanged, onOpen, onClosed, catalog } = options;

  /** Which script the text below belongs to. Not the same as `type` while a script is
      being read: showing the old code under the new name is how somebody saves one
      script over another. */
  const [openType, setOpenType] = useState<string | null>(null);
  const [name, setName] = useState("");
  const [source, setSource] = useState("");
  const [saved, setSaved] = useState("");
  const [revision, setRevision] = useState(0);
  const [note, setNote] = useState("");
  const [refusal, setRefusal] = useState("");
  const [syntax, setSyntax] = useState("");
  const [busy, setBusy] = useState(false);
  const [dialog, setDialog] = useState<Dialog | null>(null);

  /** What the discard question is standing in the way of. */
  const pending = useRef<() => void>(() => {});

  /** A script this editor is about to be pointed at whose text it already has: the one it
      just renamed, or the copy it just wrote. Reading either back would be reading out
      what is on screen -- and in the renamed case would throw away unsaved work, which
      nobody asked for by pressing Rename. */
  const adopted = useRef<{ type: string; name: string } | null>(null);

  /** What was on screen when the editor was pointed somewhere else. */
  const left = useRef<{ type: string | null; source: string; saved: string }>({ type: null, source: "", saved: "" });
  left.current = { type: openType, source, saved };

  useEffect(() => {
    // Taken whether or not it turns out to be about this script: it is only ever true of
    // the very next one opened, and a rename that changed nothing would otherwise leave
    // it lying in wait to answer for somebody else's text.
    const carried = adopted.current;
    adopted.current = null;

    const was = left.current;

    if (was.type !== null && was.type !== type && carried?.type !== type) {
      drafts.park(was.type, was.source, was.saved);
    }

    if (type === null) {
      setOpenType(null);
      return;
    }

    if (carried?.type === type) {
      // The file under this name was just written, or moved here, from what is on screen.
      drafts.forget(type);
      setOpenType(type);
      setName(carried.name);
      return;
    }

    let cancelled = false;

    void backend.readScript(type).then((script) => {
      if (cancelled) return;

      if (!script.name) drafts.forget(type);
      const draft = drafts.take(type, script.source);

      setOpenType(type);
      setName(script.name);
      setSource(draft?.source ?? script.source);
      setSaved(script.source);
      setRevision((current) => current + 1);
      setNote(
        draft === undefined
          ? ""
          : draft.fileChanged
            ? "What you had typed here and not saved. The file has changed on disk since; saving replaces it."
            : "What you had typed here and not saved.",
      );
      setSyntax("");
      setRefusal(script.name ? "" : script.error);
    });

    return () => {
      cancelled = true;
    };
  }, [type]);

  // The same answer the patch editor gets while somebody types, from the same call:
  // reading a script is not running it, and it touches neither patch nor library.
  useEffect(() => {
    if (openType === null) return;

    let cancelled = false;

    const timer = window.setTimeout(async () => {
      const message = await backend.checkScript(source);
      if (!cancelled) setSyntax(message);
    }, syntaxCheckDelayMs);

    return () => {
      cancelled = true;
      window.clearTimeout(timer);
    };
  }, [openType, source]);

  /** Read from the effect below, which must not run again every time either changes. */
  const savedText = useRef(saved);
  savedText.current = saved;
  const unsaved = useRef(false);
  unsaved.current = openType !== null && source !== saved;

  // mops reads the library again whenever its window comes back to the front, and the
  // file under this editor is one of the things that may have changed while it was away.
  // Keyed on the catalogue because that is what a rescan produces a new one of.
  //
  // Unsaved work is never overwritten by this. The file is not more entitled to the
  // editor than the person typing in it, so it says what happened instead and leaves the
  // choice where it belongs -- with Save, which is about to replace what is on disk.
  useEffect(() => {
    if (openType === null || catalog === null) return;

    let cancelled = false;

    void backend.readScript(openType).then((script) => {
      // No name is no script: it has been renamed or deleted out from under this read,
      // and the empty source it answers with is not something to put on screen.
      if (cancelled || !script.name || script.source === savedText.current) return;

      if (unsaved.current) {
        setNote("This script changed on disk. Saving replaces what is there now.");
        return;
      }

      setName(script.name);
      setSource(script.source);
      setSaved(script.source);
      setRevision((current) => current + 1);
      setNote("Reloaded: this script changed outside mops.");
    });

    return () => {
      cancelled = true;
    };
    // Not on `openType`: opening a script has just read it, and this is only about the
    // library being read again underneath one that is already open.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [catalog]);

  const write = useCallback(
    async (as: string, overwrite: boolean, copy: boolean) => {
      if (!location) return;

      setBusy(true);
      const result = await backend.saveScript(location.id, as, source, overwrite);
      setBusy(false);

      const change = result?.library;

      if (!change?.ok) {
        if (change?.clash) setDialog({ kind: "replace", name: as });
        else setRefusal(change?.error ?? "the plugin did not answer");

        return;
      }

      setSaved(source);
      setRefusal("");
      onChanged(result);

      if (copy) {
        // The copy is what is being written from here on, and the patch is untouched:
        // the nodes that were the original still are. Its text is the text on screen --
        // it was just written from it -- so the editor keeps what it has.
        adopted.current = { type: change.type, name: change.name };
        setNote(`Saved a copy. It is ${change.type} in the palette.`);
        onOpen(change.type, "copy");
        return;
      }

      setNote(
        usage > 0
          ? `Saved. ${usage} node${usage === 1 ? "" : "s"} in this patch just rebuilt.`
          : "Saved.",
      );
    },
    [location, onChanged, onOpen, source, usage],
  );

  const save = useCallback(() => {
    if (openType !== null && name) void write(name, true, false);
  }, [name, openType, write]);

  const rename = useCallback(
    async (to: string) => {
      if (openType === null) return;

      setBusy(true);
      const result = await backend.renameScript(openType, to);
      setBusy(false);

      const change = result?.library;

      if (!change?.ok) {
        setRefusal(change?.error ?? "the plugin did not answer");
        return;
      }

      // A rename moves the file and says nothing about its contents, so what is in the
      // editor -- saved or not -- is still what is being written.
      adopted.current = { type: change.type, name: change.name };
      setName(change.name);
      setRefusal("");
      setNote(`Renamed. It is ${change.type} now.`);
      onChanged(result, { from: openType, to: change.type });
      onOpen(change.type, "renamed");
    },
    [onChanged, onOpen, openType],
  );

  const remove = useCallback(async () => {
    if (openType === null) return;

    setBusy(true);
    const result = await backend.deleteScript(openType);
    setBusy(false);

    const change = result?.library;

    if (!change?.ok) {
      setRefusal(change?.error ?? "the plugin did not answer");
      return;
    }

    // Nothing is left for unsaved text to be an edit of.
    setSaved(source);
    onChanged(result);
    onClosed();
  }, [onChanged, onClosed, openType, source]);

  const dirty = openType !== null && source !== saved;

  const leave = useCallback(
    (go: () => void) => {
      if (dirty) {
        pending.current = go;
        setDialog({ kind: "discard" });
        return;
      }

      go();
    },
    [dirty],
  );

  if (type === null) return null;

  return {
    type,
    name,
    directory: location?.directory ?? "",
    source,
    ready: openType === type,
    dirty,
    busy,
    revision,
    usage,
    note,
    refusal,
    syntax,
    // Read from the catalogue rather than remembered from the open, so that saving a fix
    // clears it and saving another mistake replaces it.
    problem: dirty ? "" : (entries.find((entry) => entry.type === openType)?.error ?? ""),
    // Typing is the answer to whatever the last line under the editor said, so it stops
    // saying it. Nothing else here clears the note: every message it carries is about
    // something that has just happened to the file, and reading one is not an event.
    setSource: (text: string) => {
      setSource(text);
      setNote("");
    },
    save,
    dialog,
    // A copy needs somewhere free to land, and what is free is a question about the
    // library rather than about the editor -- so it is answered here.
    ask: (asked: Dialog) =>
      setDialog(
        asked.kind === "saveAs" && !asked.name
          ? { kind: "saveAs", name: freeName(suggestName(`${name}-copy`), entries) }
          : asked,
      ),
    cancel: () => setDialog(null),
    leave,
    answer: (value: string) => {
      setDialog(null);

      switch (dialog?.kind) {
        case "saveAs":
          void write(value, false, true);
          break;
        case "replace":
          void write(dialog.name ?? "", true, dialog.name !== name);
          break;
        case "rename":
          void rename(value);
          break;
        case "delete":
          void remove();
          break;
        case "discard":
          // Nothing is written: leaving is what was asked for, and the text on screen
          // stops being unsaved work by being left behind.
          setSaved(source);
          pending.current();
          break;
      }
    },
  };
}

//==============================================================================
/**
 * The source of a script nobody can write to: one of the built-in ones.
 *
 * They are Lua like every other, and reading one is how somebody finds out what a node
 * really does and what theirs could look like. Kept once read, because what is compiled
 * into the plugin does not change while it runs. Null while there is nothing to show yet.
 */
const builtIn = new Map<string, ScriptSource>();

export function useBuiltInScript(type: string | null): ScriptSource | null {
  const [, arrived] = useState(0);

  useEffect(() => {
    if (type === null || builtIn.has(type)) return;

    let cancelled = false;

    void backend.readScript(type).then((script) => {
      builtIn.set(type, script);
      if (!cancelled) arrived((count) => count + 1);
    });

    return () => {
      cancelled = true;
    };
  }, [type]);

  return type === null ? null : (builtIn.get(type) ?? null);
}
