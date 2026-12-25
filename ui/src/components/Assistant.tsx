import { memo, useEffect, useMemo, useRef, useState } from "react";

import * as ai from "../ai";
import type { AiChat, AiProposal, ScopeKey } from "../ai";
import { useAiChat } from "../useAiChat";
import { subscribeToMarkedCode } from "./CodeEditor";
import { Markdown } from "./Markdown";

/**
 * The assistant panel.
 *
 * A view onto a conversation the plugin owns, which is what lets a turn outlive this
 * window: everything here is drawn from what `getAiChat` answers, and tokens arrive as
 * whole conversations through the `aiChanged` event rather than as deltas this has to
 * stitch together. Close the plugin mid-answer, open it again, and the answer is there.
 *
 * Nothing in here applies anything. A proposal is a card with two buttons, and accepting
 * it is a call to the plugin that goes through the same door a person's own edit goes
 * through. A proposed *script* is read in the script editor,
 * as a diff over the code, rather than here: the card says where it is and can take you
 * there, and its diff is folded away for when there is no editor to take you to.
 */

interface Props {
  /** Where the conversation is. Derived from what is on screen, and switchable -- never
      silently guessed, because acting on the wrong one is the worst this can do. */
  scope: ScopeKey;
  /** The scopes worth offering here: the patch, and the script being looked at. */
  available: { scope: ScopeKey; label: string }[];
  onScope: (scope: ScopeKey) => void;
  onOpenSettings: () => void;
  /** Which proposal the script editor is showing right now, as `scope|id`, if any. */
  reviewing?: string;
  /** Opens a proposed script in the editor, where it is read as a diff. Absent where
      there is nothing to open it in; `canReview` says which proposals it can open. */
  onReview?: (scope: ScopeKey, proposal: AiProposal) => void;
  canReview?: (proposal: AiProposal) => boolean;
}

//==============================================================================
function DiffView({ before, after }: { before: string; after: string }) {
  // Memoised because this panel is inside an editor that re-renders whenever MIDI
  // arrives -- five times a second while somebody plays -- and the diff is a quadratic
  // walk over two whole scripts. Measured: 1.8 ms for 160 lines, 30 ms for 800, per
  // card, per render. Two cards and a long script is a core.
  const lines = useMemo(() => ai.collapseDiff(ai.diffLines(before, after)), [before, after]);

  return (
    <div className="diff">
      {lines.map((line, index) => (
        <div key={index} className={`diff__line diff__line--${line.kind}`}>
          <span className="diff__mark">
            {line.kind === "added" ? "+" : line.kind === "removed" ? "−" : " "}
          </span>
          <span className="diff__text">{line.text}</span>
        </div>
      ))}
    </div>
  );
}

function ProposalCard({
  proposal,
  scope,
  onChat,
  inEditor,
  onReview,
}: {
  proposal: AiProposal;
  scope: ScopeKey;
  onChat: (chat: AiChat) => void;
  /** The script editor is showing this one now. */
  inEditor: boolean;
  /** Set when there is an editor this one can be opened in. */
  onReview?: () => void;
}) {
  // Folded, both kinds. A patch's sentences are the whole story; a script's diff is read
  // in the editor, and is here only for when there is no editor to read it in.
  const [open, setOpen] = useState(false);
  const settled = proposal.accepted || proposal.discarded;

  return (
    <article className={`proposal${settled ? " proposal--settled" : ""}`}>
      <header className="proposal__head">
        <strong>
          {proposal.kind === "patch" ? "A change to the patch" : `A new script for ${proposal.target}`}
        </strong>

        {proposal.kind === "script" && !onReview && !inEditor && (
          <button type="button" className="linkButton" onClick={() => setOpen(!open)}>
            {open ? "Hide the diff" : "Show the diff"}
          </button>
        )}
      </header>

      {/* Where the diff is, while there is still something to decide. */}
      {!settled && inEditor && <p className="proposal__where">← in the editor, as a diff</p>}

      {/* Written by the plugin out of the two versions rather than by the model, so it
          cannot misdescribe what it is about to do. */}
      <ul className="proposal__summary">
        {proposal.summary.split("\n").map((line, index) => (
          <li key={index}>{line}</li>
        ))}
      </ul>

      {open && proposal.kind === "script" && (
        <DiffView before={proposal.previousSource} after={proposal.source} />
      )}

      <footer className="proposal__actions">
        {!settled && onReview && !inEditor && (
          <button type="button" className="button" onClick={onReview}>
            Review in the editor
          </button>
        )}

        {!settled && (
          <>
            <button
              type="button"
              className="button"
              onClick={() => void ai.accept(scope, proposal.id).then(onChat)}
            >
              Accept
            </button>
            <button
              type="button"
              className="linkButton"
              onClick={() => void ai.discard(scope, proposal.id).then(onChat)}
            >
              Discard
            </button>
          </>
        )}

        {proposal.accepted && !proposal.undone && <span className="proposal__state">Applied.</span>}
        {proposal.undone && <span className="proposal__state">Applied, then put back.</span>}
        {proposal.discarded && <span className="proposal__state">Discarded.</span>}

        {/* One level, offered once. Not a general undo stack, and it does not pretend
            to be one -- but it is why an assistant may touch a patch that has none. */}
        {proposal.canUndo && (
          <button
            type="button"
            className="linkButton"
            onClick={() => void ai.undo(scope, proposal.id).then(onChat)}
          >
            Undo this change
          </button>
        )}
      </footer>
    </article>
  );
}

