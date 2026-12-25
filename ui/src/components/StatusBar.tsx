import { keyLabel, keys } from "../keys";
import type { RightPanel, View } from "../uiState";

export interface EngineState {
  text: string;
  /** `on`: running what is on screen. `pending`: it is not, and something can be done
      about it. `off`: no engine to speak of. */
  tone: "on" | "pending" | "off";
  title?: string;
}

interface Props {
  view: View;
  library: boolean;
  /** The selected node's script, under the canvas. */
  code: boolean;
  right: boolean;
  rightPanel: RightPanel;
  monitor: boolean;
  /** Lines that arrived while the monitor was shut -- the only notice they get. */
  unread: number;
  problems: number;
  engine: EngineState;
  /** MIDI arrived, or left, since the last look. */
  midiIn: boolean;
  midiOut: boolean;
  /** Absent when there is no assistant configured. */
  assistant: boolean;
  /** Where one is set up, while there is none and there is a plugin to set it up in. */
  onAssistantSetup?: () => void;
  /** Beside the patch only: how far in the canvas is, and the way back to all of it. */
  zoom?: { percent: number; onFit: () => void; onReset: () => void };
  onLibrary: () => void;
  onCode: () => void;
  onMonitor: () => void;
  onInspector: () => void;
  onAssistant: () => void;
  onProblems: () => void;
}

/**
 * The bottom of the window, and nothing but two kinds of thing: on the left, whether
 * anything is wrong and whether anything is moving; on the right, which docks are open.
 *
 * Every dock has its switch here and only here, so there is one place to look for a way
 * back to anything that has been shut. Nothing on this bar opens by itself, and nothing on
 * it is an action -- the one emergency is at the top, with the commands.
 */
export function StatusBar({
  view, library, code, right, rightPanel, monitor, unread, problems, engine, midiIn, midiOut, assistant,
  onAssistantSetup, zoom, onLibrary, onCode, onMonitor, onInspector, onAssistant, onProblems,
}: Props) {
  return (
    <footer className="statusBar">
      {view === "patch" && (
        <Switch label="Library" icon="▤" on={library} shortcut={keys.library} onClick={onLibrary} />
      )}

      <button
        type="button"
        className={`statusBar__cell${problems > 0 ? " statusBar__cell--problem" : ""}`}
        title="Show what is wrong"
        onClick={onProblems}
      >
        <span className="statusBar__icon">⊗</span>
        {problems === 0 ? "0" : `${problems} problem${problems === 1 ? "" : "s"}`}
      </button>

      <span className="statusBar__cell statusBar__cell--quiet" title={engine.title}>
        <span className={`statusBar__dot statusBar__dot--${engine.tone}`} />
        {engine.text}
      </span>

      {/* The first question anybody asks of a patch that makes no sound: is anything
          arriving at all, and is anything leaving? Two answers, because "in but not out"
          is the patch and "neither" is the host. */}
      <span
        className="statusBar__cell statusBar__cell--quiet"
        role="status"
        aria-label="MIDI activity"
        title="MIDI arriving and leaving"
      >
        <span className={`statusBar__dot${midiIn ? " statusBar__dot--on" : ""}`} />
        in
        <span className={`statusBar__dot${midiOut ? " statusBar__dot--on" : ""}`} />
        out
      </span>

      <span className="statusBar__spacer" />

      {zoom && (
        <>
          <button type="button" className="statusBar__cell" title="Back to 100 %" onClick={zoom.onReset}>
            {zoom.percent} %
          </button>
          <button type="button" className="statusBar__cell" title="Show the whole patch" onClick={zoom.onFit}>
            Fit
          </button>
        </>
      )}

      {view === "patch" && (
        <Switch label="Script" icon="λ" on={code} shortcut={keys.script} onClick={onCode} />
      )}
      <Switch label="Monitor" icon="▭" on={monitor} count={monitor ? 0 : unread} shortcut={keys.monitor} onClick={onMonitor} />
      <Switch
        label="Inspector"
        icon="◧"
        on={right && rightPanel === "inspector"}
        shortcut={keys.inspector}
        onClick={onInspector}
      />
      {assistant ? (
        <Switch
          label="Assistant"
          icon="✦"
          on={right && rightPanel === "assistant"}
          shortcut={keys.assistant}
          onClick={onAssistant}
        />
      ) : (
        onAssistantSetup && (
          <button
            type="button"
            className="statusBar__cell statusBar__cell--switch"
            title="Connect a model to mops"
            onClick={onAssistantSetup}
          >
            <span className="statusBar__icon">✦</span>
            Assistant…
          </button>
        )
      )}
    </footer>
  );
}

function Switch({
  label, icon, on, count, shortcut, onClick,
}: {
  label: string;
  icon: string;
  on: boolean;
  count?: number;
  shortcut: string;
  onClick: () => void;
}) {
  return (
    <button
      type="button"
      className={`statusBar__cell statusBar__cell--switch${on ? " statusBar__cell--on" : ""}`}
      aria-pressed={on}
      title={`${on ? "Hide" : "Show"} the ${label.toLowerCase()} (${keyLabel(shortcut)})`}
      onClick={onClick}
    >
      <span className="statusBar__icon">{icon}</span>
      {label}
      {count ? <span className="statusBar__count">{count > 99 ? "99+" : count}</span> : null}
    </button>
  );
}
