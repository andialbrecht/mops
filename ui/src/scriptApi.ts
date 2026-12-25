/**
 * What a script may say, written down so the editor can complete it.
 *
 * The UI never runs Lua, so there is nothing to ask: this list is kept in step by hand
 * with the prelude (`src/engine/ScriptPrelude.cpp`) and the globals the node installs
 * (`src/engine/ScriptNode.cpp`). A name added to the API is added here too, and the
 * detail beside it is the one line the popup has room for.
 */

import {
  autocompletion,
  type Completion,
  type CompletionContext,
  type CompletionResult,
} from "@codemirror/autocomplete";
import { syntaxTree } from "@codemirror/language";

/** Written as a table of name → detail, because that is what these are. */
function named(type: string, spec: Record<string, string>): Completion[] {
  return Object.entries(spec).map(([label, detail]) => ({ label, type, detail }));
}

function keywords(...names: string[]): Completion[] {
  return names.map((label) => ({ label, type: "keyword" }));
}

//==============================================================================
const globals: Completion[] = [
  ...named("constant", {
    whole: "4 beats",
    half: "2 beats",
    quarter: "1 beat",
    eighth: "0.5",
    sixteenth: "0.25",
    thirty_second: "0.125",
    bar: "follows the time signature",
    lookahead: "how far ahead you may schedule",
  }),

  ...named("constant", {
    min2: "1 semitone",
    maj2: "2",
    min3: "3",
    maj3: "4",
    fourth: "5",
    tritone: "6",
    fifth: "7",
    min6: "8",
    maj6: "9",
    min7: "10",
    maj7: "11",
    octave: "12",
  }),

  ...named("constant", {
    ppp: "velocity 16",
    pp: "32",
    p: "48",
    mp: "64",
    mf: "80",
    f: "96",
    ff: "112",
    fff: "127",
  }),

  ...named("constant", {
    modwheel: "controller 1",
    breath: "2",
    foot: "4",
    volume: "7",
    balance: "8",
    pan: "10",
    expression: "11",
    sustain: "64",
    portamento: "65",
    sostenuto: "66",
    soft_pedal: "67",
    legato: "68",
    all: "channel 0 — every channel",
  }),

  ...named("constant", {
    rarely: "odds 0.1",
    sometimes: "0.3",
    often: "0.7",
  }),

  ...named("function", {
    log: "log(...) to the node console — arguments joined with a space",
    clamp: "clamp(v, lo, hi)",
    note_number: 'note_number("C#3") → 61',
    note_name: 'note_name(61) → "C#3"',
    ms: "milliseconds, as beats",
    sec: "seconds, as beats",
    scale: 'scale(root, "dorian")',
    progression: "progression(text) — a chord chart, read as a form",
    random: "random(), random(n), random(lo, hi)",
    chance: "chance(sometimes) — true that often; bare, a coin",
    wander: "wander(), wander(n), wander(lo, hi) — a walk; .step(x) is how far",
    rest: "rest(d) — wait, in the music",
    every: "every(d) — the grid, as a for loop",
    now: "where the script is on the timeline",
    line: 'line(body), or line("name", body) — a gesture; named, it can be stopped',
    stop: 'stop("bass") — a part, or a named line',
    running: 'running("bass")',
    pass: "on.other = pass",
    drop: "on.cc = drop",
  }),

  ...named("class", {
    Knob: "a value, 0…1 unless told",
    Toggle: "a checkbox, reads back boolean",
    Choice: "a dropdown, reads back string",
    Note: "0…127, shown C-2…G8",
    Channel: "1…16, all for every channel",
    Controller: "0…127, shown by name",
    Text: "a string, not automatable",
    TextArea: "several lines of text, read once",
  }),

  ...named("namespace", {
    on: "the callbacks",
    part: "the voices of the piece",
    emit: "the emitters",
    ramp: "emit, over time",
    params: "what this script declares",
    node: "what this node is",
    transport: "where the host is",
    chord: "interval lists",
    coroutine: "",
    math: "",
    string: "",
    table: "",
    utf8: "",
  }),

  ...named("function", {
    ipairs: "",
    pairs: "",
    next: "",
    select: "",
    type: "",
    tostring: "",
    tonumber: "",
    error: "",
    assert: "",
    pcall: "",
    setmetatable: "",
    getmetatable: "",
  }),

  ...keywords(
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto",
    "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true",
    "until", "while",
  ),
];