//==============================================================================
/** What the model did between saying things. Worth showing -- a local model can spend a
    minute reading an example -- and not worth showing in full. */
function ToolLine({ name, argumentsJson }: { name: string; argumentsJson: string }) {
  const detail = (() => {
    try {
      const parsed = JSON.parse(argumentsJson) as Record<string, unknown>;
      const first = parsed.name ?? parsed.target ?? "";
      return typeof first === "string" && first.length > 0 ? ` ${first}` : "";
    } catch {
      return "";
    }
  })();

  return (
    <div className="chat__tool">
      <span className="chat__toolName">{name}</span>
      {detail}
    </div>
  );
}

/** A reasoning model's working, folded away. Worth having on screen -- it is the only
    thing that explains a turn that thought for half a minute and then said nothing --
    and never worth mistaking for the answer, so it does not look like one. */
function Thinking({ text, live }: { text: string; live?: boolean }) {
  const [open, setOpen] = useState(false);

  if (text.trim().length === 0) return null;

  return (
    <div className="thinking">
      <button type="button" className="linkButton thinking__toggle" onClick={() => setOpen(!open)}>
        {live ? "thinking…" : open ? "hide what it was thinking" : "what it was thinking"}
      </button>

      {(open || live) && (
        <pre className={`thinking__text${live ? " thinking__text--live" : ""}`}>{text}</pre>
      )}
    </div>
  );
}

