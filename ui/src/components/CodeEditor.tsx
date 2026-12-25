import {
  createContext,
  useCallback,
  useContext,
  useEffect,
  useRef,
  type ReactNode,
} from "react";
import { Compartment, EditorState, Text, type Extension, type Range } from "@codemirror/state";
import {
  Decoration,
  EditorView,
  WidgetType,
  drawSelection,
  highlightActiveLine,
  highlightActiveLineGutter,
  keymap,
  lineNumbers,
} from "@codemirror/view";
import {
  defaultKeymap,
  history,
  historyKeymap,
  indentWithTab,
  selectAll,
} from "@codemirror/commands";
import {
  HighlightStyle,
  StreamLanguage,
  bracketMatching,
  indentUnit,
  syntaxHighlighting,
} from "@codemirror/language";
import { lua } from "@codemirror/legacy-modes/mode/lua";
import { tags } from "@lezer/highlight";
import { scriptCompletion } from "../scriptApi";
import type { DiffLine } from "../ai";
import { declaredControls } from "../controls";
import { defaultUiState, stepFontSize } from "../uiState";

/** CodeMirror insists on styling itself from JavaScript, so this is the one place in
    the UI where that happens. Every colour is still a variable out of styles.css --
    only the mapping lives here. The frame around the editor is the `.codeEditor`
    wrapper, which is why there is no border or background in this theme. */
const theme = EditorView.theme(
  {
    "&": { height: "100%" },
    "&.cm-focused": { outline: "none" },
    // The size is not here: it is the one thing about this theme somebody changes, so it
    // lives in a compartment of its own further down.
    ".cm-scroller": {
      overflow: "auto",
      fontFamily: "var(--mono)",
      lineHeight: "1.55",
    },
    ".cm-content": { padding: "8px 0" },
    ".cm-gutters": {
      border: "none",
      padding: "0 6px 0 4px",
      backgroundColor: "transparent",
      color: "var(--text-3)",
    },
    // Only while the editor is being used: an unfocused panel should not look busy.
    ".cm-activeLine, .cm-activeLineGutter": { backgroundColor: "transparent" },
    "&.cm-focused .cm-activeLine": { backgroundColor: "var(--hover)" },
    "&.cm-focused .cm-activeLineGutter": { color: "var(--text)" },
    // A block, and a still one. `1ch` is the advance width of a digit in the font the
    // scroller is set in, so it is exactly the character the cursor is standing on and
    // stays that at every size the compartment below hands out. Drawn as a translucent
    // fill rather than a solid one -- the layer sits over the text, and an opaque block
    // would hide the character being typed over.
    ".cm-cursor": {
      border: "none",
      // The half pixel CodeMirror shifts a caret left by, to centre a line on the gap
      // between two characters. A block covers a character rather than a gap.
      marginLeft: "0",
      width: "1ch",
      backgroundColor: "color-mix(in srgb, var(--accent) 55%, transparent)",
    },
    "&.cm-focused .cm-selectionBackground, .cm-selectionBackground, ::selection": {
      backgroundColor: "var(--selection)",
    },
    ".cm-matchingBracket, &.cm-focused .cm-matchingBracket": {
      outline: "none",
      backgroundColor: "var(--selection)",
    },
    ".cm-errorLine": {
      backgroundColor: "var(--error-soft)",
      boxShadow: "inset 2px 0 0 var(--error)",
    },
    // Beside the code and not of it: nothing here can be typed into.
    ".cm-controlValue": {
      marginLeft: "1.5em",
      padding: "0 6px",
      borderRadius: "3px",
      backgroundColor: "var(--accent-soft)",
      color: "var(--accent)",
      fontSize: "0.92em",
      whiteSpace: "nowrap",
      userSelect: "none",
    },
    // The completion popup, which floats like the command finder does and looks like it.
    ".cm-tooltip.cm-tooltip-autocomplete": {
      border: "1px solid var(--border-strong)",
      borderRadius: "var(--radius)",
      backgroundColor: "var(--surface-raised)",
      boxShadow: "var(--popover-shadow)",
      fontFamily: "var(--mono)",
    },
    // CodeMirror's own floor is 250px, which is most of the inspector for a list of
    // one. It may still grow past the panel and over the canvas -- that is where the
    // room is, and the popup is the thing being read while it is open.
    ".cm-tooltip.cm-tooltip-autocomplete > ul": {
      minWidth: "13em",
      maxWidth: "min(34em, 92vw)",
    },
    ".cm-tooltip-autocomplete ul li": { padding: "1px 6px" },
    ".cm-tooltip-autocomplete ul li[aria-selected]": {
      backgroundColor: "var(--selection)",
      color: "var(--text)",
    },
    ".cm-completionLabel": { color: "var(--text)" },
    ".cm-completionMatchedText": { textDecoration: "none", color: "var(--accent)" },
    // Trails the name and is cut off before it, which is the right way round: the name
    // is what is being chosen, the detail is what confirms the choice.
    ".cm-completionDetail": {
      marginLeft: "1.2em",
      fontStyle: "normal",
      color: "var(--text-3)",
    },
    ".cm-completionIcon": { color: "var(--text-3)", opacity: "1" },
  },
  { dark: true },
);