//==============================================================================
/** What follows a dot, for the tables the API owns. Anything else is either a handler's
    parameter (see below) or completes nothing at all, which is the point: a list that
    guesses is worse than no list. */
const members: Record<string, Completion[]> = {
  on: named("property", {
    note: "a note-on",
    release: "the matching note-off",
    cc: "",
    bend: "",
    touch: "channel or poly aftertouch",
    program: "",
    other: "anything not claimed above",
    block: "once per block, last resort",
    param: "after compile, and on a change",
    start: "transport started",
    reset: "stopped, relocated or rebuilt",
    signal: "a value arrived on an inlet",
    note_end: "a note you tagged has ended",
  }),

  emit: named("function", {
    note: "{ pitch, dur, vel, at, chan, port, tag }",
    note_on: "{ pitch, vel, at, chan, port }",
    note_off: "{ pitch, vel, at, chan, port }",
    cc: "{ number, value, at, chan, port }",
    bend: "{ value, at, chan, port }",
    touch: "{ value, pitch, at, chan, port }",
    program: "{ number, at, chan, port }",
    signal: '{ outlet = "name", value, at }',
  }),

  ramp: named("function", {
    cc: "{ number, from, to, over, curve, at, chan, port }",
    bend: "{ from, to, over, curve, at, chan, port }",
    touch: "{ from, to, over, curve, pitch, at, chan, port }",
    signal: '{ outlet = "name", from, to, over, curve, at }',
    stop: "stop({ number, pitch, chan, outlet }), or stop() for all of them",
  }),

  transport: named("property", {
    playing: "is the host running",
    bpm: "",
    beat: "position on the host timeline",
    sig_num: "time signature numerator",
    sig_den: "time signature denominator",
    sample_rate: "",
  }),

  chord: named("constant", {
    maj: "0 4 7",
    min: "0 3 7",
    dim: "0 3 6",
    aug: "0 4 8",
    maj7: "0 4 7 11",
    min7: "0 3 7 10",
    dom7: "0 4 7 10",
    sus2: "0 2 7",
    sus4: "0 5 7",
  }),

  node: named("property", {
    name: "what the library calls it",
    category: "which group it sits in",
    about: "the library tooltip",
    inputs: "port names",
    outputs: "port names",
    role: '"source" or "sink"',
    inlets: "signal ports it listens on",
    outlets: "signal ports it announces on",
  }),

  random: named("function", {
    seed: "same bar, same notes",
    low: 'leans low — random.low(lo, hi, "strong")',
    high: 'leans high — random.high(lo, hi, "strong")',
    mid: 'leans on the middle — the bell',
  }),

  rest: named("function", { to: "until the next multiple of x" }),

  math: named("function", {
    abs: "", ceil: "", floor: "", max: "", min: "", sqrt: "", fmod: "",
    tointeger: "", type: "", pi: "", huge: "",
  }),

  table: named("function", { insert: "", remove: "", concat: "", sort: "", unpack: "" }),

  string: named("function", {
    format: "", rep: "", sub: "", upper: "", lower: "", find: "", gsub: "", match: "",
  }),
};

/** What a handler is handed. Which fields a name has is settled by the handler it is
    the parameter of, so this needs no guessing -- and a name whose handler cannot be
    found completes nothing rather than the union of every event there is. */
