# What is already settled, and why

Read this before writing a finding. Most inconsistencies are one of these decisions being
re-opened by somebody who did not know it had been closed, and the strongest thing a
review can say is which one, and what the reason was. This file is the record of the
settled API decisions alongside `docs/content/script-api.md` (the manual) and `AGENTS.md`
(the layers and runtime invariants). Where they disagree, the engine wins and one of them
is a bug.

## What prior art settled

Surveying existing MIDI/music scripting APIs (Scripter, KSP, HALion, Falcon, HISE, Mozaic,
GPScript, JSFX, ChucK, Sonic Pi and others) left eight clear lessons this API stands on:

- **Named per-message callbacks** (`on.note`, `on.release`, `on.cc`) beat manual block
  dispatch boilerplate.
- **Hanging notes are bug #1** — solved by auto-passing handled events and requiring `dur`
  on `emit.note` (with `dur = "gate"`, taken from Kontakt's `play_note`).
- **Stranded note-offs on transpose/reroute are bug #2** — solved in C++ by `NoteRouter`,
  never re-implemented per script in Lua.
- **Beat-relative scheduling beats milliseconds** — millisecond timing breaks the moment
  tempo moves.
- **Generative work needs named parts**, not anonymous threads (Sonic Pi's core lesson:
  starting the bass part twice is a mistake).
- **Musical vocabulary as plain numbers** closes the gap other APIs leave open (`fifth`,
  `eighth`, `mf` instead of raw `7`, `0.5`, `80`).
- **Declarative controls** (`params.x = Knob(...)`) beat hand-built UI code.
- **Thread/resource limits belong in the runtime** (4 MB heap cap, instruction budget),
  not merely warnings in a manual.

---

## The shape

**Passthrough is a cable, not a script setting.** An event with no handler does not come
out. The opposite default was drafted first and rejected: mops is a graph, so `MIDI IN →
MIDI OUT` already *means* passthrough, and a node saying it too gives every unhandled
event twice in any patch with a dry path beside a processed one.

**An empty handler is a no-op, not a black hole.** `function on.note(n) end` passes notes
unchanged. This is the deliberate difference from Logic's `HandleMIDI`, where a forgotten
`send()` is the most common bug in the whole product. You never have to remember to send.

**`on.other = pass` is a complete pass-through node.** Any event with no handler of its
own falls through to `on.other` wearing its raw form — `scripts/through.lua` is that one
line. Writing `on.cc = pass`, `on.bend = pass` and three more beside it is redundant, not
thorough.

**Mutate the event, or `return false`. Nothing else.** No `send`, no `ignore`, no clone,
no event constructor. The list of things that can happen to an event you were handed is
meant to be short enough to hold in your head.

## Notes

**A note is one thing, not two.** `emit.note` requires `dur`, so a generated note cannot
hang; `dur = "gate"` ties it to the note being handled. The engine owns the pairing, and
`NoteRouter` makes a transposed or rerouted note-off follow its note-on. This is the one
idea taken wholesale from Kontakt (`play_note(..., duration)`), and it is the answer to
the number-one and number-two bugs in every API surveyed.

**Owning the pairing is a rung you step down to, not the default.** Mutate the event,
replace it (`emit.note`), or own the pairing (`emit.note_on` / `emit.note_off`) — each
rung costs a guarantee. Scripts that own the pairing are the ones that have produced
stuck notes here.

**A gesture's `n` is a frozen snapshot.** `n.down` does not update inside a gesture; only
the handler's own rests see it live. Pinned by `gestureNDownIsFrozen` in
`tests/ExampleTests.cpp`.

**The first rest commits the event.** `return false` after a rest is an error naming the
line, and writing to `n` after a rest is an error: from the commit point on it is a
private read-only copy.

## Time

**Beats, everywhere, written in note values.** `quarter` is 1. `ms()` and `sec()` are
doorways into beats, not a second unit — they need a tempo, so they are not available at
the top level. Millisecond scheduling breaks the moment the tempo moves, which is the
survey's clearest lesson.

**There is no global grid.** `every(d)` is the grid: a `for` loop in a part, or
`every(d, function(s) … end)` at the top level, several at different divisions is
polyrhythm. The older `on.step` and global `step` were removed because a global steers a
callback from afar, forces modulo rate-division, and invites parameter shadowing (like
`on.step(sixteenth)`). No `every("name", d, fn)` either — `part` already names voices.

**Parts are declared, not started.** `function part.bass() … end`, and the engine starts
it with the transport, in declaration order — parts draw from the node's one random
sequence, so a bounce is repeatable only if they start in the order they were written.
`line()` is the anonymous gesture, a convenience rather than an idiom.

**Scheduled callbacks are rejected, not deferred.** No `after(d, fn)`, no timers, no
`SetTimer`. A line does the same job with fewer concepts and more power.

**Absolute timeline positions** ("at bar 33") are not in yet, because they need a policy
for what happens when the playhead is already past, or loops over it. `rest.to` covers
"at the next bar line", which is what has been asked for.

**`transport.beat` is the block's start**, refreshed once per block. A line woken by
`rest.to` on a bar line wakes *mid*-block, so arithmetic on `transport.beat` there can
read a hair early. Behaviour, by design; `now()` is the honest question.

## Names

**The name is the number.** `fifth` is `7`, `eighth` is `0.5`, `mf` is `80`, `sustain` is
`64`, `all` is `0`. Not wrappers, not enums — arithmetic keeps working and `quarter / 3`
is a triplet because division is division.

**Names go in, numbers come out.** A pitch may be written `"C3"` anywhere a pitch is
expected; `n.pitch` and `params.root` are always numbers. One representation to compute
with, several to write with, never the reverse.

**Pitches are the only quoted form**, because `C#3` and `C-1` are not legal Lua
identifiers and inventing a spelling (`Cs3`, `Cm1`) puts a name in the API that appears
in no score ever printed.

**Middle C is C3 = 60** (Steinberg/Yamaha, since mops was built against Cubase). The
octave offset is a plugin setting, never a script one.

**Intervals are spelled out**: `min3`, `maj3`, never `m3`/`M3`. A case-sensitive
one-letter difference between a minor and a major third compiles, runs and sounds almost
right, which is the worst kind of mistake.

**`p` and `f` are a knowingly accepted namespace risk.** They shadow harmlessly with
`local`, and `dyn.mf` would lose the entire reason for having them.

**One word for one thing**: `log` and not `print`, `emit` and not `send`, `transport` and
not `ctx`, `pitch` and not `data1`, and the parameters a script declares rather than four
fixed knobs.

## Parameters

**One control per assignment, and the constructor names the kind.**
`params.x = Knob("Label").range(…)`. A nested table literal was drafted first and
rejected on three counts, of which the third settles it alone: Lua defines no iteration
order for string keys, so a table could not give the inspector a deterministic layout.
`__newindex` records the order.

**Read a parameter inside the handler.** At the top level you capture the default once
and the control does nothing for the rest of its life. A text parameter read at the top
level is `0`, because the node harvests text after the first run.

**`.` and `:` are both accepted and mean the same thing.** Confusing them is the most
common mistake a newcomer to Lua makes and the error it produces explains nothing. A
builder that finds its own builder as the first argument ignores it. Documented style is
`.`.

**Text controls rebuild the node.** A `Text` or `TextArea` is in `structureSignature`
beside the script body, and is read once. That is the same idea as a stateless script,
arrived at from the other end.

## Vocabulary

**A scale is an object indexed by degree**; the octave wrapping is its job, wrapping in
both directions. That is the whole reason it is an object and not a list of semitones.

**Chords are data, not a symbol parser.** Interval lists you iterate. Parsing
`"Cmin7b5/Eb"` — a chord *name*, on its own — is a rabbit hole with no bottom, and there
is still no `chord.parse`.

**A chord chart is notation, and notation is read.** `progression(text)` parses a lead
sheet, because a chart answers what an interval list cannot: which chord starts where, how
long the notation holds it, which bar it is in. The decision above was aimed at chord
names and stands there; this is the case it did not cover. Settled after two scripts had
shipped the same sixty-line suffix parser (`walk.lua`, `ride.lua`) and the assistant, with
no chart in the language, invented tables of semitones instead. The bottom of the hole is
the lead sheet: a suffix outside that vocabulary is a dominant seventh and says so.

**Vocabulary is what no cable can say.** A scale quantiser applied to a stream is a node;
"the fifth degree of D dorian" inside a generator is vocabulary. Humanisation curves,
groove templates and swing are opinions about how music should feel — node material, and
closed for good.

**`random` shadows `math.random` deliberately**, seeded from the node so a rendered track
sounds the same on the second bounce. `random.seed` wants an integer; a seed derived from
musical position has to be floored.

**A wander is declared, not drawn.** `wander(lo, hi)` hands back a walk of its own rather
than a number, because the movement *is* the state and one shared between two voices is a
walk neither of them has -- a voice asking ten times a bar and a voice asking once would
step the same walk between them. So one per thing that moves, declared where that thing
lives. Its steps come out of the node's one sequence like every other draw, but where it
stands is path-dependent and does not survive a relocate: that is the price of a walk, and
the reason seeding from a musical position is still what makes a bar repeat.

## Errors

**Loud, by design.** A misspelled callback or control does not compile — `on`, `node`,
`part` and `params` are proxies for that reason. An unknown key in an `emit` table is an
error, because `velocity` for `vel` is a typo every time and a default would hide it. An
outlet the node does not have is an error naming it. A buffer overflowing is reported on
the node, never silently dropped.

**The sandbox is a build, not a policy.** `io`, `os`, `package` and `debug` are not
compiled into the binary; `load`, `dofile` and `collectgarbage` are nil. Present: base,
coroutine, table, string, math, utf8. Nothing reopens this.

**A script must define at least one handler or one part**, or it is a compile error — a
node that eats everything it is given is not a thing anyone means to build.

## The node, and the layers

**One mechanism: every node type is a script.** No node written in C++, and nothing added
to the UI for a node type. A node type that is not a script cannot be read, copied or
changed by the person using it.

**Everything a library script may say, a patch script may say too**, and it means it
about that one node. The single exception is `node.role`, because which node type is an
end of the patch is a question about the palette.

**A signal is one number on its own kind of cable.** Separate buffers so `MidiEvent`
stays eight bytes, an ordinary graph edge so a loop is refused, and nothing is shared —
the receiver keeps what it was last told, in a local. Influence flows downhill only;
a handshake between two nodes is not expressible and will not be.

**Note expression, MPE and SysEx** are not represented in `MidiEvent`. Not rejected —
absent. Nothing in the API blocks them later.

---

## Open, and asked for

Not settled, so a change here is a design discussion rather than a violation. Gathered
from writing the scripts in `examples/`, in rough order of demand:

1. A held-notes view, or a blessed pattern for the 16×128 tables every stateful note
   script rewrites.
2. `s.degree(pitch)` and a direction on `s.snap` — asked for five times, and for chords
   as well as scales: `c[d]` has no inverse either (`stepIn` in `walk.lua`, `degreeNear`
   in `haze.lua`, `degreeOf` in `harmonize.lua`).
3. Interning `scale(root, kind)`, so asking for a scale per step allocates nothing
   (`funk.lua` writes out semitones instead). Replaces the older wish for a movable root.
4. One call for "this chord, this time round", the `chart:cycle(b) * chart.chords + c.index`
   seed written by hand in `walk.lua` and `haze.lua`.
5. `Trigger()` — a momentary, action-shaped control.
6. Persistent script state, opt-in and small.
7. What a grid should do with the transport stopped (what *starts* a part or grid while
   parked; `now()` and `rest.to` already fall back to the node's own clock).
8. Per-line random streams.
9. `s.step_in_bar`.
10. `node.latency`, declarable.
11. A blessing, or a structure, for multi-value signals.
12. The one-block feedback edge — what a two-way conversation between nodes waits on.
13. A handle on a gesture, so `line()` returns something `stop()` can take.
14. A way for a script to reject its own parameter, shown where the control is.

## Known defects — do not add another silence

The API's stated promise is that errors are loud. Two places currently break it:

- `return false` in `on.release` is silently overridden. The protection is right; the
  silence is not.
- A data error in a text control has nowhere to go but `log`, which is the wrong end of
  the room from the control it is about.

A new piece of API that can fail quietly joins this list, and that is the finding.
