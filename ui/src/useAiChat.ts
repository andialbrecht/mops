import { useEffect, useRef, useState } from "react";

import * as ai from "./ai";
import type { AiChat, ScopeKey } from "./ai";

/**
 * One conversation, as the plugin has it now.
 *
 * Asked for whenever the scope changes, and replaced whole by every `aiChanged` event for
 * that scope -- tokens arrive as whole conversations, never as deltas to stitch together.
 * More than one place may read the same conversation: the chat draws it, and the script
 * editor reads it for an offer to show as a diff. Each keeps its own copy; the plugin is
 * the one that is right.
 *
 * An empty scope is no conversation, and stays the empty one.
 */
export function useAiChat(scope: ScopeKey): [AiChat, (chat: AiChat) => void] {
  const [chat, setChat] = useState<AiChat>(() => ai.emptyChat(scope));

  const scopeRef = useRef(scope);
  scopeRef.current = scope;

  useEffect(() => {
    if (scope.length === 0) {
      setChat(ai.emptyChat(scope));
      return;
    }

    let current = true;

    void ai.getChat(scope).then((answer) => {
      if (current) setChat(answer);
    });

    return () => {
      current = false;
    };
  }, [scope]);

  // An event for a scope that is not this one is not this one's -- the turn is still
  // running, and looking at it again will show it.
  useEffect(
    () =>
      ai.onChanged((answer) => {
        if (scopeRef.current.length > 0 && answer.scope === scopeRef.current) setChat(answer);
      }),
    [],
  );

  // A reply to something asked from here is the conversation too, and only if it is
  // still the one on screen: an answer about the last scope must not land on this one.
  const accept = (answer: AiChat) => {
    if (answer.scope === scopeRef.current) setChat(answer);
  };

  return [chat, accept];
}