/** The usual few colours, from the stylesheet: what is a word of Lua, what is the
    script's own text, what is a number, and what mops put there for it to call. */
const highlight = HighlightStyle.define([
  { tag: tags.comment, color: "var(--code-comment)", fontStyle: "italic" },
  { tag: tags.keyword, color: "var(--code-keyword)" },
  { tag: tags.string, color: "var(--code-string)" },
  { tag: tags.number, color: "var(--code-number)" },
  { tag: tags.standard(tags.variableName), color: "var(--code-builtin)" },
  { tag: tags.invalid, color: "var(--error)" },
]);

/** On the editor rather than on the scroller, so it reaches what is drawn beside the
    code as well: the completion popup hangs off the root, and a list of names at 11 px
    over text at 24 px is the wrong way round for the person who asked for 24.

    One theme per size, kept for the life of the page. `EditorView.theme` mints a
    stylesheet, and style-mod mounts stylesheets without ever taking one down again --
    so a fresh object per keystroke would leave a dead rule behind on every press. */
const fontSizeThemes = new Map<number, Extension>();

const fontSize = (size: number) => {
  const known = fontSizeThemes.get(size);

  if (known) return known;

  const theme = EditorView.theme({ "&": { fontSize: `${size}px` } });
  fontSizeThemes.set(size, theme);

  return theme;
};

//==============================================================================
/**
 * How big the code is, everywhere it is written.
 *
 * A context rather than a prop, because none of what stands between the setting and the
 * editor -- the inspector, a parameter control, the library -- has any business knowing
 * about it, and there are three separate paths down to a `LuaEditor`. The value belongs
 * to `UiState` and is stored with the rest of the layout; this only carries it.
 */
const FontSizeContext = createContext<{
  size: number;
  setSize: (size: number) => void;
  /** Called by each editor for as long as it is on screen; the return value takes it
      back off again. What the keys below are for is code, so they only mean anything
      while some is being shown. */
  register: () => () => void;
}>({
  size: defaultUiState.editorFontSize,
  setSize: () => {},
  register: () => () => {},
});

