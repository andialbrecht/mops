/**
 * Markdown, as much of it as an answer contains.
 *
 * Models write prose in Markdown whether or not anybody asked them to -- headings,
 * bullets, `code`, fenced blocks -- and an assistant panel that prints the asterisks is
 * showing the reader the model's punctuation instead of the model's answer. So the panel
 * parses it. This is that parser: text in, a tree of blocks out, and no DOM anywhere near
 * it, which is what makes it testable and what keeps `Markdown.tsx` a hundred lines of
 * switch statement.
 *
 * It is not CommonMark and does not try to be. It is the subset a language model
 * actually emits in a chat turn, written by hand because the editor is zipped into the
 * plugin binary and a Markdown library is a quarter of a megabyte to render bullet
 * points. What it covers: headings, paragraphs, bullet and numbered lists nested to any
 * depth, fenced code, quotes, rules, tables, and inline emphasis, code, strikethrough
 * and links. What it does not: HTML, reference links, footnotes, setext headings.
 * Anything it does not recognise stays on screen as the text it was, which is the whole
 * safety property here -- the worst this can do is what the panel already did.
 *
 * Two rules earn their keep in this codebase in particular:
 *
 *   - Text never disappears. Every branch that fails to match falls through to
 *     "it is a character, keep it", so an unclosed `**` is two asterisks rather than the
 *     rest of the answer swallowed. That matters most while a turn is streaming, where
 *     every prefix of the answer is parsed in turn and almost all of them are broken
 *     Markdown.
 *   - `_` only opens emphasis at a word boundary. Half of what the assistant writes here
 *     is about `note_at` and `note_vel`, and a parser that reads those as italics is
 *     worse than no parser at all.
 */

export type MarkdownInline =
  | { kind: "text"; text: string }
  | { kind: "code"; text: string }
  | { kind: "emphasis"; children: MarkdownInline[] }
  | { kind: "strong"; children: MarkdownInline[] }
  | { kind: "strike"; children: MarkdownInline[] }
  | { kind: "link"; href: string; children: MarkdownInline[] }
  | { kind: "break" };

export type MarkdownAlign = "left" | "center" | "right";

export type MarkdownBlock =
  | { kind: "paragraph"; content: MarkdownInline[] }
  | { kind: "heading"; level: number; content: MarkdownInline[] }
  | { kind: "code"; language: string; text: string }
  | { kind: "quote"; blocks: MarkdownBlock[] }
  | { kind: "list"; ordered: boolean; start: number; items: MarkdownBlock[][] }
  | { kind: "table"; head: MarkdownInline[][]; rows: MarkdownInline[][][]; align: (MarkdownAlign | null)[] }
  | { kind: "rule" };

//==============================================================================
const FENCE = /^ {0,3}(```+|~~~+)[ \t]*([^`]*)$/;
const HEADING = /^ {0,3}(#{1,6})(?:[ \t]+(.*))?$/;
const RULE = /^ {0,3}([-*_])[ \t]*(?:\1[ \t]*){2,}$/;
const QUOTE = /^ {0,3}> ?(.*)$/;
const ITEM = /^( *)(?:([-*+])|(\d{1,9})[.)])(?:[ \t]+(.*)|)$/;
const DELIMITER_ROW = /^ {0,3}\|?[ \t]*:?-+:?[ \t]*(\|[ \t]*:?-+:?[ \t]*)*\|?$/;

/** Tabs, once, up front: everything below counts leading spaces to find nesting. */
export function parseMarkdown(source: string): MarkdownBlock[] {
  const lines = source
    .replace(/\r\n?/g, "\n")
    .split("\n")
    .map((line) => line.replace(/\t/g, "    "));

  return parseBlocks(lines);
}

function leadingSpaces(line: string): number {
  return line.length - line.trimStart().length;
}

/** A line that starts something of its own, and so ends whatever came before it. */
function startsBlock(line: string): boolean {
  return FENCE.test(line) || HEADING.test(line) || RULE.test(line) || QUOTE.test(line) || ITEM.test(line);
}

