---
name: script-api-consistency
description: Review the mops scripting language for consistency — whether a new or changed name, callback, emitter, control, event field or vocabulary word fits the language already there, reads as music rather than as MIDI, and reached every place it has to reach. Use when touching src/engine/ScriptPrelude.cpp, the globals src/engine/ScriptNode.cpp installs, ui/src/scriptApi.ts, the reference at the top of src/ai/PromptBuilder.cpp, docs/content/script-api.md or docs/content/scripting.md; when a plan or an example script asks for a new piece of API; and when asked whether the scripting API is simple, uniform, intuitive, well documented or musical.
---

# Keeping the scripting language one language

The scripting API is the part of mops a person actually writes in. It is small on
purpose, its settled design decisions live in `reference/settled.md`, and every addition
since is either in that argument's spirit or is a second language growing inside the first.
This skill is the review that tells the two apart.

It reviews **the API**, not scripts written against it. Whether `examples/arp.lua` works
is a question for `tests/ExampleTests.cpp`. Whether `emit.arp` should exist is this.

## Start from what is settled

`reference/settled.md` lists the decisions that are already made and the reason each was
made. Read it first. Most review findings are one of these being re-opened by accident —
and naming the decision, with its reason, is a better finding than an opinion. If a
change genuinely argues *against* a settled decision, that is a legitimate finding too,
but it has to answer the original argument rather than not know about it.

The four rules the whole API stands on:

1. A node emits what it produces. A handled event goes out unless you `return false`; an
   event with no handler does not come out at all.
2. Mutate the event to change it; `return false` to drop it. Nothing else.
3. Time is beats, written in note values.
4. The musical names are plain numbers.

## The six questions

Ask them in this order. The first two decide whether the thing should exist; the next
three decide what it should look like; the last one is the one nobody else asks.

### 1. Does it earn its place? (KISS)

The stated bar: a thing belongs in the API if leaving it out turns a five-line script into
a fifteen-line one, or forces a magic number where a name belongs. Nothing gets in for
being nice to have.

- **The page test.** The whole API is supposed to fit on one printed page — and it has a
  physical form: the reference at the top of `src/ai/PromptBuilder.cpp`, which is stated
  in full in every system prompt. If a name cannot be explained in the line it would get
  there, it is too big for the API it is joining.
- **Is it vocabulary or is it a node?** A scale quantiser applied to a stream is a node;
  "the fifth degree of D dorian" is vocabulary and no cable can say it. Humanisation
  curves, groove templates and swing are opinions about how music should feel — node
  material, settled and closed.
- **Count the votes.** `reference/settled.md` tracks the open API wishes that real scripts
  have asked for. Something asked for repeatedly across real scripts (`s.degree(pitch)`)
  is real. Something nothing has asked for is a guess, and a guess in a small API costs
  more than it looks.
- **Is it a second way to say something?** Two spellings of one idea is the failure this
  API is most exposed to, because both spellings will be used and the scripts will read
  as if written in different languages.

### 2. Zen of Python, as this API took it

The API adopts five lines of it, in this order of usefulness. Test the change against
each:

| | What it asks here |
|---|---|
| Simple is better than complex | Ten lines should still do something musical. |
| There should be one obvious way | One way to emit a note, one way to drop an event, one unit of time. |
| Errors should never pass silently | What does the *wrong* spelling of this do? |
| Special cases aren't special enough | Does it need a list of blessed call sites, or a rule with "except" in it? |
| If the implementation is hard to explain | A test to apply, not a budget to spend. Coroutines were excluded under it, then read properly and let in. |

The third is the sharpest tool in a review. `on` and `node` and `part` and `params` are
proxies so a misspelled slot is a compile error rather than a handler that never fires;
`emit` refuses a key it does not know, because `velocity` for `vel` is a typo every time.
A new table that accepts anything, or a new field that defaults quietly, breaks the
promise the rest of the API keeps. Two silences are already on the books as known defects
in `reference/settled.md` (`return false` in `on.release` overridden without a word, and
text-control data errors going only to `log`) — do not add another.

### 3. Are the calls alike?

Uniformity is checkable, so check it rather than feel it. Against what is already there:

- **Emitters take one table, and the key names are the same table to table.** `at` is a
  delay in beats, `chan` is a channel, `pitch` is a pitch, `value` is the thing a
  controller-ish message carries. A new emitter that wants `time`, `channel` or `note` is
  the finding.
- **Every event a handler is handed has `at`, `chan` and `port`.** New event kinds too.
- **Handlers are `on.<snake_case>`, one word where the MIDI world has two**: `on.note`,
  `on.release`, `on.cc`, `on.note_end`. Not `on.noteOn` — which the proxy refuses on
  purpose.
- **Names go in, numbers come out.** `"C3"` is accepted wherever a pitch is expected, and
  `n.pitch` is a number whether the script wrote `60` or `"C3"`. A new call site that
  takes a pitch takes the name too; a new field that hands one back hands back a number.
- **Builders chain, and `.` and `:` both work.** `Knob("Transpose").range(-24, 24)`. A
  new control or modifier that only works one way is a trap for exactly the newcomer the
  API is for.
- **One unit.** Beats. `ms()` and `sec()` are doorways into it, not a second unit.
- **Spelled out, not abbreviated.** `min3` and `maj3`, never `m3`/`M3`: a one-letter
  case-sensitive difference between a minor and a major third compiles, runs, and sounds
  almost right.
- **Functions as first-class citizens, with simple defaults.** Where an argument or condition
  dictates timing, value, or behavior (like the division parameter in `every`), accept a
  function in addition to a static value. A function parameter unlocks maximum expression
  (dynamic evaluation, rate modulation, custom predicates), while static values (numbers,
  booleans) remain the zero-friction default for common cases.

