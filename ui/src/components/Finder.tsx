import { useEffect, useMemo, useRef, useState } from "react";

import { findCommands, type Command } from "../commands";

interface Props {
  commands: Command[];
  placeholder: string;
  /** Where it opens, in window pixels. Absent: centred near the top, the palette's place. */
  at?: { x: number; y: number };
  onClose: () => void;
}

/**
 * A search field over a list, and Enter runs what is lit. The command palette is this
 * at the top of the window; adding a node is this at the cursor, with node types in it.
 *
 * It closes on Escape, on a click outside, and after running anything -- a finder that
 * stays open after it has answered is one more thing to put away.
 */
export function Finder({ commands, placeholder, at, onClose }: Props) {
  const [query, setQuery] = useState("");
  const [lit, setLit] = useState(0);
  const field = useRef<HTMLInputElement>(null);
  const list = useRef<HTMLOListElement>(null);

  const found = useMemo(() => findCommands(commands, query), [commands, query]);

  useEffect(() => field.current?.focus(), []);
  useEffect(() => setLit(0), [query]);

  useEffect(() => {
    list.current?.querySelector(".finder__item--lit")?.scrollIntoView({ block: "nearest" });
  }, [lit]);

  const run = (command: Command | undefined) => {
    if (!command) return;

    onClose();
    command.run();
  };

  // Kept inside the window: opened at the cursor near an edge it would hang off it.
  const style = at
    ? {
        left: Math.max(8, Math.min(at.x, window.innerWidth - 328)),
        top: Math.max(8, Math.min(at.y, window.innerHeight - 340)),
      }
    : undefined;

  let lastGroup = "";

  return (
    <div className="finder__scrim" onPointerDown={onClose}>
      <div
        className={`finder${at ? " finder--at" : ""}`}
        style={style}
        role="dialog"
        aria-label={placeholder}
        onPointerDown={(event) => event.stopPropagation()}
      >
        <input
          ref={field}
          className="finder__field"
          placeholder={placeholder}
          value={query}
          spellCheck={false}
          onChange={(event) => setQuery(event.target.value)}
          onKeyDown={(event) => {
            if (event.key === "ArrowDown") setLit((current) => Math.min(current + 1, found.length - 1));
            else if (event.key === "ArrowUp") setLit((current) => Math.max(current - 1, 0));
            else if (event.key === "Enter") run(found[lit]);
            else if (event.key === "Escape") onClose();
            else return;

            event.preventDefault();
            event.stopPropagation();
          }}
        />

        <ol className="finder__list" ref={list}>
          {found.length === 0 && <li className="finder__empty">Nothing by that name.</li>}

          {found.map((command, index) => {
            // Groups only while nothing is typed: once it is, the order is how well each
            // one matches, and a heading over every other row would only interrupt it.
            const heading = !query.trim() && command.group !== lastGroup ? command.group : null;
            lastGroup = command.group;

            return (
              <li key={command.id}>
                {heading && <div className="finder__group">{heading}</div>}
                <button
                  type="button"
                  className={`finder__item${index === lit ? " finder__item--lit" : ""}`}
                  onPointerEnter={() => setLit(index)}
                  onClick={() => run(command)}
                >
                  <span className="finder__label">{command.label}</span>
                  {command.detail && <span className="finder__detail">{command.detail}</span>}
                </button>
              </li>
            );
          })}
        </ol>
      </div>
    </div>
  );
}