function parseBlocks(lines: string[]): MarkdownBlock[] {
  const blocks: MarkdownBlock[] = [];
  let at = 0;

  while (at < lines.length) {
    const line = lines[at];

    if (line.trim().length === 0) {
      at++;
      continue;
    }

    const fence = FENCE.exec(line);

    if (fence) {
      const closing = new RegExp(`^ {0,3}${fence[1][0] === "~" ? "~" : "`"}{${fence[1].length},}[ \\t]*$`);
      const body: string[] = [];

      at++;

      while (at < lines.length && !closing.test(lines[at])) {
        body.push(lines[at]);
        at++;
      }

      // Missing while the answer is still arriving, and the block is drawn anyway: a
      // half-written script is the thing the reader is watching for.
      if (at < lines.length) at++;

      blocks.push({ kind: "code", language: fence[2].trim(), text: body.join("\n") });
      continue;
    }

    if (RULE.test(line)) {
      blocks.push({ kind: "rule" });
      at++;
      continue;
    }

    const heading = HEADING.exec(line);

    if (heading) {
      const text = (heading[2] ?? "").replace(/[ \t]+#+[ \t]*$/, "");
      blocks.push({ kind: "heading", level: heading[1].length, content: parseInline(text) });
      at++;
      continue;
    }

    if (QUOTE.test(line)) {
      const body: string[] = [];

      while (at < lines.length) {
        const quoted = QUOTE.exec(lines[at]);

        if (quoted) body.push(quoted[1]);
        // A quote carries on over a line that forgot its `>`, the way it does everywhere
        // else, but not over a blank one and not over something that starts a block.
        else if (body.length > 0 && lines[at].trim().length > 0 && !startsBlock(lines[at])) body.push(lines[at]);
        else break;

        at++;
      }

      blocks.push({ kind: "quote", blocks: parseBlocks(body) });
      continue;
    }

    const table = parseTable(lines, at);

    if (table) {
      blocks.push(table.block);
      at = table.next;
      continue;
    }

    if (ITEM.test(line)) {
      const list = parseList(lines, at);
      blocks.push(list.block);
      at = list.next;
      continue;
    }

    const paragraph: string[] = [line];
    at++;

    while (at < lines.length && lines[at].trim().length > 0 && !startsBlock(lines[at])) {
      if (parseTable(lines, at)) break;
      paragraph.push(lines[at]);
      at++;
    }

    blocks.push({ kind: "paragraph", content: parseInline(paragraph.join("\n")) });
  }

  return blocks;
}

//==============================================================================
/**
 * One list, and everything nested inside it.
 *
 * Nesting is done by dedenting rather than by recursion into this function: an item's
 * continuation lines are stripped of its content indent and handed back to `parseBlocks`,
 * so a nested list, a paragraph or a fenced block inside an item all arrive by the same
 * door and need no cases of their own here.
 */
function parseList(lines: string[], from: number): { block: MarkdownBlock; next: number } {
  const first = ITEM.exec(lines[from]) as RegExpExecArray;
  const indent = first[1].length;
  const ordered = first[3] !== undefined;
  const start = ordered ? Number(first[3]) : 1;

  const items: string[][] = [];
  let current: string[] = [];
  let contentIndent = 0;
  let at = from;

  while (at < lines.length) {
    const line = lines[at];

    if (line.trim().length === 0) {
      // A blank line is only the end of the list if what follows it is not the list.
      let ahead = at;

      while (ahead < lines.length && lines[ahead].trim().length === 0) ahead++;

      if (ahead >= lines.length) break;

      const next = ITEM.exec(lines[ahead]);
      const nextIndent = leadingSpaces(lines[ahead]);
      const carriesOn =
        nextIndent > indent || (next !== null && nextIndent <= indent + 1 && (next[3] !== undefined) === ordered);

      if (!carriesOn) break;

      for (; at < ahead; at++) current.push("");

      continue;
    }

    const item = ITEM.exec(line);
    const lead = leadingSpaces(line);

    if (item && lead <= indent + 1) {
      // A marker of the other kind at this level is a different list, not another item.
      if ((item[3] !== undefined) !== ordered) break;

      if (at > from) items.push(current);

      current = [item[4] ?? ""];
      contentIndent =
        item[4] !== undefined ? line.length - item[4].length : lead + (item[2] ?? `${item[3]}.`).length + 1;
      at++;
      continue;
    }

    // Something else, unindented: a heading or a fence after a list that forgot its
    // blank line belongs to the answer, not to the last bullet.
    if (lead <= indent && !item && startsBlock(line)) break;

    current.push(line.slice(Math.min(lead, contentIndent)));
    at++;
  }

  items.push(current);

  return {
    block: { kind: "list", ordered, start, items: items.map((item) => parseBlocks(item)) },
    next: at,
  };
}

//==============================================================================
/** A pipe table, which needs its second line before its first one means anything. */
function parseTable(lines: string[], from: number): { block: MarkdownBlock; next: number } | null {
  const header = lines[from];
  const delimiter = lines[from + 1];

  if (header === undefined || delimiter === undefined) return null;
  if (!header.includes("|") || leadingSpaces(header) > 3) return null;
  if (!DELIMITER_ROW.test(delimiter) || !delimiter.includes("-")) return null;

  const head = splitRow(header);
  const spec = splitRow(delimiter);

  if (spec.length !== head.length) return null;

  const align = spec.map((cell): MarkdownAlign | null => {
    const left = cell.startsWith(":");
    const right = cell.endsWith(":");

    if (left && right) return "center";
    if (right) return "right";
    if (left) return "left";
    return null;
  });

  const rows: MarkdownInline[][][] = [];
  let at = from + 2;

  while (at < lines.length && lines[at].trim().length > 0 && lines[at].includes("|")) {
    const cells = splitRow(lines[at]);

    // Short rows are filled and long ones cut, so a table that lost a pipe is still a
    // table rather than a ragged grid.
    while (cells.length < head.length) cells.push("");

    rows.push(cells.slice(0, head.length).map((cell) => parseInline(cell)));
    at++;
  }

  return {
    block: { kind: "table", head: head.map((cell) => parseInline(cell)), rows, align },
    next: at,
  };
}

function splitRow(line: string): string[] {
  const trimmed = line.trim().replace(/^\|/, "").replace(/\|$/, "");
  const cells: string[] = [];
  let cell = "";

  for (let at = 0; at < trimmed.length; at++) {
    if (trimmed[at] === "\\" && trimmed[at + 1] === "|") {
      cell += "|";
      at++;
      continue;
    }

    if (trimmed[at] === "|") {
      cells.push(cell.trim());
      cell = "";
      continue;
    }

    cell += trimmed[at];
  }

  cells.push(cell.trim());

  return cells;
}

//==============================================================================
const PUNCTUATION = /[\\`*_{}[\]()#+\-.!|~>]/;

function runLength(source: string, at: number): number {
  let length = 0;

  while (source[at + length] === source[at]) length++;

  return length;
}

/** Where a code span that opened at `at` ends, or -1. Used to step over one, too. */
function closingBacktick(source: string, at: number, run: number): number {
  let scan = at + run;

  while (scan < source.length) {
    if (source[scan] === "`") {
      const length = runLength(source, scan);

      if (length === run) return scan;

      scan += length;
      continue;
    }

    scan++;
  }

  return -1;
}

