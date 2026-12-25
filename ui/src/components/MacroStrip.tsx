import { useCallback, useEffect, useRef, useState } from "react";

import type { MacroDefinition } from "../types";

interface Props {
  macros: MacroDefinition[];
  /** What the DAW's automation lane reads for each, in the target's own units. Shown
      while a cell is being moved, so the strip, the macro inspector and the lane cannot
      end up saying three different things. */
  readouts: string[];
  selected: number | null;
  onSelect: (index: number) => void;
  onValue: (index: number, value: number) => void;
  onGesture: (index: number, active: boolean) => void;
  onRename: (index: number, name: string) => void;
}

/** Pixels of drag for the whole range: the same as the knobs had, so a hand that learnt
    those does not have to learn this. */
const travel = 200;

const clamp = (value: number) => Math.min(Math.max(value, 0), 1);

/**
 * The sixteen host parameters, as one row of cells across the top of the window.
 *
 * Sixteen of them always, whatever the patch is -- the host's parameter list cannot
 * follow a graph around, which is the whole reason macros exist -- and in the same place
 * in every view, because they are the front of the instrument rather than a panel of
 * either. Unmapped ones are dim rather than hidden, so the bank never rearranges itself.
 *
 * One cell is a control and a door: drag in it to move the macro, click it to open what
 * it is mapped to, double-click its name to rename it.
 */
export function MacroStrip({ macros, readouts, selected, onSelect, onValue, onGesture, onRename }: Props) {
  const [renaming, setRenaming] = useState<number | null>(null);

  /** Which cell is being moved, for the readout. State as well as the ref below,
      because this one has to redraw and that one must not. */
  const [turning, setTurning] = useState<number | null>(null);

  // A gesture has to be opened once and closed once, or the host sees unbalanced edits
  // -- key auto-repeat fires keydown over and over, and a pointer released outside the
  // cell never sends its pointerup here at all.
  const gesture = useRef<number | null>(null);
  const onGestureRef = useRef(onGesture);
  onGestureRef.current = onGesture;

  const openGesture = (index: number) => {
    if (gesture.current === index) return;
    if (gesture.current !== null) onGestureRef.current(gesture.current, false);

    gesture.current = index;
    setTurning(index);
    onGestureRef.current(index, true);
  };

  const closeGesture = useCallback(() => {
    if (gesture.current === null) return;

    onGestureRef.current(gesture.current, false);
    gesture.current = null;
    setTurning(null);
  }, []);

  useEffect(() => {
    const done = () => closeGesture();

    window.addEventListener("pointerup", done);
    window.addEventListener("pointercancel", done);

    return () => {
      window.removeEventListener("pointerup", done);
      window.removeEventListener("pointercancel", done);
      closeGesture();
    };
  }, [closeGesture]);

  return (
    <section className="macroStrip" aria-label="Macros">
      {macros.map((macro, index) => (
        <MacroCell
          key={index}
          index={index}
          macro={macro}
          readout={readouts[index] ?? `${Math.round(macro.value * 100)} %`}
          selected={selected === index}
          turning={turning === index}
          renaming={renaming === index}
          onSelect={() => onSelect(index)}
          onValue={(value) => onValue(index, value)}
          onGestureStart={() => openGesture(index)}
          onGestureEnd={closeGesture}
          onStartRename={() => setRenaming(index)}
          onRenamed={(name) => {
            setRenaming(null);
            if (name !== null && name !== macro.name) onRename(index, name);
          }}
        />
      ))}
    </section>
  );
}

//==============================================================================
interface CellProps {
  index: number;
  macro: MacroDefinition;
  readout: string;
  selected: boolean;
  turning: boolean;
  renaming: boolean;
  onSelect: () => void;
  onValue: (value: number) => void;
  onGestureStart: () => void;
  onGestureEnd: () => void;
  onStartRename: () => void;
  onRenamed: (name: string | null) => void;
}

/**
 * One macro. Everything a range input did for free is done here by hand: keyboard
 * travel, focus, and a name and a value a screen reader can read -- which says the
 * target's units rather than `0.35`.
 */
