import { useEffect, type ReactNode } from "react";

import type { LibraryScript } from "../libraryScript";
import type { MopsNode } from "../graphModel";
import type { ScriptSource } from "../types";
import { keyLabel, keys } from "../keys";
import { LuaEditor } from "./CodeEditor";
import { Ask } from "./ScriptDialogs";

interface Props {
  /** Under the canvas, about whatever is selected there; or with the middle of the
      window to itself. */
  place: "dock" | "middle";
  /** How tall it is under the canvas. The stylesheet keeps it from taking all of it. */
  height: number;
  /** The node this script is about, when there is one. A script of yours opened from the
      library has none until the patch uses it -- and then it is that node's script too,
      because there is only one copy of it anywhere. */
  node: MopsNode | null;
  /** Set when what is being written lives in the library rather than in this patch. The
      two are different things and the head says which; everything else is the same. */
  script?: LibraryScript | null;
  /** The node's script when it is one of the built-in ones, which are read and copied but
      not written. */
  builtIn?: ScriptSource | null;
  /** Where the node's controls stand, for the lines that declare them. */
  values?: Record<string, string>;
  /** Make a copy of a built-in script the user's own, and the node with it. Absent when
      there is nowhere to keep one. */
  onEditCopy?: () => void;
  /** From one place to the other. */
  onExpand: () => void;
  scriptError?: string;
  autoApply: boolean;
  scriptsPending: boolean;
  /** What the engine is running for a script, when it has been given one. */
  appliedScript: (nodeId: string, paramId: string) => string | undefined;
  onTextChange: (nodeId: string, paramId: string, value: string) => void;
  onAutoApplyChange: (autoApply: boolean) => void;
  onApplyScripts: () => void;
  /** Set when there is a library to keep this patch's script in. Absent for a script
      that is already in one -- it is kept. */
  onSaveToLibrary?: () => void;
  /** A script the assistant offered for this one, shown in the code's place until it is
      decided on or put aside. The code stays mounted underneath, so its cursor and its
      undo history are where they were when the offer is put aside. */
  review?: ReactNode;
  /** Something is open over this one, and Escape belongs to that. */
  covered?: boolean;
  /** Back to the canvas. Asks first when that would cost unsaved work. */
  onClose: () => void;
}

const lines = (text: string) => `${text.split("\n").length} lines`;

/**
 * A script: what the selected node is.
 *
 * Under the canvas it follows the selection, between the patch the node is in and beside
 * the controls its script declares -- the three together are how mops works, and seeing
 * them together is how somebody finds that out. Every node has something to show here,
 * the built-in ones included.
 *
 * With the middle to itself it takes the canvas's place and nothing else's: the controls,
 * the monitor and the assistant are the same docks as beside the canvas. Where you are is
 * said at the top of the window, and Escape or the crumb before it goes back.
 *
 * One element in both places, so the cursor and what can be undone survive the way from
 * one to the other, and the canvas keeps its viewport underneath.
 *
 * **This is the only script editor there is.** Whether the code belongs to one node in
 * this patch or to a script of yours that several patches use, it is written here and it
 * is written the same way; what differs is what the head says it is, and what the one
 * filled button does.
 */
export function ScriptView({
  place, height, node, script, builtIn, values, scriptError, autoApply, scriptsPending, appliedScript, onTextChange,
  onAutoApplyChange, onApplyScripts, onSaveToLibrary, onEditCopy, onExpand, review, covered, onClose,
}: Props) {
  const docked = place === "dock";

  useEffect(() => {
    // Not while a question is open over this: the innermost thing on screen is what
    // Escape leaves, and it is not this one.
    if (covered || script?.dialog) return;

    const close = (event: KeyboardEvent) => {
      // CodeMirror gets Escape first -- it closes a completion popup with it, and says so
      // by preventing the default. Leaving is what Escape means only when nothing nearer
      // has claimed it.
      if (event.key !== "Escape" || event.defaultPrevented) return;

      if (!docked) onClose();
      // Beside the canvas there is nowhere to go back to, but the keyboard goes back.
      else if (event.target instanceof HTMLElement && event.target.closest(".scriptView")) event.target.blur();
    };

    window.addEventListener("keydown", close);
    return () => window.removeEventListener("keydown", close);
  }, [covered, docked, onClose, script?.dialog]);

  const reviewing = review !== undefined && review !== null;

  const expand = <ExpandButton docked={docked} onClick={docked ? onExpand : onClose} />;
  const frame = { values, expand, autoFocus: !docked };

  return (
    <section
      className={`scriptView${docked ? " scriptView--docked" : ""}`}
      aria-label="Script"
      style={docked ? { flexBasis: height } : undefined}
    >
      {script ? (
        <LibraryScriptPane {...frame} script={script} scriptError={scriptError} hidden={reviewing} />
      ) : !node ? (
        <div className="scriptPane">
          <header className="zoneHead">
            <span className="zoneHead__dock">Script</span>
          </header>
          <p className="hint scriptPane__wait">
            {"Every node is a Lua script. Select one to read what it does.\nThe controls beside it are the ones its script declares."}
          </p>
        </div>
      ) : node.data.descriptor.parameters.every((parameter) => parameter.type !== "code") ? (
        <BuiltInScriptPane {...frame} node={node} source={builtIn ?? null} scriptError={scriptError} onEditCopy={onEditCopy} />
      ) : (
        <PatchScriptPane
          {...frame}
          node={node}
          scriptError={scriptError}
          autoApply={autoApply}
          scriptsPending={scriptsPending}
          appliedScript={appliedScript}
          onTextChange={onTextChange}
          onAutoApplyChange={onAutoApplyChange}
          onApplyScripts={onApplyScripts}
          onSaveToLibrary={onSaveToLibrary}
          hidden={reviewing}
        />
      )}

      {review}

      {script?.dialog && (
        <Ask
          dialog={script.dialog}
          usage={script.usage}
          scriptName={script.name}
          onCancel={script.cancel}
          onAnswer={script.answer}
        />
      )}
    </section>
  );
}