const fields: Record<string, Completion[]> = {
  note: named("property", {
    pitch: "the note number",
    vel: "velocity",
    chan: "channel",
    at: "beats into the block",
    down: "is the key still held",
    port: "which output it leaves by",
  }),

  release: named("property", {
    pitch: "the pitch it came in on",
    vel: "release velocity",
    chan: "channel",
    at: "beats into the block",
    held: "how long the note was down",
    port: "which output it leaves by",
  }),

  cc: named("property", {
    number: "controller number",
    value: "0…127",
    chan: "channel",
    at: "beats into the block",
    port: "which output it leaves by",
  }),

  bend: named("property", {
    value: "−8192…8191, raw",
    chan: "channel",
    at: "beats into the block",
    port: "which output it leaves by",
  }),

  touch: named("property", {
    value: "0…127",
    pitch: "nil for channel pressure",
    chan: "channel",
    at: "beats into the block",
    port: "which output it leaves by",
  }),

  program: named("property", {
    number: "program number",
    chan: "channel",
    at: "beats into the block",
    port: "which output it leaves by",
  }),

  other: named("property", {
    status: "",
    data1: "",
    data2: "",
    chan: "channel",
    at: "beats into the block",
    port: "which output it leaves by",
  }),

  step: named("property", {
    index: "steps along the host timeline",
    bar: "counting from 1",
    beat_in_bar: "counting from 1",
    phase: "through the bar, 0 at the line",
    grid: "the division this step belongs to",
  }),

  signal: named("property", {
    inlet: "the inlet it arrived on",
    from: "the name of the node that sent it",
    outlet: "the outlet it left by, as the sender calls it",
    value: "the number that was sent",
    at: "beats into the block",
  }),

  note_end: named("property", {
    tag: "the name it was emitted under",
    pitch: "what it was sounding",
    chan: "channel",
    port: "which output it left by",
    why: '"dur", "gate" or "off"',
  }),
};