export function EditorFontSize({
  size,
  onChange,
  children,
}: {
  size: number;
  onChange: (size: number) => void;
  children: ReactNode;
}) {
  const editors = useRef(0);

  // The listener below is installed once and outlives every size it will be asked to
  // change, so it reads the current one from here.
  const current = useRef({ size, onChange });
  current.current = { size, onChange };

  const register = useCallback(() => {
    editors.current += 1;

    return () => {
      editors.current -= 1;
    };
  }, []);

  // On the window rather than in the editor's keymap: the keys have to work when the
  // big editor has just been opened and nothing in it has been clicked yet, which is
  // exactly when somebody finds the text too small to start on.
  useEffect(() => {
    const zoom = (event: KeyboardEvent) => {
      if (editors.current === 0 || event.defaultPrevented) return;
      if (!(event.ctrlKey || event.metaKey) || event.altKey) return;

      const step =
        event.key === "+" || event.key === "="
          ? stepFontSize(current.current.size, 1)
          : event.key === "-"
            ? stepFontSize(current.current.size, -1)
            : event.key === "0"
              ? defaultUiState.editorFontSize
              : null;

      if (step === null) return;

      // Taken from the browser, which would otherwise zoom the page -- and in the plugin
      // the page is the whole editor, canvas and cables and all.
      event.preventDefault();
      current.current.onChange(step);
    };

    window.addEventListener("keydown", zoom);
    return () => window.removeEventListener("keydown", zoom);
  }, []);

  return (
    <FontSizeContext.Provider value={{ size, setSize: onChange, register }}>
      {children}
    </FontSizeContext.Provider>
  );
}

export const useEditorFontSize = () => useContext(FontSizeContext);

//==============================================================================
/**
 * What is marked in the Lua editor, for whoever wants to ask about that part of it.
 *
 * A module-level value rather than a prop threaded down through the inspector, because
 * the thing that wants it -- the assistant panel -- is nowhere near the editor in the
 * tree, and every editor that could set it is the same editor: there is one open at a
 * time, in the inspector or in the focus overlay or in the library.
 *
 * It goes empty when a selection is collapsed, which is what clicking in the code does,
 * so a stale range cannot follow somebody into a question about something else.
 */
let marked = "";
const markedListeners = new Set<(text: string) => void>();

function setMarked(text: string) {
  if (text === marked) return;

  marked = text;
  markedListeners.forEach((listener) => listener(marked));
}

export function subscribeToMarkedCode(listener: (text: string) => void): () => void {
  markedListeners.add(listener);
  listener(marked);

  return () => {
    markedListeners.delete(listener);
  };
}

export const clearMarkedCode = () => setMarked("");

//==============================================================================
/**
 * Select All, when the platform runs it over the editor's head.
 *
 * Inside the plugin on macOS the window belongs to the host, and ⌘A is one of the host
 * menu's key equivalents: AppKit matches it before the key ever reaches the page, and
 * what arrives at the web view is the `selectAll:` action. WebKit answers that by
 * selecting the contents of the focused element itself -- no key event, so nothing in
 * the keymap runs, `Mod-a` included.
 *
 * That is the whole bug, because the element does not contain the script. CodeMirror
 * draws the lines around the viewport and no more, so the platform marks the code down
 * to somewhere just past the bottom of the window and stops there -- and since the
 * editor then reads that back as the selection, typing over it or copying it takes only
 * that much. The browser preview never showed it: Chromium's select-all lands outside
 * the content and comes back as the whole document.
 *
 * `selectstart` is the one notice we get, and it is enough on its own: CodeMirror does
 * its own mouse selection and prevents the native one, so dragging, double-clicking and
 * the keyboard produce no `selectstart` here at all -- measured in both engines. One
 * arriving is therefore always the platform selecting on its own, and the answer is
 * always the same: refuse it, and select the document CodeMirror actually has.
 */
const selectAllTheDocument = EditorView.domEventHandlers({
  selectstart: (_event, view) => selectAll(view),
});

//==============================================================================
/** The engine names the chunk "script", so both compile errors and tracebacks start
    with the line the problem is on. Anything else -- a script with no process(), a
    runaway loop -- has no line to point at and simply does not light one up. */
function errorLine(message: string | undefined): number | null {
  const match = message?.match(/^script:(\d+):/);
  return match ? Number(match[1]) : null;
}

function errorDecoration(line: number | null) {
  if (line === null) return [];

  return EditorView.decorations.of((view) => {
    if (line < 1 || line > view.state.doc.lines) return Decoration.none;

    return Decoration.set([
      Decoration.line({ class: "cm-errorLine" }).range(view.state.doc.line(line).from),
    ]);
  });
}

/** What a control is set to, after the line that declares it. */
class ControlValue extends WidgetType {
  constructor(readonly text: string) {
    super();
  }

  eq(other: ControlValue) {
    return other.text === this.text;
  }