function MacroCell({
  index, macro, readout, selected, turning, renaming, onSelect, onValue, onGestureStart,
  onGestureEnd, onStartRename, onRenamed,
}: CellProps) {
  const mapped = macro.targets.length > 0;
  const label = macro.name || `Macro ${index + 1}`;
  const drag = useRef<{ x: number; y: number; value: number } | null>(null);

  // A wheel has no end of its own, so one is invented: the gesture closes when the
  // wheel has been still for a moment. Without it the host records an open bracket.
  const wheelEnd = useRef<number | undefined>(undefined);

  useEffect(() => () => window.clearTimeout(wheelEnd.current), []);

  const nudge = (by: number) => {
    onGestureStart();
    onValue(clamp(macro.value + by));
  };

  return (
    <div
      className={[
        "macroCell",
        mapped ? "macroCell--mapped" : "",
        selected ? "macroCell--selected" : "",
        turning ? "macroCell--turning" : "",
      ].join(" ").trim()}
      role="slider"
      tabIndex={0}
      aria-label={label}
      aria-valuemin={0}
      aria-valuemax={1}
      aria-valuenow={macro.value}
      aria-valuetext={readout}
      title={
        mapped
          ? `${label}: ${macro.targets.length} mapped — drag to move, click to see, double-click the name to rename`
          : `${label}: not mapped — click to see, double-click the name to rename`
      }
      onPointerDown={(event) => {
        if (event.button !== 0 || renaming) return;

        onSelect();
        event.currentTarget.setPointerCapture(event.pointerId);
        drag.current = { x: event.clientX, y: event.clientY, value: macro.value };
      }}
      onPointerMove={(event) => {
        const held = drag.current;

        if (!held) return;

        // Sideways is the cell's own direction; upwards counts too, so a gesture learnt
        // on a knob is not a dead one here. Accumulated per move, which is what lets
        // Shift change the sensitivity in the middle of one.
        const pixels = event.clientX - held.x + (held.y - event.clientY);

        if (pixels === 0) return;

        held.x = event.clientX;
        held.y = event.clientY;
        held.value = clamp(held.value + (pixels * (event.shiftKey ? 0.25 : 1)) / travel);

        // Opened on the first move rather than on the press: a click is a look, and the
        // host should not see an empty edit bracket for it.
        onGestureStart();
        onValue(held.value);
      }}
      onPointerUp={() => {
        if (!drag.current) return;

        drag.current = null;
        onGestureEnd();
      }}
      onPointerCancel={() => {
        drag.current = null;
        onGestureEnd();
      }}
      onWheel={(event) => {
        onGestureStart();
        onValue(clamp(macro.value - Math.sign(event.deltaY) * (event.shiftKey ? 0.0025 : 0.01)));

        window.clearTimeout(wheelEnd.current);
        wheelEnd.current = window.setTimeout(onGestureEnd, 400);
      }}
      onKeyDown={(event) => {
        if (renaming) return;

        const step = event.key.startsWith("Page") ? 0.1 : 0.01;

        if (event.key === "ArrowUp" || event.key === "ArrowRight" || event.key === "PageUp") {
          nudge(step);
        } else if (event.key === "ArrowDown" || event.key === "ArrowLeft" || event.key === "PageDown") {
          nudge(-step);
        } else if (event.key === "Home") {
          nudge(-1);
        } else if (event.key === "End") {
          nudge(1);
        } else if (event.key === "Enter") {
          onStartRename();
        } else {
          return;
        }

        event.preventDefault();
      }}
      onKeyUp={onGestureEnd}
      onBlur={onGestureEnd}
    >
      <div className="macroCell__top">
        <span className="macroCell__number">{index + 1}</span>

        {renaming ? (
          <RenameField value={macro.name} placeholder={`Macro ${index + 1}`} onDone={onRenamed} />
        ) : (
          <span
            className="macroCell__name"
            onDoubleClick={(event) => {
              event.stopPropagation();
              onStartRename();
            }}
          >
            {macro.name || (mapped ? `Macro ${index + 1}` : "—")}
          </span>
        )}

        {(mapped || turning) && !renaming && <span className="macroCell__value">{readout}</span>}
      </div>

      {/* The bar is where a double-click puts it back: zero is the parameter's default. */}
      <div
        className="macroCell__bar"
        onDoubleClick={(event) => {
          event.stopPropagation();
          onGestureStart();
          onValue(0);
          onGestureEnd();
        }}
      >
        <span className="macroCell__fill" style={{ width: `${macro.value * 100}%` }} />
        <span className="macroCell__cap" style={{ left: `${macro.value * 100}%` }} />
      </div>
    </div>
  );
}

//==============================================================================
function RenameField({
  value, placeholder, onDone,
}: {
  value: string;
  placeholder: string;
  onDone: (name: string | null) => void;
}) {
  const [text, setText] = useState(value);
  const field = useRef<HTMLInputElement>(null);

  useEffect(() => field.current?.select(), []);

  return (
    <input
      ref={field}
      className="macroCell__rename"
      value={text}
      placeholder={placeholder}
      onPointerDown={(event) => event.stopPropagation()}
      onChange={(event) => setText(event.target.value)}
      onBlur={() => onDone(text.trim())}
      onKeyDown={(event) => {
        event.stopPropagation();
        if (event.key === "Enter") onDone(text.trim());
        if (event.key === "Escape") onDone(null);
      }}
    />
  );
}