//==============================================================================
/** What the three kinds of script have in common: where they are, and the controls. */
interface Frame {
  values?: Record<string, string>;
  expand: ReactNode;
  /** With the middle to itself the code is what the keys are for. Beside the canvas it is
      not: selecting a node must not take Backspace and Space away from the canvas. */
  autoFocus: boolean;
}

function ExpandButton({ docked, onClick }: { docked: boolean; onClick: () => void }) {
  const label = docked
    ? `Give the script the whole middle (${keyLabel("Enter")} on the canvas, or double-click the node)`
    : `Back beside the patch (${keyLabel(keys.back)})`;

  return (
    <button type="button" className="zoneHead__expand" title={label} aria-label={label} onClick={onClick}>
      <svg width="12" height="12" viewBox="0 0 12 12" aria-hidden="true">
        <path d={docked ? "M7 1h4v4M11 1 7 5M5 11H1V7M1 11l4-4" : "M11 5H7V1M7 5l4-4M1 7h4v4M5 7l-4 4"} />
      </svg>
    </button>
  );
}

/** A script that came with mops: the same code in the same place, to be read. Changing it
    is making a copy, and the node becomes the copy -- so the way from "what does this do"
    to "mine does it differently" is one button. */
function BuiltInScriptPane({
  node, source, values, expand, autoFocus, scriptError, onEditCopy,
}: Frame & { node: MopsNode; source: ScriptSource | null; scriptError?: string; onEditCopy?: () => void }) {
  const { descriptor } = node.data;

  return (
    <div className="scriptPane">
      <header className="zoneHead">
        <span className="zoneHead__dock">Script</span>
        <span className="zoneHead__title">{descriptor.type}.lua</span>
        <span className="zoneHead__tag">built in · read only</span>

        <span className="zoneHead__spacer" />

        {onEditCopy && source?.source && (
          <button
            type="button"
            className="button"
            title="Keep a copy in your library and make this node that copy"
            onClick={onEditCopy}
          >
            Edit a copy…
          </button>
        )}
        {expand}
      </header>

      <div className="scriptPane__code">
        {source?.source ? (
          <LuaEditor
            key={descriptor.type}
            value={source.source}
            error={scriptError}
            values={values}
            autoFocus={autoFocus}
            readOnly
          />
        ) : (
          source && <p className="hint scriptPane__wait">{source.error}</p>
        )}
      </div>

      {scriptError && <pre className="problem problem--bar">{scriptError}</pre>}
    </div>
  );
}

//==============================================================================
/** A node's own script: what it is, the code, and the two ends of one decision -- put it
    back to what is playing, or play what is written. */
