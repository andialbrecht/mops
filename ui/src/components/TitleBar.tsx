import { keyLabel, keys } from "../keys";

export interface Crumb {
  label: string;
  /** Where clicking it goes. The last crumb is where you are, and has none. */
  onClick?: () => void;
}

interface Props {
  crumbs: Crumb[];
  /** No plugin behind the page. Said here, where somebody is looking, as well as in the
      library -- four node types read as a broken plugin otherwise. */
  preview: boolean;
  onCommands: () => void;
  onPanic: () => void;
}

/**
 * The top of the window: what this is, where you are in it, and the two things that are
 * needed whatever is open -- every command by name, and silence.
 */
export function TitleBar({ crumbs, preview, onCommands, onPanic }: Props) {
  return (
    <header className="titleBar">
      <span className="titleBar__name">mops</span>

      <nav className="crumbs" aria-label="Where you are">
        {crumbs.map((crumb, index) => {
          const last = index === crumbs.length - 1;

          return (
            <span className="crumbs__item" key={index}>
              {index > 0 && <span className="crumbs__sep">›</span>}
              {last || !crumb.onClick ? (
                <span className={last ? "crumbs__here" : undefined}>{crumb.label}</span>
              ) : (
                <button type="button" className="crumbs__link" onClick={crumb.onClick}>
                  {crumb.label}
                </button>
              )}
            </span>
          );
        })}
        {preview && <span className="crumbs__tag crumbs__tag--preview">browser preview</span>}
      </nav>

      <span className="titleBar__spacer" />

      <button type="button" className="titleBar__commands" onClick={onCommands}>
        Commands <kbd>{keyLabel(keys.commands)}</kbd>
      </button>

      {/* An emergency, so it stays reachable whatever is open or shut. */}
      <button
        type="button"
        className="titleBar__panic"
        title={`Release every note (${keyLabel(keys.panic)})`}
        onClick={onPanic}
      >
        All notes off
      </button>
    </header>
  );
}
