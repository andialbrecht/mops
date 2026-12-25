/**
 * The assistant, from the UI's side.
 *
 * Everything here is a view onto state the plugin owns: a turn belongs to the processor
 * and carries on whether or not this window is open, so the panel asks for the
 * conversation and draws it rather than holding one of its own. Closing the plugin
 * mid-answer and opening it again shows the finished answer.
 *
 * The key is never in here, in either direction. `AiConfig` says whether one is
 * configured and where it came from; setting one is a separate argument that is only
 * ever written.
 */

import * as backend from "./backend";

export type ScopeKey = string;

export interface AiConfig {
  endpoint: string;
  model: string;
  temperature: number;
  maxTokens: number;
  contextTokens: number;
  tools: boolean;
  streaming: boolean;
  patchScope: boolean;
  keyFile: string;
  keyEnv: string;
  /** Read-only, all four: what the plugin says about a key it will not hand over. */
  keySource: string;
  hasKey: boolean;
  local: boolean;
  configured: boolean;
  keyPath: string;
  skillsPath: string;
  chatsPath: string;
}

export interface AiToolCall {
  name: string;
  arguments: string;
}

export interface AiMessage {
  role: "user" | "assistant" | "tool";
  text: string;
  /** A reasoning model's working. Not the answer, and shown as not-the-answer. */
  reasoning: string;
  selection: string;
  toolName: string;
  proposalId: string;
  toolCalls: AiToolCall[];
}

export interface AiProposal {
  id: string;
  kind: "script" | "patch";
  target: string;
  summary: string;
  source: string;
  previousSource: string;
  accepted: boolean;
  discarded: boolean;
  undone: boolean;
  canUndo: boolean;
}

export interface AiChat {
  id: string;
  scope: ScopeKey;
  messages: AiMessage[];
  proposals: AiProposal[];
  running: boolean;
  partial: string;
  partialReasoning: string;
  activity: string;
  error: string;
  promptTokens: number;
  completionTokens: number;
  elapsedMs: number;
  endpoint: string;
  model: string;
  local: boolean;
  /** A turn is running, and it is not this conversation's. One at a time. */
  busy: boolean;
}

export interface AiChatSummary {
  id: string;
  scope: string;
  bytes: number;
  modified: string;
  messages: number;
}

/** Mirrors `mops::ai::Scope::key()`, which is the only place these strings are made
    sense of. Kept as one-liners rather than as a class: they are two field names. */
export const patchScope = (): ScopeKey => "patch";
export const nodeScope = (nodeId: string): ScopeKey => `node:${nodeId}`;
export const libraryScope = (type: string): ScopeKey => `script:${type}`;

export { isLocalEndpoint } from "./aiEndpoint";

export function scopeLabel(scope: ScopeKey): string {
  if (scope.startsWith("node:")) return scope.slice(5);
  if (scope.startsWith("script:")) return scope.slice(7);
  return "the patch";
}

export function isScriptScope(scope: ScopeKey): boolean {
  return scope.startsWith("node:") || scope.startsWith("script:");
}

//==============================================================================
export const emptyChat = (scope: ScopeKey): AiChat => ({
  id: "",
  scope,
  messages: [],
  proposals: [],
  running: false,
  partial: "",
  partialReasoning: "",
  activity: "",
  error: "",
  promptTokens: 0,
  completionTokens: 0,
  elapsedMs: 0,
  endpoint: "",
  model: "",
  local: false,
  busy: false,
});

//==============================================================================
/**
 * A unified diff, line by line.
 *
 * Small on purpose. What it has to be good at is a script somebody is about to accept
 * into their patch -- a few hundred lines at the very most -- and being read at a
 * glance beside the sentence the engine wrote about the same change.
 */
export interface DiffLine {
  kind: "same" | "added" | "removed";
  text: string;
}

