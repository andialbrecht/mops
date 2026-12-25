/**
 * Everything the editor can be asked to do, by name.
 *
 * The command palette is the one place every action is reachable from, whatever is open:
 * a dock that is shut, a panel that is not drawn, a key the host swallowed -- the name
 * still works. Adding a node is the same list with node types in it, which is why the
 * two are one finder rather than two.
 */

export interface Command {
  id: string;
  label: string;
  /** Said quietly beside the label: a node type's category, a command's key. */
  detail?: string;
  /** Where the list groups it. Groups keep the order they first appear in. */
  group: string;
  /** Other words it answers to, which are not shown. */
  keywords?: string;
  run: () => void;
}

/**
 * How well `query` names `text`: lower is better, null is not at all.
 *
 * A word that starts with the query beats one that merely contains it, and both beat the
 * letters being there in order with gaps -- which is still worth offering, because `vcc`
 * meaning *Velocity to CC* is exactly how people type into these.
 */
export function matchScore(text: string, query: string): number | null {
  const haystack = text.toLowerCase();
  const needle = query.trim().toLowerCase();

  if (!needle) return 0;

  if (haystack.startsWith(needle)) return 0;

  const wordStart = haystack.split(/[\s·./_-]+/).some((word) => word.startsWith(needle));
  if (wordStart) return 1;

  if (haystack.includes(needle)) return 2;

  let at = 0;

  for (const letter of needle) {
    if (letter === " ") continue;

    at = haystack.indexOf(letter, at);
    if (at < 0) return null;
    at += 1;
  }

  return 3;
}

/** The commands that answer `query`, best first; ties keep the order they were given in,
    which is the order of the groups. An empty query is everything, as given. */
export function findCommands(commands: Command[], query: string): Command[] {
  if (!query.trim()) return commands;

  return commands
    .map((command, index) => {
      const scores = [command.label, command.keywords ?? "", command.group]
        .map((text, which) => {
          const score = matchScore(text, query);
          // The label is what is read; a match elsewhere is a reason, not the reason.
          return score === null ? null : score + (which === 0 ? 0 : 4);
        })
        .filter((score): score is number => score !== null);

      return { command, index, score: scores.length ? Math.min(...scores) : null };
    })
    .filter((entry) => entry.score !== null)
    .sort((a, b) => a.score! - b.score! || a.index - b.index)
    .map((entry) => entry.command);
}
