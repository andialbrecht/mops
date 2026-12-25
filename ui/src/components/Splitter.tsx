import { useRef } from "react";

interface Props {
  label: string;
  /** Which way the edge runs. Upright between two columns unless it says otherwise. */
  orientation?: "vertical" | "horizontal";
  /** Pixels moved since the last call, along the axis the edge moves on, which is what
      the caller clamps. */
  onDrag: (distance: number) => void;
  onReset: () => void;
}

/** The draggable edge between two docks. Four pixels wide and padded out to a hit area
    you can actually hit, which is why the border is drawn by a child rather than by the
    element itself. */
export function Splitter({ label, orientation = "vertical", onDrag, onReset }: Props) {
  const last = useRef<number | null>(null);
  const flat = orientation === "horizontal";
  const along = (event: { clientX: number; clientY: number }) => (flat ? event.clientY : event.clientX);

  return (
    <div
      className={`splitter${flat ? " splitter--flat" : ""}`}
      role="separator"
      aria-orientation={orientation}
      aria-label={label}
      tabIndex={0}
      onPointerDown={(event) => {
        if (event.button !== 0) return;

        event.currentTarget.setPointerCapture(event.pointerId);
        last.current = along(event);
      }}
      onPointerMove={(event) => {
        if (last.current === null) return;

        onDrag(along(event) - last.current);
        last.current = along(event);
      }}
      onPointerUp={() => {
        last.current = null;
      }}
      onPointerCancel={() => {
        last.current = null;
      }}
      onDoubleClick={onReset}
      onKeyDown={(event) => {
        if (event.key === (flat ? "ArrowUp" : "ArrowLeft")) onDrag(-16);
        else if (event.key === (flat ? "ArrowDown" : "ArrowRight")) onDrag(16);
        else return;

        event.preventDefault();
      }}
    >
      <span className="splitter__line" />
    </div>
  );
}
