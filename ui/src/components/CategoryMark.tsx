/**
 * What kind of node something is: a small drawn mark, in the family's colour.
 *
 * The mark carries it and the colour helps. A hue alone says nothing to somebody who
 * cannot tell two of them apart, and ten hues are more than anybody remembers -- so the
 * marks are taken from where the families come from: a sharp for pitch, a hairpin for
 * dynamics, a fermata for time. The colour is the stylesheet's, by family; a family mops
 * has no mark for is drawn as a script, which is what it is.
 */

const marks: Record<string, string> = {
  // A bar line with an arrow through it: in, or out.
  "I/O": "M2 2v8 M4.5 6h6.5 M8.5 3.5 11 6 8.5 8.5",
  // A sharp.
  Pitch: "M4.5 1.5v9 M7.5 1.5v9 M2 4.8l8-1.3 M2 8.5l8-1.3",
  // A crescendo hairpin.
  Dynamics: "M11 2.5 1.5 6 11 9.5",
  // A fermata: hold this for as long as it takes.
  Time: "M1.5 8.5a4.5 4.5 0 0 1 9 0 M6 8.2v.6",
  // The three on a die.
  Chance: "M2.8 2.8h.1 M6 6h.1 M9.2 9.2h.1",
  // A fork in the road.
  Routing: "M6 11V6.5 M6 6.5 2 1.5 M6 6.5l4-5",
  // A funnel.
  Filter: "M1.5 2h9L7 6.5V10H5V6.5z",
  // A knob, pointing somewhere.
  Control: "M6 1.8a4.2 4.2 0 1 1 0 8.4 4.2 4.2 0 1 1 0-8.4z M6 6 8.3 3.7",
  // A plain ring: it is for something, and that something is plain.
  Utility: "M6 3.5a2.5 2.5 0 1 1 0 5 2.5 2.5 0 1 1 0-5z",
};

/** Braces: a script, whatever it says it is about. */
const fallback = "M4.5 1.5c-1.5 0-1.5 1-1.5 2.2S2.5 6 1.5 6c1 0 1.5.6 1.5 2.3s0 2.2 1.5 2.2 M7.5 1.5c1.5 0 1.5 1 1.5 2.2S9.5 6 10.5 6c-1 0-1.5.6-1.5 2.3s0 2.2-1.5 2.2";

export function CategoryMark({ category }: { category: string }) {
  return (
    <svg
      className="categoryMark"
      data-category={category in marks ? category : "Scripts"}
      viewBox="0 0 12 12"
      width="12"
      height="12"
      aria-hidden="true"
    >
      <path d={marks[category] ?? fallback} />
    </svg>
  );
}