  toDOM() {
    const mark = document.createElement("span");
    mark.className = "cm-controlValue";
    mark.textContent = this.text;
    mark.title = "Where this control stands";
    return mark;
  }
}

function valueDecorations(values: Record<string, string> | undefined): Extension {
  if (!values || Object.keys(values).length === 0) return [];

  return EditorView.decorations.compute(["doc"], (state) =>
    Decoration.set(
      declaredControls(state.doc.toString()).flatMap(({ id, line }) =>
        values[id]
          ? [Decoration.widget({ widget: new ControlValue(values[id]), side: 1 }).range(state.doc.line(line).to)]
          : [],
      ),
    ),
  );
}

/** Written the way the platform writes it, since it is a reminder rather than a label. */
/** What it means everywhere else, so it means it here too. */
export const saveShortcut = /Mac|iP(hone|ad)/.test(navigator.userAgent) ? "⌘S" : "Ctrl+S";

/** What the keys mean here. The patch editor applies; the library editor saves.
    Whichever is missing simply does not take the key, and it goes on to the window. */
export interface EditorShortcuts {
  apply?: () => void;
  save?: () => void;
}

interface EditorProps {
  value: string;
  error?: string;
  /** Set where this editor is the reason the screen it is on exists. Without it the code
      sits there unfocused until it is clicked, and every key the editor binds means what
      the browser would have done instead -- Ctrl+A selects the page rather than the
      script, which stops at the last line CodeMirror has drawn and looks like a select-all
      that gave up just past the bottom of the window. */
  autoFocus?: boolean;
  /** To be read: the cursor and copying work, typing does not. */
  readOnly?: boolean;
  /** Where the controls stand, by parameter id: written after the line that declares
      each, so which line makes which knob is something to see rather than to work out. */
  values?: Record<string, string>;
  onChange?: (value: string) => void;
  shortcuts?: EditorShortcuts;
}

/**
 * Lua in a box, and nothing around it.
 *
 * Apart from this file the UI never touches CodeMirror, so both places that write a
 * script -- the one in the patch and the one in the library -- get the same editor with
 * the same completion, the same highlighting and the same error line.
 */
