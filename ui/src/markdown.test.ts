// The assistant panel draws whatever a model wrote, and a model writes Markdown. Two
// things are being pinned here: that the shapes it actually emits come out as the blocks
// they look like, and -- the half that is easy to lose -- that everything else survives.
// A parser in a chat window sees every prefix of every answer while it streams, so most
// of what it is handed is broken, and text that goes missing is the one bug that cannot
// be worked around by the person reading it.

import { describe, expect, it } from "vitest";

import { parseInline, parseMarkdown } from "./markdown";
import type { MarkdownBlock, MarkdownInline } from "./markdown";

/** What the blocks say, ignoring how they say it -- most tests here are about shape. */
function flatten(nodes: MarkdownInline[]): string {
  return nodes
    .map((node) => {
      switch (node.kind) {
        case "text":
        case "code":
          return node.text;
        case "break":
          return "\n";
        default:
          return flatten(node.children);
      }
    })
    .join("");
}

function text(block: MarkdownBlock | undefined): string {
  if (block === undefined) return "";

  switch (block.kind) {
    case "paragraph":
    case "heading":
      return flatten(block.content);
    case "code":
      return block.text;
    default:
      return "";
  }
}

describe("blocks", () => {
  it("splits paragraphs on blank lines and joins the wrapped ones", () => {
    const blocks = parseMarkdown("One sentence\nwrapped by the model.\n\nA second one.");

    expect(blocks).toHaveLength(2);
    expect(text(blocks[0])).toBe("One sentence wrapped by the model.");
    expect(text(blocks[1])).toBe("A second one.");
  });

  it("keeps a line break that was asked for with two spaces", () => {
    const blocks = parseMarkdown("first  \nsecond");

    expect(text(blocks[0])).toBe("first\nsecond");
  });

  it("reads headings, and only up to six hashes", () => {
    const blocks = parseMarkdown("### Eigenschaften des Scripts:\n\n####### not a heading");

    expect(blocks[0]).toMatchObject({ kind: "heading", level: 3 });
    expect(text(blocks[0])).toBe("Eigenschaften des Scripts:");
    expect(blocks[1]?.kind).toBe("paragraph");
  });

  it("takes a heading that interrupts a paragraph", () => {
    const blocks = parseMarkdown("A sentence.\n## Then a heading\nand more.");

    expect(blocks.map((block) => block.kind)).toEqual(["paragraph", "heading", "paragraph"]);
  });

  it("keeps a fenced block as it was written, language and all", () => {
    const blocks = parseMarkdown("Try:\n\n```lua\nif a then\n  b()\nend\n```\n\nDone.");

    expect(blocks[1]).toEqual({ kind: "code", language: "lua", text: "if a then\n  b()\nend" });
    expect(text(blocks[2])).toBe("Done.");
  });

  it("draws a fence that has not been closed yet", () => {
    // Every second of a streaming answer looks like this.
    const blocks = parseMarkdown("Here:\n\n```lua\nlocal note =");

    expect(blocks[1]).toEqual({ kind: "code", language: "lua", text: "local note =" });
  });

  it("leaves the markup inside a fence alone", () => {
    const blocks = parseMarkdown("```\na = b * c * d\n-- # not a heading\n```");

    expect(text(blocks[0])).toBe("a = b * c * d\n-- # not a heading");
  });

  it("tells a rule from a bullet", () => {
    const blocks = parseMarkdown("above\n\n---\n\nbelow");

    expect(blocks.map((block) => block.kind)).toEqual(["paragraph", "rule", "paragraph"]);
  });

  it("reads a quote, and the blocks inside it", () => {
    const blocks = parseMarkdown("> **Note**\n> take care\n\nafter");

    expect(blocks[0]).toMatchObject({ kind: "quote" });
    expect(blocks[1]?.kind).toBe("paragraph");

    const quote = blocks[0] as Extract<MarkdownBlock, { kind: "quote" }>;

    expect(text(quote.blocks[0])).toBe("Note take care");
  });
});