/**
 * Inline markup, left to right, with no backtracking beyond the delimiter being tried.
 *
 * Every `if` here is allowed to decline: a `*` with nothing to close it, a `[` with no
 * `(url)` after it and an unterminated backtick all fall through to the last two lines of
 * the loop, which put the character in the buffer and move on.
 */
export function parseInline(source: string): MarkdownInline[] {
  const out: MarkdownInline[] = [];
  let text = "";
  let at = 0;

  const flush = () => {
    if (text.length > 0) {
      out.push({ kind: "text", text });
      text = "";
    }
  };

  while (at < source.length) {
    const ch = source[at];

    if (ch === "\\" && at + 1 < source.length && PUNCTUATION.test(source[at + 1])) {
      text += source[at + 1];
      at += 2;
      continue;
    }

    // A wrapped paragraph is one paragraph; two spaces at the end of a line are the one
    // way of saying otherwise.
    if (ch === "\n") {
      if (/ {2,}$/.test(text)) {
        text = text.replace(/ +$/, "");
        flush();
        out.push({ kind: "break" });
      } else {
        text += " ";
      }

      at++;
      continue;
    }

    if (ch === "`") {
      const run = runLength(source, at);
      const close = closingBacktick(source, at, run);

      if (close >= 0) {
        flush();
        out.push({ kind: "code", text: stripCodePadding(source.slice(at + run, close)) });
        at = close + run;
        continue;
      }
    }

    if (ch === "[") {
      const link = parseLink(source, at);

      if (link) {
        flush();
        out.push(link.node);
        at = link.next;
        continue;
      }
    }

    if (ch === "*" || ch === "_" || ch === "~") {
      const emphasis = parseEmphasis(source, at);

      if (emphasis) {
        flush();
        out.push(emphasis.node);
        at = emphasis.next;
        continue;
      }
    }

    text += ch;
    at++;
  }

  flush();

  return out;
}

