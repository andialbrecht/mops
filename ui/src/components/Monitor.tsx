import type { ReactNode } from "react";

import { describeMidi } from "../format";
import type { LogEntry, MonitorEvent } from "../types";
import type { MonitorTab } from "../uiState";

/**
 * How many lines either list keeps, and a hard cut at that: the thousandth line back is
 * not being read by anyone, and a list that grows all evening is a leak with a scrollbar
 * in front of it.
 */
export const monitorRowLimit = 1000;

/** One thing that is wrong, wherever it was found: the patch not compiling, a script that
    does not parse, a script that failed while running. */
export interface Problem {
  /** The node it is about, when it is about one. */
  nodeId: string;
  /** What to call that node, which is not always its id. */
  where: string;
  message: string;
}

interface Props {
  tab: MonitorTab;
  events: MonitorEvent[];
  logs: LogEntry[];
  problems: Problem[];
  /** The event buffer filled up and lines were lost: said where the lines would have been. */
  overflow: boolean;
  onTab: (tab: MonitorTab) => void;
  onClearMidi: () => void;
  onClearLogs: () => void;
  onProblem: (problem: Problem) => void;
}

/**
 * The bottom dock: what came through, what the scripts said, and what is wrong.
 *
 * Read rather than worked in -- the one thing it lets you do is empty a list. One list at
 * a time on tabs rather than two narrow
 * ones side by side: a MIDI line and a log line are both wide and short, and half a dock
 * is too narrow for either.
 */
export function MonitorDock({
  tab, events, logs, problems, overflow, onTab, onClearMidi, onClearLogs, onProblem,
}: Props) {
  const clear = tab === "midi" ? onClearMidi : tab === "log" ? onClearLogs : undefined;
  const empty = tab === "midi" ? events.length === 0 : tab === "log" ? logs.length === 0 : true;

  const tabButton = (key: MonitorTab, label: string, count?: number) => (
    <button
      type="button"
      role="tab"
      aria-selected={tab === key}
      className={`monitor__tab${tab === key ? " monitor__tab--on" : ""}`}
      onClick={() => onTab(key)}
    >
      {label}
      {count ? <span className="monitor__count">{count}</span> : null}
    </button>
  );

  return (
    <section className="monitor" aria-label="Monitor">
      <header className="monitor__head" role="tablist">
        {tabButton("midi", "MIDI")}
        {tabButton("log", "Log")}
        {tabButton("problems", "Problems", problems.length)}

        {overflow && tab === "midi" && <span className="monitor__warn">event buffer overflow</span>}

        <span className="monitor__spacer" />

        {/* Nothing to empty is nothing to offer. */}
        {clear && !empty && (
          <button type="button" className="monitor__action" onClick={clear}>
            Clear
          </button>
        )}
      </header>

      <div className="monitor__body">
        {tab === "midi" && (
          <Rows empty={events.length === 0} hint="No MIDI yet. Play something.">
            {events.map((event, index) => (
              <li key={event.id ?? index} className={`midiRow midiRow--${event.dir}`}>
                <span className="midiRow__dir">{event.dir}</span>
                <span className="midiRow__ch">ch {event.channel}</span>
                <span className="midiRow__what">{describeMidi(event.status, event.data1, event.data2)}</span>
              </li>
            ))}
          </Rows>
        )}

        {tab === "log" && (
          <Rows empty={logs.length === 0} hint="What print() and log() say in a script shows up here.">
            {logs.map((entry) => (
              <li key={entry.id} className="logRow">
                {entry.text}
              </li>
            ))}
          </Rows>
        )}

        {tab === "problems" && (
          <Rows empty={problems.length === 0} hint="Nothing is wrong.">
            {problems.map((problem, index) => (
              <li key={index}>
                <button
                  type="button"
                  className="problemRow"
                  disabled={!problem.nodeId}
                  onClick={() => onProblem(problem)}
                >
                  {problem.where && <span className="problemRow__where">{problem.where}</span>}
                  <span className="problemRow__message">{problem.message}</span>
                </button>
              </li>
            ))}
          </Rows>
        )}
      </div>
    </section>
  );
}

function Rows({ empty, hint, children }: { empty: boolean; hint: string; children: ReactNode }) {
  return <ol className="monitor__rows">{empty ? <li className="monitor__hint">{hint}</li> : children}</ol>;
}