export function diffLines(before: string, after: string): DiffLine[] {
  const a = before.length === 0 ? [] : before.split("\n");
  const b = after.split("\n");

  // Longest common subsequence. Quadratic, which for the sizes above is nothing, and
  // the alternative is a dependency for one screen.
  const lengths: number[][] = Array.from({ length: a.length + 1 }, () =>
    new Array<number>(b.length + 1).fill(0),
  );

  for (let i = a.length - 1; i >= 0; i -= 1) {
    for (let j = b.length - 1; j >= 0; j -= 1) {
      lengths[i][j] =
        a[i] === b[j] ? lengths[i + 1][j + 1] + 1 : Math.max(lengths[i + 1][j], lengths[i][j + 1]);
    }
  }

  const result: DiffLine[] = [];
  let i = 0;
  let j = 0;

  while (i < a.length && j < b.length) {
    if (a[i] === b[j]) {
      result.push({ kind: "same", text: a[i] });
      i += 1;
      j += 1;
    } else if (lengths[i + 1][j] >= lengths[i][j + 1]) {
      result.push({ kind: "removed", text: a[i] });
      i += 1;
    } else {
      result.push({ kind: "added", text: b[j] });
      j += 1;
    }
  }

  while (i < a.length) result.push({ kind: "removed", text: a[i++] });
  while (j < b.length) result.push({ kind: "added", text: b[j++] });

  return result;
}

/** Unchanged stretches in the middle of a long script are not what anybody is reading.
    Three lines of context either side of every change, and a marker for the rest. */
export function collapseDiff(lines: DiffLine[], context = 3): (DiffLine | { kind: "gap"; text: string })[] {
  const interesting = lines.map((line) => line.kind !== "same");
  const keep = lines.map((_, index) =>
    interesting.slice(Math.max(0, index - context), index + context + 1).some(Boolean),
  );

  const result: (DiffLine | { kind: "gap"; text: string })[] = [];
  let skipped = 0;

  lines.forEach((line, index) => {
    if (keep[index]) {
      if (skipped > 0) {
        result.push({ kind: "gap", text: `… ${skipped} unchanged line${skipped === 1 ? "" : "s"}` });
        skipped = 0;
      }

      result.push(line);
      return;
    }

    skipped += 1;
  });

  if (skipped > 0) {
    result.push({ kind: "gap", text: `… ${skipped} unchanged line${skipped === 1 ? "" : "s"}` });
  }

  return result;
}

/** Where each change starts: the index, in `lines`, of the first line of every run of
    added or removed lines. Its length is how many changes there are to step through. */
export function diffChanges(lines: DiffLine[]): number[] {
  const starts: number[] = [];

  lines.forEach((line, index) => {
    if (line.kind !== "same" && (index === 0 || lines[index - 1].kind === "same")) starts.push(index);
  });

  return starts;
}

//==============================================================================
/** Neither accepted nor discarded: still waiting for somebody to decide. */
export const isOpen = (proposal: AiProposal) => !proposal.accepted && !proposal.discarded;

/**
 * The script proposal the editor should show for `target` -- a node id, or the type of a
 * script of the user's -- if a conversation has one: the newest still open, leaving out
 * any the person has put aside for now. Newest, because a model asked again offers again,
 * and the one before is the one it has just been told was not it.
 */
export function openScriptProposal(
  chat: AiChat,
  target: string,
  setAside: (proposal: AiProposal) => boolean = () => false,
): AiProposal | null {
  for (let index = chat.proposals.length - 1; index >= 0; index -= 1) {
    const proposal = chat.proposals[index];

    if (proposal.kind === "script" && proposal.target === target && isOpen(proposal) && !setAside(proposal))
      return proposal;
  }

  return null;
}

//==============================================================================
export const getConfig = () => backend.getAiConfig();
export const setConfig = (config: Partial<AiConfig>, key: string, keyProvided: boolean) =>
  backend.setAiConfig(config, key, keyProvided);

export const getChat = (scope: ScopeKey) => backend.getAiChat(scope);
export const send = (scope: ScopeKey, text: string, selection: string) =>
  backend.sendAiMessage(scope, text, selection);
export const cancel = () => backend.cancelAiTurn();
export const clear = (scope: ScopeKey) => backend.clearAiChat(scope);

export const accept = (scope: ScopeKey, id: string) => backend.acceptAiProposal(scope, id);
export const discard = (scope: ScopeKey, id: string) => backend.discardAiProposal(scope, id);
export const undo = (scope: ScopeKey, id: string) => backend.undoAiProposal(scope, id);

export const listChats = () => backend.listAiChats();
export const deleteChat = (id: string) => backend.deleteAiChat(id);

export const onChanged = (handler: (chat: AiChat) => void) => backend.onAiChanged(handler);