describe("lists", () => {
  it("reads bullets, whichever marker was used", () => {
    const blocks = parseMarkdown("- one\n* two\n+ three");
    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    // A model that changes marker halfway down wrote one list and meant one list.
    expect(blocks).toHaveLength(1);
    expect(list.items.map((item) => text(item[0]))).toEqual(["one", "two", "three"]);
  });

  it("keeps one list together", () => {
    const blocks = parseMarkdown("- one\n- two\n- three");
    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(blocks).toHaveLength(1);
    expect(list.ordered).toBe(false);
    expect(list.items.map((item) => text(item[0]))).toEqual(["one", "two", "three"]);
  });

  it("numbers an ordered list from where it started", () => {
    const blocks = parseMarkdown("3. third\n4. fourth");
    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(list).toMatchObject({ ordered: true, start: 3 });
    expect(list.items).toHaveLength(2);
  });

  it("nests by indent, as deep as it goes", () => {
    const blocks = parseMarkdown(
      [
        "- **Parameter**:",
        "  - `Root`: the key.",
        "  - `Voices`: how many notes.",
        "    - three deep",
        "- **Modes**: four of them.",
      ].join("\n"),
    );

    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(list.items).toHaveLength(2);

    const inner = list.items[0][1] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(inner.kind).toBe("list");
    expect(inner.items).toHaveLength(2);
    expect(text(inner.items[1][0])).toBe("Voices: how many notes.");

    const deepest = inner.items[1][1] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(deepest.kind).toBe("list");
    expect(text(deepest.items[0][0])).toBe("three deep");
  });

  it("survives a blank line between items", () => {
    const blocks = parseMarkdown("- one\n\n- two\n\nafter");
    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(list.items).toHaveLength(2);
    expect(text(blocks[1])).toBe("after");
  });

  it("holds a fenced block inside an item", () => {
    const blocks = parseMarkdown("- like this:\n\n  ```lua\n  x = 1\n  ```\n");
    const list = blocks[0] as Extract<MarkdownBlock, { kind: "list" }>;

    expect(list.items[0][1]).toEqual({ kind: "code", language: "lua", text: "x = 1" });
  });

  it("does not swallow the heading after it", () => {
    const blocks = parseMarkdown("- one\n### Next\ntext");

    expect(blocks.map((block) => block.kind)).toEqual(["list", "heading", "paragraph"]);
  });
});

describe("tables", () => {
  it("reads a header, an alignment row and the rows under them", () => {
    const blocks = parseMarkdown("| Mode | What |\n|---|:---:|\n| Lydian | bright |\n| Warm | not |");
    const table = blocks[0] as Extract<MarkdownBlock, { kind: "table" }>;

    expect(table.kind).toBe("table");
    expect(table.head.map(flatten)).toEqual(["Mode", "What"]);
    expect(table.align).toEqual([null, "center"]);
    expect(table.rows).toHaveLength(2);
    expect(table.rows[1].map(flatten)).toEqual(["Warm", "not"]);
  });

  it("is a paragraph without the alignment row", () => {
    expect(parseMarkdown("| Mode | What |\n| Lydian | bright |")[0]?.kind).toBe("paragraph");
  });
});

