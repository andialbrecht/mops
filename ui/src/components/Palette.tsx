import { useMemo, useState } from "react";
import type { Catalog, NodeTypeDescriptor } from "../types";
import { CategoryMark } from "./CategoryMark";

interface Props {
  catalog: Catalog;
  /** No plugin behind the page, so this list is the stub rather than the library. */
  preview: boolean;
  onAdd: (descriptor: NodeTypeDescriptor) => void;
  /** Open one of the user's scripts, without going through a patch. Absent when there
      is nowhere to keep a script. */
  onEditScript?: (type: string) => void;
  onNewScript?: () => void;
}

/**
 * The left dock: every node type there is, and the scripts of the user's among them.
 *
 * What a file tree is to a code editor -- the place things come from. Needed while a
 * patch is being built and not after, which is why it is a dock to shut; the same list
 * is a key away anywhere on the canvas (Space), at the place the node should go.
 */
export function Palette({ catalog, preview, onAdd, onEditScript, onNewScript }: Props) {
  const [filter, setFilter] = useState("");
  const needle = filter.trim().toLowerCase();

  const groups = useMemo(() => {
    const matching = catalog.nodeTypes.filter(
      (entry) =>
        !needle ||
        entry.name.toLowerCase().includes(needle) ||
        entry.category.toLowerCase().includes(needle) ||
        entry.description.toLowerCase().includes(needle),
    );

    const byCategory = new Map<string, NodeTypeDescriptor[]>();

    for (const entry of matching) {
      const list = byCategory.get(entry.category) ?? [];
      list.push(entry);
      byCategory.set(entry.category, list);
    }

    return [...byCategory.entries()];
  }, [catalog, needle]);

  /** Scripts of the user's that did not compile. They are not node types -- nothing in
      the list above is one of them -- but they are files, and the editor can open one:
      being unable to reach your own broken script from inside mops is how a save that
      went wrong becomes a trip to a file manager. */
  const broken =
    catalog.scripts?.locations.flatMap((location) =>
      location.editable ? location.scripts.filter((entry) => entry.error) : [],
    ) ?? [];

  // Whatever the registry could not make sense of, minus the scripts named above -- their
  // own error is printed under them, and saying it twice reads as two problems.
  const named = new Set(broken.map((entry) => `'${entry.name}'`));
  const problems = (catalog.scripts?.problems ?? []).filter(
    (problem) => !named.has(problem.split(" ")[0]),
  );

  return (
    <aside className="library" aria-label="Library">
      <div className="dockHead">
        <span className="dockHead__name">Library</span>
        <span className="dockHead__spacer" />
        {/* Writing a script is adding a node type, so the way to start one is here. */}
        {onNewScript && (
          <button type="button" className="textAction" onClick={onNewScript}>
            + New script
          </button>
        )}
      </div>

      <input
        className="field library__filter"
        type="search"
        placeholder="Filter"
        value={filter}
        onChange={(event) => setFilter(event.target.value)}
      />

      <div className="library__body">
        {groups.map(([category, entries]) => (
          <section className="group" key={category}>
            <h3 className="group__title">
              <CategoryMark category={category} />
              {category}
            </h3>

            {entries.map((entry) => (
              <div
                className="paletteItem"
                key={entry.type}
                title={entry.description}
                draggable
                onDragStart={(event) => {
                  event.dataTransfer.setData("application/mops-node", entry.type);
                  event.dataTransfer.effectAllowed = "move";
                }}
              >
                <button type="button" className="paletteItem__add" onClick={() => onAdd(entry)}>
                  {entry.name}
                </button>

                {/* A script of yours is a thing you wrote, so it is a thing to open --
                    and not only through a patch that happens to use it. */}
                {onEditScript && entry.script?.editable && (
                  <button
                    type="button"
                    className="paletteItem__edit"
                    title={`Edit ${entry.type}`}
                    aria-label={`Edit ${entry.type}`}
                    onClick={() => onEditScript(entry.type)}
                  >
                    ✎
                  </button>
                )}
              </div>
            ))}
          </section>
        ))}

        {groups.length === 0 && <p className="hint">Nothing matches that.</p>}

        {/* A script that does not compile is not a node type, so it is nowhere else in
            this list -- and the palette is where somebody would go looking for it. */}
        {(broken.length > 0 || problems.length > 0) && !needle && (
          <section className="group">
            <h3 className="group__title">Not loaded</h3>

            {broken.map((entry) => (
              <div key={entry.type}>
                {/* No add button: there is no node type to put in a patch. The way in is
                    the same ✎ as for one that works, because fixing it is the only thing
                    anybody wants from here. */}
                <div className="paletteItem paletteItem--bad">
                  <span className="paletteItem__add">
                    {entry.name}.lua
                  </span>

                  {onEditScript && (
                    <button
                      type="button"
                      className="paletteItem__edit"
                      title={`Edit ${entry.name}.lua`}
                      aria-label={`Edit ${entry.name}.lua`}
                      onClick={() => onEditScript(entry.type)}
                    >
                      ✎
                    </button>
                  )}
                </div>

                <p className="hint hint--bad">{entry.error}</p>
              </div>
            ))}

            {problems.map((problem) => (
              <p className="hint hint--bad" key={problem}>
                {problem}
              </p>
            ))}
          </section>
        )}
      </div>

      {/* A small stub catalogue instead of the full library is browser preview, not a
          broken library -- and the node list is where that lands on somebody, so it is
          answered here rather than only by the badge on the status line. */}
      {preview && (
        <div className="library__foot">
          <p className="hint hint--small">
            Browser preview: a stub catalogue of {catalog.nodeTypes.length} node types. The
            plugin builds this list from the Lua scripts in its library.
          </p>
        </div>
      )}
    </aside>
  );
}