### 4. Is it intuitive?

Three tests, all cheap:

- **Write the line first.** Before reading what was implemented, write the line you would
  *want* to write for this. If the two differ, one of them is wrong, and it is worth
  saying which and why.
- **The newcomer test.** The audience is someone who can write ten lines of Lua and wants
  a humanise, a velocity curve or a small arpeggiator. Not someone building a sampler.
  Would they guess this name? Would they guess where it goes?
- **The wrong-guess test.** Spell it wrong on purpose. Pass a number where a table is
  wanted. Read a parameter at the top level instead of in a handler. Each of those should
  produce a message that names the line and the mistake — and where it cannot (reading
  a text parameter too early, which is a `0` and not an error), the docs have to say so.

### 5. Is it documented, in all the places it lives?

A name lives in more than one file, and the ones it misses are the ones that make it
unfindable. Every addition has to reach all of these:

| Where | What it is | What a gap costs |
|---|---|---|
| `src/engine/ScriptPrelude.cpp` or `src/engine/ScriptNode.cpp` | The truth. Lua-side vocabulary in the prelude, anything needing the engine installed as a global. | — |
| `ui/src/scriptApi.ts` | The editor's completion list, kept by hand. | The name nobody can find. |
| `src/ai/PromptBuilder.cpp` | The reference the assistant is given, whole, in every prompt. | The assistant invents a name, or refuses to use yours. |
| `docs/content/script-api.md` | The reference: every name, what it takes, what it answers. | The name nobody can look up. |
| `docs/content/scripting.md` | The guide, when the change needs teaching rather than listing. | Learnable only by reading C++. |
| `tests/ScriptTests.cpp` | What the name actually does. | — |

Then ask what the documentation *says*, not just whether it exists. The recurring shapes
of doc gaps to look for:

- **The origin of a time value.** `at` from where — the event, the block, where the line
  now stands?
- **Rounding and types.** Does a fractional velocity round, truncate or drop? Does it
  want an integer and raise if given a float, as `random.seed` does? Does it hand back a
  float if it was given one, as `s.snap` does?
- **What "next" means.** `rest.to(x)` exactly on a multiple of `x` waits a whole `x`.
- **The default when there is no event to inherit from.** A part, a grid, a signal
  handler has no channel to take — say which one it uses.
- **What is present, not only what is absent.** The docs named the four missing standard
  libraries for a long time and never the six that are there.

Give an example that runs. Every doc section here carries one, and a section without one
is a section nobody will trust.

### 6. Is it musical?

The question this API exists to answer yes to, and the one the prior-art takeaways in
`reference/settled.md` say every other product skips: *a script should read like a
description of the music, not of MIDI.*

- **The magic number test.** Read the example beside the new API. Any `7`, `64`, `0.5`,
  `100` or `12` left in it is a name that is missing. There is meant to be no corner of
  the API where a person is expected to remember what a number stood for.
- **And the name is the number.** `eighth` is `0.5`, `fifth` is `7`, `mf` is `80`. Not a
  wrapper, not an enum, not a conversion — arithmetic keeps working, and `quarter / 3` is
  a triplet because division is division. A new vocabulary word that is an object rather
  than a number breaks the one rule that makes the rest cost nothing.
- **Read it aloud.** `emit.note { pitch = n.pitch + fifth, dur = "gate", vel = mp }` is a
  sentence. If the new line cannot be said aloud to a musician who does not program, that
  is the finding — and it is usually fixed by taking the MIDI word out of it.
- **Whose word is it?** `pitch` not `data1`, `beats` not samples, `emit` not `send`, `log`
  not `print`, `transport` not `ctx`. Where the MIDI spec and the score disagree, the
  score wins.
- **What is the musical significance?** Where relevant, ask what musical meaning or
  purpose something carries. Does a new callback, field, parameter, event property or
  vocabulary word express a genuine musical intention (such as phrasing, articulation,
  dynamic contour, voicing, or harmonic function) rather than internal engine or MIDI
  mechanics? If a feature cannot be explained in terms of its musical role to someone
  making music, it may be technical plumbing that belongs inside a node rather than in
  the language.

## Running the checks

Drift between the five places is mechanical, so find it mechanically. For a name:

```bash
rg -n 'TextArea' src/engine/ScriptPrelude.cpp src/engine/ScriptNode.cpp \
   ui/src/scriptApi.ts src/ai/PromptBuilder.cpp docs/content/script-api.md \
   docs/content/scripting.md tests/ScriptTests.cpp
```

A name in the prelude, the reference page and the assistant's reference but not in
`scriptApi.ts` is drift, not a judgement call — report it with the line the completion
list is missing.

For a sweep rather than one name, take the completion tables in `ui/src/scriptApi.ts` as
the inventory — they are the only place the surface is written as data — and check each
group against the prelude and the reference.

What behaviour to run, when the review touches behaviour rather than only naming:

```bash
cmake --build build && ctest --test-dir build --output-on-failure
```

`tests/ExampleTests.cpp` compiles all examples against the real engine and pins the API
truths they stand on.

## What to report

Group findings under the six questions, in that order, and for each one give the file and
line, the rule it meets or misses, and the smallest change that would settle it. Keep the
three kinds apart, because they are not equally serious:

- **Breaks a settled decision** — name the decision and its reason from
  `reference/settled.md`. This is the strongest finding there is.
- **Drift** — the name exists but did not reach one of the five places. Mechanical, not
  arguable; say which file and what line to add.
- **Taste** — it fits the rules and still reads wrong. Say so as taste, argue it in one
  sentence, and do not inflate it.

Say plainly when the answer is that the change is consistent. A review that always finds
something is a review nobody reads twice.
