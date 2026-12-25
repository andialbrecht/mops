import { memo, useMemo } from "react";
import type { ReactNode } from "react";

import { parseMarkdown } from "../markdown";
import type { MarkdownBlock, MarkdownInline } from "../markdown";

/**
 * What `markdown.ts` parsed, on screen.
 *
 * All the thinking is next door; this is the switch statement that turns blocks into
 * elements, and it is deliberately dull. Two things about it are not:
 *
 * Memoised, and memoised on the text. A streaming turn re-renders this panel on every
 * token, and the panel itself re-renders whenever the status poll brings in MIDI, five
 * times a second. Parsing is linear and small, but re-parsing a long answer for a redraw
 * that changed nothing is work nobody asked for -- so the parse hangs off `useMemo`, and
 * a message that has finished arriving is not looked at again at all.
 *
 * Links are text. The editor is a web view that refuses to navigate anywhere -- see
 * `SinglePageBrowser::pageAboutToLoad` -- so an anchor here would be a thing that looks
 * clickable and does nothing, which is worse than a thing that looks like what it is.
 * The address is in the tooltip, where it can be read without being promised.
 */

//==============================================================================
function Inlines({ nodes }: { nodes: MarkdownInline[] }): ReactNode {
  return (
    <>
      {nodes.map((node, index) => {
        switch (node.kind) {
          case "text":
            return <span key={index}>{node.text}</span>;

          case "code":
            return (
              <code key={index} className="md__code">
                {node.text}
              </code>
            );

          case "emphasis":
            return (
              <em key={index}>
                <Inlines nodes={node.children} />
              </em>
            );

          case "strong":
            return (
              <strong key={index}>
                <Inlines nodes={node.children} />
              </strong>
            );

          case "strike":
            return (
              <s key={index}>
                <Inlines nodes={node.children} />
              </s>
            );

          case "link":
            return (
              <span key={index} className="md__link" title={node.href}>
                <Inlines nodes={node.children} />
              </span>
            );

          case "break":
            return <br key={index} />;
        }
      })}
    </>
  );
}

//==============================================================================
function Blocks({ blocks }: { blocks: MarkdownBlock[] }): ReactNode {
  return (
    <>
      {blocks.map((block, index) => (
        <Block key={index} block={block} />
      ))}
    </>
  );
}

function Block({ block }: { block: MarkdownBlock }): ReactNode {
  switch (block.kind) {
    case "paragraph":
      return (
        <p className="md__p">
          <Inlines nodes={block.content} />
        </p>
      );

    case "heading": {
      // Four levels of heading in a panel this narrow is already more than the size
      // difference can carry, so deeper ones share the smallest.
      const Tag = `h${Math.min(block.level, 4)}` as "h1" | "h2" | "h3" | "h4";

      return (
        <Tag className="md__h">
          <Inlines nodes={block.content} />
        </Tag>
      );
    }

    case "code":
      return (
        <pre className="md__pre" data-language={block.language || undefined}>
          <code>{block.text}</code>
        </pre>
      );

    case "quote":
      return (
        <blockquote className="md__quote">
          <Blocks blocks={block.blocks} />
        </blockquote>
      );

    case "list":
      return block.ordered ? (
        <ol className="md__list" start={block.start}>
          <Items items={block.items} />
        </ol>
      ) : (
        <ul className="md__list">
          <Items items={block.items} />
        </ul>
      );

    case "table":
      return (
        <div className="md__tableWrap">
          <table className="md__table">
            <thead>
              <tr>
                {block.head.map((cell, index) => (
                  <th key={index} style={alignment(block.align[index])}>
                    <Inlines nodes={cell} />
                  </th>
                ))}
              </tr>
            </thead>
            <tbody>
              {block.rows.map((row, at) => (
                <tr key={at}>
                  {row.map((cell, index) => (
                    <td key={index} style={alignment(block.align[index])}>
                      <Inlines nodes={cell} />
                    </td>
                  ))}
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      );

    case "rule":
      return <hr className="md__rule" />;
  }
}

function alignment(align: "left" | "center" | "right" | null | undefined) {
  return align ? { textAlign: align } : undefined;
}

/** A bullet whose whole content is one paragraph is a bullet, not a paragraph in a
    bullet: the `<p>` margins would space a tight list out like a loose one. */
function Items({ items }: { items: MarkdownBlock[][] }): ReactNode {
  return (
    <>
      {items.map((blocks, index) => (
        <li key={index}>
          {blocks.length === 1 && blocks[0].kind === "paragraph" ? (
            <Inlines nodes={blocks[0].content} />
          ) : (
            <Blocks blocks={blocks} />
          )}
        </li>
      ))}
    </>
  );
}

//==============================================================================
function MarkdownView({ text }: { text: string }) {
  const blocks = useMemo(() => parseMarkdown(text), [text]);

  return (
    <div className="md">
      <Blocks blocks={blocks} />
    </div>
  );
}

export const Markdown = memo(MarkdownView);