export function LuaEditor({ value, error, autoFocus, readOnly, values, onChange, shortcuts }: EditorProps) {
  const host = useRef<HTMLDivElement | null>(null);
  const view = useRef<EditorView | null>(null);
  const errorSlot = useRef(new Compartment());
  const valueSlot = useRef(new Compartment());
  const sizeSlot = useRef(new Compartment());

  const { size, register } = useEditorFontSize();

  // The size the editor is built with, and only that: every later one arrives through
  // the effect further down.
  const mountedAt = useRef(size);

  // What makes the zoom keys mean something: they are the provider's, and they are only
  // worth taking from the browser while there is code to make bigger.
  useEffect(() => register(), [register]);

  // The extensions below outlive any single render, so they read their callbacks from
  // here rather than closing over the ones they were created with.
  const onChangeRef = useRef(onChange);
  onChangeRef.current = onChange;

  const shortcutsRef = useRef(shortcuts);
  shortcutsRef.current = shortcuts;

  /** Taken only when there is something to do with it: a key nobody bound has to fall
      through to whatever CodeMirror or the browser would have done with it. */
  const bind = (run: (keys: EditorShortcuts) => (() => void) | undefined) => () => {
    const action = run(shortcutsRef.current ?? {});

    if (action === undefined) return false;

    action();
    return true;
  };

  useEffect(() => {
    const editor = new EditorView({
      parent: host.current ?? undefined,
      state: EditorState.create({
        // Seeded once on purpose; later changes arrive through the effects below.
        doc: value,
        extensions: [
          lineNumbers(),
          highlightActiveLine(),
          highlightActiveLineGutter(),
          // A rate of zero is no blink at all: the block above is a thing to look at
          // rather than a line to find, and something flashing beside the code is one
          // more moving thing on a screen that already has the canvas on it.
          drawSelection({ cursorBlinkRate: 0 }),
          history(),
          bracketMatching(),
          indentUnit.of("  "),
          EditorState.tabSize.of(2),
          // Ahead of the default keymap, which binds Mod-Enter to inserting a line.
          // Mod-S is ahead of the browser, which would offer to save the page.
          keymap.of([
            { key: "Mod-Enter", run: bind((keys) => keys.apply) },
            { key: "Mod-s", preventDefault: true, run: bind((keys) => keys.save) },
          ]),
          keymap.of([...defaultKeymap, ...historyKeymap, indentWithTab]),
          selectAllTheDocument,
          // Wrapped rather than scrolled sideways: the middle of the window narrows as
          // docks open, and a line that leaves the screen is a line nobody reads.
          EditorView.lineWrapping,
          StreamLanguage.define(lua),
          syntaxHighlighting(highlight),
          scriptCompletion(),
          // Ahead of the theme, which is what puts it last in the stylesheet and so wins
          // a tie: CodeMirror mounts these in reverse. Nothing ties today -- the theme
          // says nothing about size on purpose -- and this keeps it that way if it ever
          // does again.
          sizeSlot.current.of(fontSize(mountedAt.current)),
          theme,
          errorSlot.current.of(errorDecoration(errorLine(error))),
          valueSlot.current.of(valueDecorations(values)),
          // Still a place focus can be: Backspace in it must not reach the canvas, and
          // code that cannot be selected cannot be copied.
          EditorState.readOnly.of(readOnly === true),
          EditorView.updateListener.of((update) => {
            if (update.docChanged) onChangeRef.current?.(update.state.doc.toString());

            if (update.selectionSet || update.docChanged) {
              const { from, to } = update.state.selection.main;
              setMarked(from === to ? "" : update.state.sliceDoc(from, to));
            }
          }),
        ],
      }),
    });

    view.current = editor;

    return () => {
      editor.destroy();
      view.current = null;

      // The editor this belonged to has gone; whatever was marked in it is not marked
      // anywhere any more.
      setMarked("");
    };
  }, []);

  // When it appears, and when code that was beside the canvas is given the middle. Going
  // back there gives the keys back to the canvas.
  useEffect(() => {
    if (autoFocus) view.current?.focus();
    else if (view.current?.hasFocus) view.current.contentDOM.blur();
  }, [autoFocus]);

  useEffect(() => {
    const editor = view.current;

    if (editor === null || value === editor.state.doc.toString())
      return;

    // Only reached when the text changed somewhere other than in this editor -- the
    // host loaded a different patch. Typing never gets here, so the cursor stays put.
    editor.dispatch({ changes: { from: 0, to: editor.state.doc.length, insert: value } });
  }, [value]);

  useEffect(() => {
    view.current?.dispatch({
      effects: errorSlot.current.reconfigure(errorDecoration(errorLine(error))),
    });
  }, [error]);

  // Compared by what it says: the record is built anew on every render.
  const valuesKey = JSON.stringify(values ?? {});

  useEffect(() => {
    view.current?.dispatch({ effects: valueSlot.current.reconfigure(valueDecorations(JSON.parse(valuesKey))) });
  }, [valuesKey]);

  useEffect(() => {
    const editor = view.current;

    if (editor === null) return;

    editor.dispatch({ effects: sizeSlot.current.reconfigure(fontSize(size)) });

    // Every line just changed height, and CodeMirror decides what to draw from the
    // heights it measured last. Asking it to look again is what keeps the scrollbar
    // and the cursor where the text now is.
    editor.requestMeasure();
  }, [size]);

  return <div className="codeEditor" ref={host} />;
}

//==============================================================================
/** Lines a proposal takes out, drawn where they were: between the lines around them, and
    not part of the text -- there is nothing to put a cursor in, since they are going. */
class RemovedLines extends WidgetType {
  constructor(readonly lines: string[]) {
    super();
  }

  eq(other: RemovedLines) {
    return other.lines.length === this.lines.length && other.lines.every((line, at) => line === this.lines[at]);
  }