/** Both spellings of a handler, since both are ordinary Lua. */
const handlerPattern = /function\s+on\.(\w+)\s*\(\s*(\w*)|\bon\.(\w+)\s*=\s*function\s*\(\s*(\w*)/g;

/** The two shapes a grid step is bound in: `for s in every(d)` and `every(d, function(s)`.
    The second wants the *inline* function rather than a division function, which is why
    the parameter has to be named -- `every(function() … end, function(s)` skips the first
    and finds the second. Both hand over the same object, so both mean the `step` group. */
const gridPattern = /\bfor\s+(\w+)\s+in\s+every\s*\(|\bevery\s*\([\s\S]*?function\s*\(\s*(\w+)/g;

function handlerFields(doc: string, pos: number, name: string): Completion[] | undefined {
  const above = doc.slice(0, pos);

  let kind: string | undefined;
  let parameter: string | undefined;
  let opened = -1;

  // The last one opened above the cursor, whichever kind it was. Where it closes is not
  // tracked: being offered a note's fields a line below the handler that ended is not a
  // mistake worth code.
  for (const match of above.matchAll(handlerPattern)) {
    opened = match.index ?? 0;
    kind = match[1] ?? match[3];
    parameter = match[2] ?? match[4];
  }

  for (const match of above.matchAll(gridPattern)) {
    if ((match.index ?? 0) < opened) continue;

    opened = match.index ?? 0;
    kind = "step";
    parameter = match[1] ?? match[2];
  }

  if (kind === undefined || parameter !== name) return undefined;

  // on.block is handed the transport table itself.
  return kind === "block" ? members.transport : fields[kind];
}

/** The one completion that belongs inside a string, since a scale is named by one. */
const scales = named("string", {
  major: "0 2 4 5 7 9 11",
  minor: "0 2 3 5 7 8 10",
  harmonic_minor: "0 2 3 5 7 8 11",
  melodic_minor: "0 2 3 5 7 9 11",
  dorian: "0 2 3 5 7 9 10",
  phrygian: "0 1 3 5 7 8 10",
  lydian: "0 2 4 6 7 9 11",
  mixolydian: "0 2 4 5 7 9 10",
  locrian: "0 1 3 5 6 8 10",
  major_pentatonic: "0 2 4 7 9",
  minor_pentatonic: "0 3 5 7 10",
  blues: "0 3 5 6 7 10",
  whole_tone: "0 2 4 6 8 10",
  chromatic: "every semitone",
  lydian_dominant: "0 2 4 6 7 9 10",
  lydian_augmented: "0 2 4 6 8 9 11",
  altered: "0 1 3 4 6 8 10",
  half_whole: "0 1 3 4 6 7 9 10",
  whole_half: "0 2 3 5 6 8 9 11",
});

/** The other completion that belongs inside a string: the shape a ramp travels in. */
const curves = named("string", {
  linear: "a straight line",
  ease_in: "slow to leave, arrives fast",
  ease_out: "leaves fast, settles in",
  ease: "slow at both ends",
});

//==============================================================================
/** `params.` is the one table whose keys the script itself decides, so they are read
    back out of the script rather than listed above. */
function declared(doc: string): Completion[] {
  const names = new Set<string>();

  for (const [, name] of doc.matchAll(/\bparams\.([A-Za-z_]\w*)\s*=/g)) names.add(name);

  return [...names].map((label) => ({ label, type: "property", detail: "declared here" }));
}

/** Names the script uses that the API has never heard of -- its own locals. Nothing is
    known about them, so they sort below everything that carries a meaning. */
function ownWords(doc: string, pos: number): Completion[] {
  const seen = new Set(globals.map((option) => option.label));
  const out: Completion[] = [];

  for (const match of doc.matchAll(/[A-Za-z_]\w*/g)) {
    const name = match[0];

    // The half-typed word under the cursor is not a suggestion. Another occurrence of
    // the same name elsewhere still is, which is exactly what makes this useful.
    if (match.index <= pos && pos <= match.index + name.length) continue;
    if (seen.has(name)) continue;

    seen.add(name);
    out.push({ label: name, type: "variable", boost: -1 });
  }

  return out;
}

/** Every case completes the word being typed, so where that word starts is the same
    question each time. The empty word opens the popup only where what comes before it
    has already said what follows -- a dot, or the quote a scale is named in. Otherwise
    it waits to be asked, since a list of the whole API is not an answer to nothing. */
function from(
  context: CompletionContext,
  options: Completion[],
  announced = false,
): CompletionResult | null {
  const word = context.matchBefore(/\w*/);

  if (word === null) return null;
  if (word.from === word.to && !announced && !context.explicit) return null;

  return { from: word.from, options, validFor: /^\w*$/ };
}

function complete(context: CompletionContext): CompletionResult | null {
  // Asked before the guard below, which is what sends every other completion away from
  // the inside of a string.
  if (context.matchBefore(/\bscale\s*\(\s*[^,()]*,\s*["']\w*$/) !== null)
    return from(context, scales, true);

  if (context.matchBefore(/\bcurve\s*=\s*["']\w*$/) !== null) return from(context, curves, true);

  const token = syntaxTree(context.state).resolveInner(context.pos, -1).name;

  if (token === "comment" || token === "string") return null;

  const dotted = context.matchBefore(/\w+\.\w*$/);

  if (dotted !== null) {
    const doc = context.state.doc.toString();
    const table = dotted.text.slice(0, dotted.text.indexOf("."));
    const options =
      table === "params" ? declared(doc) : members[table] ?? handlerFields(doc, context.pos, table);

    return options !== undefined ? from(context, options, true) : null;
  }

  return from(context, [...globals, ...ownWords(context.state.doc.toString(), context.pos)]);
}

/** Ctrl-Space asks for it; typing a word opens it on its own. */
export function scriptCompletion() {
  return autocompletion({ override: [complete] });
}