describe("inline markup", () => {
  it("reads bold, italic, both, and strikethrough", () => {
    expect(parseInline("**a**")).toEqual([{ kind: "strong", children: [{ kind: "text", text: "a" }] }]);
    expect(parseInline("*a*")).toEqual([{ kind: "emphasis", children: [{ kind: "text", text: "a" }] }]);
    expect(parseInline("***a***")).toEqual([
      { kind: "strong", children: [{ kind: "emphasis", children: [{ kind: "text", text: "a" }] }] },
    ]);
    expect(parseInline("~~a~~")).toEqual([{ kind: "strike", children: [{ kind: "text", text: "a" }] }]);
  });

  it("reads code spans, and leaves what is in them", () => {
    expect(parseInline("call `note_at(1, 2)` first")).toEqual([
      { kind: "text", text: "call " },
      { kind: "code", text: "note_at(1, 2)" },
      { kind: "text", text: " first" },
    ]);
  });

  it("lets a code span hold a backtick, and takes the fence's padding off", () => {
    expect(parseInline("`` ` ``")).toEqual([{ kind: "code", text: "`" }]);
  });

  it("does not read markup inside a code span", () => {
    expect(parseInline("`a * b * c`")).toEqual([{ kind: "code", text: "a * b * c" }]);
  });

  it("leaves an identifier with underscores alone", () => {
    // The whole reason `_` is treated more carefully than `*`: half of what the
    // assistant writes here is about `note_at` and `note_vel`.
    expect(parseInline("note_at and note_vel")).toEqual([{ kind: "text", text: "note_at and note_vel" }]);
    expect(flatten(parseInline("set note_at from on_note_at"))).toBe("set note_at from on_note_at");
  });

  it("still reads an underscore that stands on its own", () => {
    expect(parseInline("_emphasis_ here")).toEqual([
      { kind: "emphasis", children: [{ kind: "text", text: "emphasis" }] },
      { kind: "text", text: " here" },
    ]);
  });

  it("hands back a delimiter that never closed", () => {
    expect(flatten(parseInline("2 ** 8 is 256"))).toBe("2 ** 8 is 256");
    expect(flatten(parseInline("a * b"))).toBe("a * b");
    expect(flatten(parseInline("half an answer **and then"))).toBe("half an answer **and then");
    expect(flatten(parseInline("an unclosed `span"))).toBe("an unclosed `span");
  });

  it("does not take a lone asterisk between numbers as emphasis", () => {
    expect(parseInline("4 * 4 * 4")).toEqual([{ kind: "text", text: "4 * 4 * 4" }]);
  });

  it("reads a link, and keeps where it points", () => {
    expect(parseInline("see [the manual](https://mops.example/docs)")).toEqual([
      { kind: "text", text: "see " },
      {
        kind: "link",
        href: "https://mops.example/docs",
        children: [{ kind: "text", text: "the manual" }],
      },
    ]);
  });

  it("leaves brackets that are not a link", () => {
    expect(flatten(parseInline("an array[1] and [brackets]"))).toBe("an array[1] and [brackets]");
  });

  it("takes a backslash as meaning the character after it", () => {
    expect(parseInline("2 \\* 3")).toEqual([{ kind: "text", text: "2 * 3" }]);
  });
});

describe("what it is handed", () => {
  it("has nothing to say about nothing", () => {
    expect(parseMarkdown("")).toEqual([]);
    expect(parseMarkdown("\n\n  \n")).toEqual([]);
  });

  it("keeps every character of plain prose", () => {
    const answer = "Ich habe ein Skript für einen Pad-Generator im Stil von Microstoria vorgeschlagen.";

    expect(text(parseMarkdown(answer)[0])).toBe(answer);
  });

  it("loses no words from an answer, however it was marked up", () => {
    // The property that matters more than any single shape above: whatever the parser
    // made of it, the words are still on screen.
    const answer = [
      "### Eigenschaften",
      "",
      "- **Harmonische Voicings**: offene, schwebende Cluster.",
      "  - `Root`: Basis-Tonart.",
      "",
      "```lua",
      "note_at(1, 60)",
      "```",
      "",
      "Mehr dazu *später*.",
    ].join("\n");

    const words = (source: string) => source.match(/[\wÄÖÜäöüß]+/g)?.join(" ") ?? "";
    const seen = parseMarkdown(answer)
      .map(function collect(block): string {
        switch (block.kind) {
          case "paragraph":
          case "heading":
            return flatten(block.content);
          case "code":
            return `${block.language} ${block.text}`;
          case "quote":
            return block.blocks.map(collect).join(" ");
          case "list":
            return block.items.map((item) => item.map(collect).join(" ")).join(" ");
          default:
            return "";
        }
      })
      .join(" ");

    expect(words(seen)).toBe(words(answer));
  });
});