function PatchScriptPane({
  node, scriptError, autoApply, scriptsPending, appliedScript, onTextChange, onAutoApplyChange,
  onApplyScripts, onSaveToLibrary, hidden, values, expand, autoFocus,
}: Frame &
  Pick<
    Props,
    | "scriptError" | "autoApply" | "scriptsPending" | "appliedScript" | "onTextChange"
    | "onAutoApplyChange" | "onApplyScripts" | "onSaveToLibrary"
  > & { node: MopsNode; hidden: boolean }) {
  const parameter = node.data.descriptor.parameters.find((entry) => entry.type === "code");

  if (!parameter) return <p className="hint">This node has no script to write.</p>;

  const value = String(node.data.params[parameter.id] ?? "");
  const applied = appliedScript(node.id, parameter.id);

  // The one question the head answers: is this the script the engine is running? Not
  // knowing -- a node added since the last apply -- is not the same as being changed,
  // and reads as at rest: there is nothing here to put back.
  const changed = applied !== undefined && applied !== value;

  return (
    <div className="scriptPane" hidden={hidden}>
      <header className="zoneHead">
        <span className="zoneHead__dock">Script</span>
        <span className="zoneHead__title">{node.data.descriptor.name}</span>
        <span className="zoneHead__tag">
          script in this patch · {node.id} · {lines(value)}
        </span>

        <span className="zoneHead__spacer" />

        <button
          type="button"
          role="switch"
          aria-checked={autoApply}
          className={`switch${autoApply ? " switch--on" : ""}`}
          title="Play every change as it is typed"
          onClick={() => onAutoApplyChange(!autoApply)}
        >
          <span className="switch__lamp" />
          Auto apply
        </button>

        {/* Back to the text the engine has. One click and no question asked, because it
            is a normal edit as far as the editor is concerned -- CodeMirror's history has
            it, so Undo brings the typing back. No key of its own: a shortcut for it is
            one slip away from losing what somebody just typed. */}
        <button
          type="button"
          className="textAction"
          disabled={!changed}
          title={changed ? "Put the code back to the script the engine is running" : "This is the script the engine is running"}
          onClick={() => applied !== undefined && onTextChange(node.id, parameter.id, applied)}
        >
          Revert
        </button>

        {/* A script worth keeping is worth keeping from where it is being written. */}
        {onSaveToLibrary && (
          <button
            type="button"
            className="textAction"
            title={`Keep this script in your library (${keyLabel(keys.save)})`}
            onClick={onSaveToLibrary}
          >
            Save to library
          </button>
        )}

        {/* The one filled button. Pending while there is something to play -- the colour
            of everything waiting on you, unsaved or unapplied, everywhere in mops. */}
        <button
          type="button"
          className={`button${scriptsPending ? " button--pending" : " button--primary"}`}
          disabled={!scriptsPending}
          title={scriptsPending ? `Play what is written here (${keyLabel(keys.apply)})` : "The engine is running this script"}
          onClick={onApplyScripts}
        >
          Apply <kbd>{keyLabel(keys.apply)}</kbd>
        </button>
        {expand}
      </header>

      <div className="scriptPane__code">
        <LuaEditor
          key={`${node.id}:${parameter.id}`}
          value={value}
          error={scriptError}
          values={values}
          autoFocus={autoFocus}
          onChange={(text) => onTextChange(node.id, parameter.id, text)}
          shortcuts={{ apply: onApplyScripts, save: onSaveToLibrary }}
        />
      </div>

      {scriptError && <pre className="problem problem--bar">{scriptError}</pre>}
    </div>
  );
}

//==============================================================================
/**
 * A script of the user's, and everything that can be done to one.
 *
 * Saving writes the file, and mops reads the library again on the spot -- so every node
 * of this type in every open patch is the new version a moment later. That is the point
 * of a script being in the library, and the reason Save is a button rather than something
 * that happens as you type.
 */
function LibraryScriptPane({
  script, scriptError, hidden, values, expand, autoFocus,
}: Frame & {
  script: LibraryScript;
  scriptError?: string;
  hidden: boolean;
}) {
  if (!script.ready) {
    return <p className="hint scriptPane__wait">Opening {script.type}…</p>;
  }

  // One line of bad news at a time, nearest cause first: what the plugin refused, then
  // what will not parse, then why the file as it stands is not a node type, then any
  // runtime error from a running node of this type.
  const trouble = script.refusal || script.syntax || script.problem || scriptError;

  return (
    <div className="scriptPane" hidden={hidden}>
      <header className="zoneHead">
        <span className="zoneHead__dock">Script</span>
        <span className="zoneHead__title">
          {script.name}.lua
          {script.dirty && <span className="zoneHead__dirty" title="Not saved"> •</span>}
        </span>
        <span className="zoneHead__tag">
          your script · {script.type}
          {script.usage > 0 && ` · ${script.usage} node${script.usage === 1 ? "" : "s"} in this patch`}
        </span>

        <span className="zoneHead__spacer" />

        <button
          type="button"
          className="textAction"
          disabled={script.busy}
          onClick={() => script.ask({ kind: "rename", name: script.name })}
        >
          Rename…
        </button>
        <button type="button" className="textAction" disabled={script.busy} onClick={() => script.ask({ kind: "saveAs" })}>
          Save as…
        </button>
        <button type="button" className="textAction" disabled={script.busy} onClick={() => script.ask({ kind: "delete" })}>
          Delete
        </button>

        <button
          type="button"
          className={`button${script.dirty ? " button--pending" : " button--primary"}`}
          onClick={script.save}
          disabled={script.busy || !script.dirty}
          title={`Keep it in your library (${keyLabel(keys.save)})`}
        >
          Save <kbd>{keyLabel(keys.save)}</kbd>
        </button>
        {expand}
      </header>

      <div className="scriptPane__code">
        <LuaEditor
          key={script.revision}
          value={script.source}
          error={script.syntax}
          values={values}
          autoFocus={autoFocus}
          onChange={script.setSource}
          shortcuts={{ save: script.save }}
        />
      </div>

      {trouble ? (
        <pre className="problem problem--bar">{trouble}</pre>
      ) : (
        <p className="scriptPane__foot" title={script.directory}>
          {script.note ||
            (script.usage > 0
              ? `Saving rebuilds the ${script.usage} node${script.usage === 1 ? "" : "s"} in this patch that ${script.usage === 1 ? "is" : "are"} this script -- and every other patch that uses it.`
              : `A script of yours, in ${script.directory || "your library"}.`)}
        </p>
      )}
    </div>
  );
}