/** ``` `` a ` b `` ``` -- one space either side is the fence's, not the code's. */
function stripCodePadding(text: string): string {
  if (text.length > 2 && text.startsWith(" ") && text.endsWith(" ") && text.trim().length > 0) {
    return text.slice(1, -1);
  }

  return text;
}

function isWordCharacter(ch: string | undefined): boolean {
  return ch !== undefined && /[\w]/.test(ch);
}

function parseEmphasis(source: string, at: number): { node: MarkdownInline; next: number } | null {
  const ch = source[at];
  const run = runLength(source, at);

  // `~` is strikethrough or it is a tilde; there is no single-tilde markup here.
  if (ch === "~" && run < 2) return null;

  // Not `note_at`, not `__init__`: an underscore inside a word is part of the word.
  if (ch === "_" && isWordCharacter(source[at - 1])) return null;

  const widest = ch === "~" ? 2 : Math.min(run, 3);

  for (let width = widest; width >= 1; width--) {
    if (ch === "~" && width !== 2) break;

    const opens = source[at + width];

    if (opens === undefined || /\s/.test(opens)) continue;

    const close = closingDelimiter(source, at + width, ch, width);

    if (close < 0) continue;

    const children = parseInline(source.slice(at + width, close));

    if (children.length === 0) continue;

    const node: MarkdownInline =
      ch === "~"
        ? { kind: "strike", children }
        : width === 1
          ? { kind: "emphasis", children }
          : width === 2
            ? { kind: "strong", children }
            : { kind: "strong", children: [{ kind: "emphasis", children }] };

    return { node, next: close + width };
  }

  return null;
}

function closingDelimiter(source: string, from: number, ch: string, width: number): number {
  let at = from;

  while (at < source.length) {
    // A delimiter inside a code span belongs to the code span.
    if (source[at] === "`") {
      const run = runLength(source, at);
      const close = closingBacktick(source, at, run);

      at = close < 0 ? at + run : close + run;
      continue;
    }

    if (source[at] === ch) {
      const run = runLength(source, at);

      if (run >= width && !/\s/.test(source[at - 1]) && at > from) {
        if (ch !== "_" || !isWordCharacter(source[at + run])) return at;
      }

      at += run;
      continue;
    }

    at++;
  }

  return -1;
}

/** `[text](url)`, with the brackets and parentheses balanced enough to nest once. */
function parseLink(source: string, at: number): { node: MarkdownInline; next: number } | null {
  let depth = 0;
  let scan = at;

  for (; scan < source.length; scan++) {
    if (source[scan] === "\\") {
      scan++;
      continue;
    }

    if (source[scan] === "[") depth++;

    if (source[scan] === "]") {
      depth--;
      if (depth === 0) break;
    }
  }

  if (depth !== 0 || source[scan + 1] !== "(") return null;

  let end = scan + 2;
  depth = 1;

  for (; end < source.length; end++) {
    if (source[end] === "(") depth++;

    if (source[end] === ")") {
      depth--;
      if (depth === 0) break;
    }
  }

  if (depth !== 0) return null;

  const href = source.slice(scan + 2, end).trim().split(/\s+/)[0] ?? "";

  return {
    node: { kind: "link", href, children: parseInline(source.slice(at + 1, scan)) },
    next: end + 1,
  };
}