//==============================================================================
function AssistantPanel({
  scope, available, onScope, onOpenSettings, reviewing, onReview, canReview,
}: Props) {
  const [chat, setChat] = useAiChat(scope);
  const [draft, setDraft] = useState("");
  const [selection, setSelection] = useState("");
  const [useSelection, setUseSelection] = useState(true);

  const log = useRef<HTMLDivElement>(null);

  useEffect(() => subscribeToMarkedCode(setSelection), []);

  // Only while the answer is at the bottom: scrolling up to read something and being
  // dragged back down by the next token is worse than missing a line.
  useEffect(() => {
    const element = log.current;

    if (element === null) return;

    const atBottom = element.scrollHeight - element.scrollTop - element.clientHeight < 80;

    if (atBottom) element.scrollTop = element.scrollHeight;
  }, [chat.messages.length, chat.partial]);

  const marked = ai.isScriptScope(scope) && useSelection ? selection : "";
  const markedLines = marked.length === 0 ? 0 : marked.split("\n").length;

  const submit = () => {
    if (draft.trim().length === 0 || chat.running) return;

    void ai.send(scope, draft, marked).then(setChat);
    setDraft("");
  };

  const card = (proposal: AiProposal, key: string | number) => (
    <ProposalCard
      key={key}
      proposal={proposal}
      scope={scope}
      onChat={setChat}
      inEditor={reviewing === `${scope}|${proposal.id}`}
      onReview={
        proposal.kind === "script" && onReview && canReview?.(proposal)
          ? () => onReview(scope, proposal)
          : undefined
      }
    />
  );

  // What is still waiting for a decision. The newest is held above the message box, so
  // that deciding never means scrolling back to find the card -- the conversation goes
  // on under it, and the decision stays where the typing is.
  const waiting = chat.proposals.filter(ai.isOpen);
  const latest = waiting[waiting.length - 1];

  // Nothing on offer. It means one thing: the patch is not the assistant's to see, and
  // what is on screen is not a script either. Saying so beats opening a conversation
  // about the patch, which is the setting being off.
  if (available.length === 0) {
    return (
      <section className="assistant">
        <div className="assistant__empty">
          <p>
            Select a script node, or open one from your library, to talk about it. The
            assistant is not set to see the whole patch.
          </p>
          <button type="button" className="linkButton" onClick={onOpenSettings}>
            Assistant settings
          </button>
        </div>
      </section>
    );
  }

  return (
    <section className="assistant">
      <header className="assistant__head">
        {available.length > 1 ? (
          <select
            className="assistant__scope"
            value={scope}
            onChange={(event) => onScope(event.target.value)}
            title="What this conversation is about"
          >
            {available.map((entry) => (
              <option key={entry.scope} value={entry.scope}>
                {entry.label}
              </option>
            ))}
          </select>
        ) : (
          <span className="assistant__scope assistant__scope--fixed">
            {available[0]?.label ?? ai.scopeLabel(scope)}
          </span>
        )}

        <span className="assistant__spacer" />

        {chat.messages.length > 0 && (
          <button
            type="button"
            className="linkButton"
            onClick={() => void ai.clear(scope).then(setChat)}
            title="Forget this conversation. What it changed stays changed."
          >
            Clear
          </button>
        )}

        <button type="button" className="linkButton" onClick={onOpenSettings}>
          Settings
        </button>
      </header>

      <div className="chat" ref={log}>
        {chat.messages.length === 0 && !chat.running && (
          <p className="hint">
            {ai.isScriptScope(scope)
              ? "Say what the script should do. Mark part of it first to work on that part."
              : "Say what the patch should do. Nothing is applied until you accept it."}
          </p>
        )}

        {chat.messages.map((message, index) => {
          if (message.role === "tool") {
            const proposal = chat.proposals.find((entry) => entry.id === message.proposalId);

            if (proposal) return card(proposal, index);

            // A tool that was refused says why, and that has to be on screen. Drawing
            // nothing leaves a tool name followed by silence, which is indistinguishable
            // from the assistant having quietly given up.
            if (message.text.startsWith("error:")) {
              return (
                <div key={index} className="chat__toolError">
                  <span className="chat__toolName">{message.toolName}</span>{" "}
                  {message.text.replace(/^error:\s*/, "")}
                </div>
              );
            }

            return null;
          }

          if (message.role === "assistant" && message.text.trim().length === 0) {
            if (message.toolCalls.length === 0 && message.reasoning.trim().length === 0) {
              return null;
            }

            return (
              <div key={index}>
                <Thinking text={message.reasoning} />
                {message.toolCalls.map((call, at) => (
                  <ToolLine key={at} name={call.name} argumentsJson={call.arguments} />
                ))}
              </div>
            );
          }

          return (
            <div key={index} className={`chat__turn chat__turn--${message.role}`}>
              {message.selection.length > 0 && (
                <pre className="chat__selection">{message.selection}</pre>
              )}

              <Thinking text={message.reasoning} />

              {/* A model writes prose in Markdown whether or not anybody asked it to, so
                  its side of the conversation is read as Markdown. The question stays the
                  characters that were typed: nobody wants the thing they wrote reformatted
                  under them, and a script pasted into a question would be eaten by it. */}
              {message.role === "assistant" ? (
                <Markdown text={message.text} />
              ) : (
                <div className="chat__text">{message.text}</div>
              )}

              {message.toolCalls.map((call, at) => (
                <ToolLine key={at} name={call.name} argumentsJson={call.arguments} />
              ))}

              {/* A proposal made without a tool call -- the fenced-block fallback for a
                  model that cannot call tools -- hangs off the message that carried it. */}
              {message.proposalId.length > 0 &&
                chat.proposals
                  .filter((entry) => entry.id === message.proposalId)
                  .map((entry) => card(entry, entry.id))}
            </div>
          );
        })}

        {chat.running && chat.partialReasoning.length > 0 && chat.partial.length === 0 && (
          <Thinking text={chat.partialReasoning} live />
        )}

        {/* Half-written Markdown, five times a second: an unclosed `**` or a fence with no
            end is the ordinary case here, and the parser is built to hand those back as
            the text they are rather than swallow the rest of the answer. */}
        {chat.partial.length > 0 && (
          <div className="chat__turn chat__turn--assistant">
            <Markdown text={chat.partial} />
          </div>
        )}

        {chat.running && chat.partial.length === 0 && chat.partialReasoning.length === 0 && (
          <div className="chat__activity">{chat.activity || "thinking"}…</div>
        )}

        {chat.error.length > 0 && <div className="chat__error">{chat.error}</div>}
      </div>

      {latest && (
        <div className="assistant__waiting">
          <span className="assistant__waitingWhat">
            {waiting.length > 1 ? `${waiting.length} proposals open` : "A proposal is open"}
            {reviewing === `${scope}|${latest.id}` && " · in the editor"}
          </span>

          {latest.kind === "script" &&
            onReview &&
            reviewing !== `${scope}|${latest.id}` &&
            canReview?.(latest) && (
              <button type="button" className="linkButton" onClick={() => onReview(scope, latest)}>
                Review
              </button>
            )}

          <button
            type="button"
            className="linkButton"
            onClick={() => void ai.discard(scope, latest.id).then(setChat)}
          >
            Discard
          </button>
          <button
            type="button"
            className="button"
            onClick={() => void ai.accept(scope, latest.id).then(setChat)}
          >
            Accept
          </button>
        </div>
      )}

      <div className="assistant__compose">
        {markedLines > 0 && (
          <div className="assistant__marked">
            <span>
              working on the {markedLines} line{markedLines === 1 ? "" : "s"} you marked
            </span>
            <button
              type="button"
              className="linkButton"
              onClick={() => setUseSelection(false)}
              title="Ask about the whole script instead"
            >
              ✕
            </button>
          </div>
        )}

        <textarea
          className="assistant__input"
          value={draft}
          rows={3}
          placeholder={chat.busy ? "the assistant is answering somewhere else" : "What would you like?"}
          onChange={(event) => {
            setDraft(event.target.value);
            // A new question is about whatever is marked now, including nothing.
            setUseSelection(true);
          }}
          onKeyDown={(event) => {
            if (event.key === "Enter" && !event.shiftKey) {
              event.preventDefault();
              submit();
            }
          }}
        />

        <div className="assistant__foot">
          <span className="assistant__where" title={chat.endpoint}>
            {/* Where this is going, said where the typing happens rather than in a
                settings panel somebody visited once. */}
            <span className={chat.local ? "badge badge--local" : "badge"}>
              {chat.local ? "on this machine" : "over the internet"}
            </span>
            {chat.model && <span className="assistant__model">{chat.model}</span>}
          </span>

          {chat.completionTokens > 0 && (
            <span className="assistant__cost">
              {chat.promptTokens + chat.completionTokens} tokens
              {chat.elapsedMs > 0 && ` · ${(chat.elapsedMs / 1000).toFixed(1)}s`}
            </span>
          )}

          {chat.running ? (
            <button type="button" className="button" onClick={() => void ai.cancel()}>
              Stop
            </button>
          ) : (
            <button
              type="button"
              className="button"
              onClick={submit}
              disabled={draft.trim().length === 0 || chat.busy}
            >
              Send
            </button>
          )}
        </div>
      </div>
    </section>
  );
}

/**
 * Nothing here depends on MIDI, on the macros, or on anything else the status poll
 * brings in five times a second -- so it should not be redrawn for any of it. The props
 * are memoised where they are passed in, which is what makes this bite.
 */
export const Assistant = memo(AssistantPanel);
