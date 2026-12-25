import { useMemo, useState, type KeyboardEvent } from "react";

import * as ai from "../ai";
import type { AiProposal } from "../ai";
import { ReviewEditor } from "./CodeEditor";

/** Written the way the platform writes it, since it is a reminder rather than a label. */
const acceptShortcut = /Mac|iP(hone|ad)/.test(navigator.userAgent) ? "⌘↵" : "Ctrl+↵";

interface Props {
  proposal: AiProposal;
  /** What the editor holds now. The diff is from this, because this is what accepting
      replaces -- whatever the script was when the offer was made. */
  current: string;
  /** What went wrong with the last Accept, if it did. */
  error: string;
  onAccept: () => void;
  onDiscard: () => void;
  /** Back to the code with the offer still open: the chat keeps it, and can bring it
      back here. */
  onLater: () => void;
}

/**
 * A script the assistant offered, shown where the script is.
 *
 * It stands in the editor's place rather than in the chat, because the editor is the big
 * surface and it already shows this script: a diff in the chat column is the same text
 * again, a third of the width, wrapped, with the decision at the bottom of it. Here the
 * decision is a bar that stays at the top while the diff scrolls under it.
 *
 * This is the one surface that opens automatically (as the direct response to what the
 * user just asked), and it must not steal keyboard focus when it does. Accepting is
 * deliberately all-or-nothing rather than per-hunk, so every accepted text flows through
 * `acceptAiProposal` without synthesising a third version.
 */
export function ProposalReview({ proposal, current, error, onAccept, onDiscard, onLater }: Props) {
  // Quadratic in the length of the script, so worked out once per offer rather than on
  // every render -- this sits in an editor that redraws whenever MIDI arrives.
  const lines = useMemo(() => ai.diffLines(current, proposal.source), [current, proposal.source]);
  const changes = useMemo(() => ai.diffChanges(lines), [lines]);
  const [at, setAt] = useState(0);

  // The conversation's error is whatever went wrong last, which may be the model rather
  // than the accept. Only shown here once Accept has been pressed and has something to
  // answer for.
  const [tried, setTried] = useState(false);

  const accept = () => {
    setTried(true);
    onAccept();
  };

  // Typed since it was offered: accepting replaces that typing too, and it is the one
  // thing this can cost that the diff alone would not say out loud.
  const typedSince = current !== proposal.previousSource;

  const step = (by: number) => {
    if (changes.length === 0) return;
    setAt((current) => (current + by + changes.length) % changes.length);
  };

  // The keys mean something only while this has the keyboard -- an offer arriving while
  // somebody is typing a question must not take Escape or Enter away from them.
  const keys = (event: KeyboardEvent) => {
    if (event.key === "Enter" && (event.metaKey || event.ctrlKey)) {
      event.preventDefault();
      accept();
    } else if (event.key === "Escape") {
      // Before the big editor's own Escape, which would leave the script altogether.
      event.preventDefault();
      onLater();
    }
  };

  return (
    <div className="review" onKeyDown={keys}>
      <div className="review__bar" role="toolbar" aria-label="The assistant's proposal">
        <span className="review__what">
          <strong>Proposed by the assistant</strong>
          {" · "}
          {changes.length === 0
            ? "no changes"
            : `${changes.length} change${changes.length === 1 ? "" : "s"}`}
        </span>

        {changes.length > 1 && (
          <span className="review__step">
            <button type="button" className="linkButton" onClick={() => step(-1)} title="Previous change">
              ‹
            </button>
            {at + 1}/{changes.length}
            <button type="button" className="linkButton" onClick={() => step(1)} title="Next change">
              ›
            </button>
          </span>
        )}

        <span className="review__spacer" />

        <button
          type="button"
          className="linkButton"
          onClick={onLater}
          title="Back to the code. The proposal stays open in the chat. (Esc)"
        >
          Later
        </button>
        <button type="button" className="button button--quiet" onClick={onDiscard}>
          Discard
        </button>
        <button type="button" className="button" onClick={accept}>
          Accept
          <span className="button__key">{acceptShortcut}</span>
        </button>
      </div>

      {typedSince && (
        <p className="review__note">
          The script has changed since this was proposed. The diff is against what is in the
          editor now, so accepting also replaces what was typed since.
        </p>
      )}

      <ReviewEditor source={proposal.source} lines={lines} change={at} />

      {tried && error && <pre className="errorBox errorBox--tight">{error}</pre>}

      <p className="hint hint--small review__foot">{proposal.summary.split("\n").join(" · ")}</p>
    </div>
  );
}