  toDOM() {
    const block = document.createElement("div");
    block.className = "cm-reviewRemoved";
    block.setAttribute("aria-label", `${this.lines.length} line${this.lines.length === 1 ? "" : "s"} removed`);

    for (const line of this.lines) {
      const row = document.createElement("div");
      // A blank line taken out is still a line taken out, and an empty div has no height.
      row.textContent = line.length > 0 ? line : " ";
      block.appendChild(row);
    }

    return block;
  }

  get estimatedHeight() {
    return -1;
  }
}

/** The diff as decorations over the proposed script, and where each change is in it.
    The proposed text is the document -- it is what accepting puts here -- so added lines
    are lines of it, lit, and removed ones are blocks between them. */
function reviewMarks(doc: Text, lines: DiffLine[]) {
  const marks: Range<Decoration>[] = [];
  const changes: number[] = [];
  let line = 1;
  let removed: string[] = [];
  let inChange = false;

  const at = () => (line <= doc.lines ? doc.line(line).from : doc.length);

  const flush = (side: number) => {
    if (removed.length === 0) return;

    marks.push(Decoration.widget({ widget: new RemovedLines(removed), block: true, side }).range(at()));
    removed = [];
  };

  for (const entry of lines) {
    if (entry.kind === "same") {
      flush(-1);
      inChange = false;
      line += 1;
      continue;
    }

    if (!inChange) changes.push(at());
    inChange = true;

    if (entry.kind === "removed") {
      removed.push(entry.text);
      continue;
    }

    flush(-1);
    marks.push(Decoration.line({ class: "cm-reviewAdded" }).range(at()));
    line += 1;
  }

  // Taken off the end: after the last line rather than before a line that is not there.
  flush(1);

  return { marks: Decoration.set(marks, true), changes };
}

interface ReviewProps {
  /** The proposed script, and the diff from what is in the editor now to it. */
  source: string;
  lines: DiffLine[];
  /** Which change to bring into view. Changing it scrolls there; it is a request, not a
      state this keeps. */
  change: number;
}

/**
 * A proposed script, read rather than written: the same highlighting, the same size and
 * the same line numbers as the editor it stands in for, with what would change lit and
 * what would go struck through between the lines.
 *
 * Read-only, all of it. What is offered is decided on as a whole -- Accept puts this text
 * in, Discard leaves the script as it was -- and a diff that could be typed into would be
 * a third thing, neither the script nor the offer.
 */
export function ReviewEditor({ source, lines, change }: ReviewProps) {
  const host = useRef<HTMLDivElement | null>(null);
  const view = useRef<EditorView | null>(null);
  const changes = useRef<number[]>([]);
  const sizeSlot = useRef(new Compartment());

  const { size, register } = useEditorFontSize();
  const mountedAt = useRef(size);

  useEffect(() => register(), [register]);

  useEffect(() => {
    const review = reviewMarks(Text.of(source.split("\n")), lines);
    changes.current = review.changes;

    const editor = new EditorView({
      parent: host.current ?? undefined,
      state: EditorState.create({
        doc: source,
        extensions: [
          lineNumbers(),
          EditorState.readOnly.of(true),
          EditorView.editable.of(false),
          EditorView.lineWrapping,
          StreamLanguage.define(lua),
          syntaxHighlighting(highlight),
          sizeSlot.current.of(fontSize(mountedAt.current)),
          theme,
          EditorView.decorations.of(review.marks),
        ],
      }),
    });

    view.current = editor;

    return () => {
      editor.destroy();
      view.current = null;
    };
  }, [source, lines]);

  useEffect(() => {
    const editor = view.current;
    const position = changes.current[change];

    if (editor === null || position === undefined) return;

    editor.dispatch({ effects: EditorView.scrollIntoView(position, { y: "center" }) });
  }, [change, source, lines]);

  useEffect(() => {
    const editor = view.current;

    if (editor === null) return;

    editor.dispatch({ effects: sizeSlot.current.reconfigure(fontSize(size)) });
    editor.requestMeasure();
  }, [size]);

  return <div className="codeEditor codeEditor--review" ref={host} />;
}
