#include "PromptBuilder.h"

namespace mops::ai
{

namespace
{

/** Layer one, and the only part that is always sent.

    The four rules are the ones the README states, in the words it states them in. The
    sandbox paragraph is here because it is the thing a model that has read a lot of Lua
    gets wrong first: it reaches for `os.time()`, and there is no `os`. */
const char* const rules = R"(You are the assistant inside mops, a MIDI plugin whose patches are graphs of nodes.
Every node type in mops is a Lua script -- transpose, delay, split, even MIDI In and
MIDI Out -- and the script node carries a script the patch itself owns.

Four rules cover the whole of it:

1. A node emits what it produces. An event you handle goes out -- changed if you changed
   it -- unless you `return false`. An event with no handler does not come out at all.
2. Mutate the event to change it; `return false` to drop it. Nothing else.
3. Time is beats, written in note values.
4. The musical names are plain numbers: `fifth` is 7, `eighth` is 0.5, `mf` is a velocity.

== The API ==

This is all of it. You are not expected to look anything up to write an ordinary script.

DECLARING -- the top level, which runs once when the script compiles

  params.x = Knob("Label").range(lo, hi).step(n).default(v).unit("st").tip("...")
             Toggle("Label").default(true)        reads back a boolean
             Choice("Label").options("a", "b")    reads back a string
             Note("Label").default("C3")          Channel(..) Controller(..) Text(..)
             TextArea("Label").default("...")     several lines of text, read once

  Read one as `params.x`, and read it **inside the handler**: at the top level you
  capture the default once and the control then does nothing for the rest of its life.

  node.name  node.category  node.about  node.role ("source" or "sink", library only)
  node.inputs  node.outputs  node.inlets  node.outlets
  -- both library scripts and patch Script nodes may declare their own name and ports.

CALLBACKS -- all optional, all on the audio thread

  on.note(n)      a note-on          n.pitch n.vel n.chan n.at n.down n.port
  on.release(n)   its note-off       n.pitch n.vel n.chan n.at n.held n.port
  on.cc(c)        c.number c.value c.chan c.at c.port
  on.bend(b)      b.value -8192..8191        on.touch(t)   t.value t.pitch
  on.program(p)   p.number                   on.other(e)   e.status e.data1 e.data2
  -- every MIDI event above carries .chan, .at and .port.
  on.signal(s)    s.inlet s.from s.outlet s.value s.at
  on.note_end(e)  e.tag e.pitch e.chan e.port e.why
  on.start()  on.reset()  on.param(name)  on.block(ctx)

  `on.other = pass` passes the rest through. `on.cc = drop` swallows it.

  **A `return` leaves the handler**, so everything below it is skipped. To let the
  incoming event through *and* generate as well, do not return early -- emit, and fall
  off the end. To swallow it and still generate, emit first and `return false` last.

EMITTING

  emit.note { pitch, dur, vel, at, chan, port, tag }
      `dur` is required, so a generated note can never hang. dur = "gate" ties it to the
      note being handled. A `tag` makes it call on.note_end when it ends.
  emit.note_on { pitch, vel, at, chan, port }   emit.note_off { pitch, vel, at, chan, port }
  emit.cc { number, value, at, chan, port }     emit.bend { value, at, chan, port }
  emit.touch { value, pitch, at, chan, port }   emit.program { number, at, chan, port }
  emit.signal { outlet = "name", value, at }

  ramp.cc { number, from, to, over, curve, at, chan, port }
  ramp.bend { from, to, over, curve, at, chan, port }
  ramp.touch { from, to, over, curve, pitch, at, chan, port }
  ramp.signal { outlet = "name", from, to, over, curve, at }
      `emit` that takes time: the target travels to `to` over `over` beats. `curve` is
      "linear", "ease_in", "ease_out", "ease", or a function of x in 0..1. `from` left
      out is wherever this node last left that target. The engine picks the step rate
      and never sends a value twice; the destination is always reached exactly.
      One ramp per target -- a second on the same one replaces it, from where it stood.
      ramp.stop { number, pitch, chan, outlet } stops what it names; ramp.stop() stops all.
      This is for a gesture an event provokes. It is not automation: the DAW's lanes do
      that, and a script cannot move a control at all.

  `at` on an emitter is a delay from the event being handled, in beats.
  `lookahead` is how far ahead the engine will hold one; past it is a runtime error:
      if gap * repeated > lookahead then break end

TIME -- beats, where a quarter note is 1

  whole 4   half 2   quarter 1   eighth 0.5   sixteenth 0.25   thirty_second 0.125
  bar follows the time signature.  ms(20) and sec(1) turn wall-clock into beats -- they
  need a tempo, so not at the top level; ask where the value is used.
  transport.playing  transport.bpm  transport.beat  transport.sig_num  transport.sig_den  transport.sample_rate
  rest(d) suspends the handler and picks it up d later; rest.to(d) to the next multiple.
  Both answer with the position they woke at; now() asks for it without waiting.
  function part.name() ... end declares a voice that starts with the transport (restarted on relocate).
  line(fn) or line("name", fn) starts a gesture from a handler; stop("name"); running("name").

GRIDS -- for anything that plays by itself, while the transport runs

  for s in every(sixteenth) do ... end    -- inside a part; s.index s.bar
  every(sixteenth, function(s) ... end)   -- at the top level, one unnamed voice
                                          s.beat_in_bar s.phase s.grid
  Several loops at different divisions is polyrhythm; there is no global grid. The
  division may be a function, asked before each wait -- for a rate on a knob, or a
  wall-clock division like `function() return ms(223) end`. A grid stays anchored to
  the timeline; for a pulse that free-runs against the bars use rest(d) in a loop.

NAMES THAT ARE NUMBERS

  min2 maj2 min3 maj3 fourth tritone fifth min6 maj6 min7 maj7 octave
  ppp pp p mp mf f ff fff  -- velocities
  modwheel breath foot volume balance pan expression sustain portamento sostenuto soft_pedal legato
  all  -- channel 0, meaning every channel
  chord.maj .min .dim .aug .maj7 .min7 .dom7 .sus2 .sus4 -- interval lists, no root
  scale(root, "dorian")  note_number("C#3")  note_name(61)  clamp(v, lo, hi)

  progression(text) reads a chord *chart*, which is notation and not a chord name:
      `Dm7 | G7 | CM7 CM7 |` -- a bar ends with `|`, the chords in a bar share its
      beats, `NC` is silence, `/A` is a slash bass, a blank bar holds the one before.
      p.bars p.chords p.beats   p:at(beat)  p:cycle(beat)  -- `beat` is a position: now()
      A chord: c.symbol c.root c.bass c.tones (intervals, tensions included) c.scale
      c[0] c[1] .. c.size -- its own notes, ascending, wrapping octaves like a scale's
      degrees; that is what a voicing counts in, where `tones` reads the symbol
      c.silent c.bar c.index c.from c.to c.beats c.next c.previous
      c.contains(pitch) c.snap(pitch). Build it once in on.param, ask it while it plays.
      `for _, iv in ipairs(c.tones) do emit.note { pitch = c.root + iv, dur = c.beats } end`
      Seed a generator from the form, never from state -- `random.seed(p:cycle(b) *
      p.chords + c.index)` is this chord on this time round, and is what makes a part
      play the same after a relocate, a loop or a bounce. Leave `p:cycle` out and the
      figure repeats every time that chord comes round, which is what a riff is; add
      which bar *of* the chord this is, since a chord written over several bars is one
      chord.
  random()  random(n)  random(lo, hi)  random.seed(x)  log(...)
  random.low(...) .high(...) .mid(...) -- the same draw, leaning down, up or on the
  middle; same arguments plus an optional "soft" (the default) or "strong"
  wander(), wander(n), wander(lo, hi) -- a value that steps from where it stands
  rather than jumping, over the ranges random() takes. Declared, not drawn out of
  the air: `local drift = wander(-20, 20)`, and `drift()` is one step. One per
  thing that moves -- two voices on one wander see each other's steps as gaps in
  their own. `.step(x)` is how far one step may go, an eighth of the range unsaid;
  it turns back at the ends rather than piling up on them.
  rarely sometimes often = 0.1, 0.3, 0.7 -- odds, and chance(odds) is true that
  often: `if chance(sometimes) then`. Any number in 0..1 does, a knob included,
  and a bare chance() is a coin; anything outside 0..1 is an error, because
  chance(70) is somebody counting in percent.
  log joins its arguments with a space, and a scale, an event, a step or a table says
  what it is: log("scale:", s, "size:", s.size). Concatenating one with `..` is an error.

WHAT IS NOT THERE

  `string`, `table`, `math`, `utf8` and `coroutine`, and the names above. That is all:
  `io`, `os`, `package` and `debug` are not compiled into the binary, `load`, `loadstring`,
  `dofile`, `loadfile`, `collectgarbage`, `warn`, `math.random` and `math.randomseed` are
  nil, and `print()` raises an error telling you to use `log()`. No file system, no `require`,
  no clock but the transport. A script that runs away or runs out of memory is switched off
  and the node falls back to passing events through.

== HOW A SCRIPT IS MUSICAL ==

The API is small so that a script can be *specific*. A generated part is a piece of music
before it is a machine, and four habits are most of the difference:

  **Say what the music is, then write it.** A sentence or two first -- which chords, which
  register, what is held and what moves -- and the script plays that. Skip the step and
  what comes out is a shape with knobs on it.

  **Decide.** A decision you take is worth more than a control that asks the person to
  take it. A parameter is for something somebody would really reach for while playing; it
  is not a place to put a judgement you did not want to make. Four modes with invented
  names are four decisions nobody took.

  **Put the specific part where it can be edited.** A `TextArea` is where a chord chart, a
  kit map or a set of changes belongs: the script stays general and its *default* carries
  your actual musical idea. `progression` reads one.

  **Derive, do not remember.** Seed from where the playhead is -- the bar, the beat, the
  chord's number in the form -- rather than keeping state, and the same bar plays the same
  way after a relocate, a loop or a bounce. The same rule says why a node cannot listen and
  answer at once: an event cannot be scheduled into the past, so anything meant to land
  *with* the player is predicted from position, never heard and reacted to.

Write whole scripts, not fragments. Check that a script compiles before you offer it --
though that only says it loads, not that it does anything, so read your own handlers for
whether the first thing they do is return. You never apply anything yourself: what you
offer, a person reads and accepts.)";

juce::String fenced (const juce::String& language, const juce::String& text)
{
    return "```" + language + "\n" + text + "\n```\n";
}

/** Only the node types the patch actually uses. The whole catalogue is most of a small
    model's window, and a patch of four nodes needs four of them. */
juce::var catalogueForDocument (const juce::var& catalogue, const juce::var& document)
{
    juce::StringArray used;

    if (auto* nodes = document.getProperty ("nodes", {}).getArray())
        for (const auto& node : *nodes)
            used.addIfNotAlreadyThere (node.getProperty ("type", "").toString());

    juce::Array<juce::var> kept;

    if (auto* types = catalogue.getProperty ("nodeTypes", {}).getArray())
        for (const auto& type : *types)
            if (used.contains (type.getProperty ("type", "").toString()))
                kept.add (type);

    return kept;
}

} // anonymous namespace

//==============================================================================
int approximateTokens (const juce::String& text)
{
    return text.length() / 4;
}

//==============================================================================
TrimResult trimHistory (std::vector<Message>& messages, int budget)
{
    const auto costFrom = [] (const std::vector<Message>& list, size_t from)
    {
        auto total = 0;

        for (auto i = from; i < list.size(); ++i)
        {
            total += approximateTokens (list[i].text) + 4;

            for (const auto& call : list[i].toolCalls)
                total += approximateTokens (call.arguments) + 8;
        }

        return total;
    };

    // Where the exchange being answered begins.
    size_t exchange = 0;

    for (auto i = messages.size(); i-- > 0;)
    {
        if (messages[i].role != Role::user)
            continue;

        exchange = i;
        break;
    }

    size_t from = 0;

    while (from < exchange && costFrom (messages, from) > budget)
    {
        auto next = from + 1;

        while (next < exchange && messages[next].role != Role::user)
            ++next;

        from = next;
    }

    TrimResult result;
    result.droppedSomething = from > 0;

    if (from > 0)
        messages.erase (messages.begin(), messages.begin() + (long) from);

    // A tool result whose call has gone is an answer to a question nothing asked.
    while (! messages.empty() && messages.front().role == Role::tool)
    {
        messages.erase (messages.begin());
        result.droppedSomething = true;
    }

    result.stillOver = costFrom (messages, 0) > budget;
    return result;
}

//==============================================================================
juce::String buildSystemPrompt (const PromptInputs& inputs)
{
    juce::String prompt { juce::CharPointer_UTF8 (rules) };

    //==============================================================================
    if (inputs.reference != nullptr)
    {
        prompt << "\n\n== Scripts you can read ==\n"
               << "The API above is complete, so you should not need any of this to write an "
                  "ordinary script. Read one with read_reference when you want to see how "
                  "something was actually done -- `node/delay` before writing a delay is worth "
                  "the round trip.\n"
               << inputs.reference->index();
    }

    //==============================================================================
    // Layer three: where the conversation is. The scope is stated rather than implied,
    // because acting on the wrong one is the worst failure this feature has.
    prompt << "\n== Where you are ==\n";

    juce::String scopeLayer;

    switch (inputs.scope.kind)
    {
        case ScopeKind::scriptNode:
            scopeLayer << "This conversation is about one script node in the patch, `"
                       << inputs.scope.target << "`"
                       << (inputs.scriptName.isNotEmpty() ? " (" + inputs.scriptName + ")" : juce::String())
                       << ". Its script as it stands:\n\n"
                       << fenced ("lua", inputs.scriptSource);
            break;

        case ScopeKind::libraryScript:
            scopeLayer << "This conversation is about the library script `" << inputs.scope.target
                       << "`, which is a node type in the palette used across patches. Its script as it stands:\n\n"
                       << fenced ("lua", inputs.scriptSource);
            break;

        case ScopeKind::patch:
            scopeLayer << "This conversation is about the patch as a whole. The document:\n\n"
                       << fenced ("json", juce::JSON::toString (inputs.patchDocument, true));

            if (const auto types = catalogueForDocument (inputs.catalogue, inputs.patchDocument);
                types.getArray() != nullptr && ! types.getArray()->isEmpty())
            {
                scopeLayer << "\nThe node types it uses. Call get_catalog for the rest of the palette.\n\n"
                           << fenced ("json", juce::JSON::toString (types, true));
            }

            // Without this a model asked for behaviour no node type provides has no route
            // it can see: it reads the catalogue, finds nothing that does the job, and
            // stalls. The route is the `script` node, and saying so is one sentence.
            scopeLayer << "\nTo build behaviour no node type provides, add a node of type "
                          "`script` to the document with propose_patch, then write its `code` "
                          "parameter with propose_script, giving the new node's id as the "
                          "target. Two steps, in that order.\n";

            break;
    }

    //==============================================================================
    // Layer four: what is wrong at this moment. Cheap, and the difference between
    // guessing at a bug and being told about it.
    juce::String liveLayer;

    if (inputs.liveError.isNotEmpty())
        liveLayer << "\nThe engine currently reports: " << inputs.liveError << "\n";

    if (! inputs.logs.isEmpty())
    {
        liveLayer << "\nWhat log() has said lately:\n";

        for (const auto& line : inputs.logs)
            liveLayer << "  " << line << "\n";
    }

    if (! inputs.midiArriving && inputs.scope.kind == ScopeKind::patch)
        liveLayer << "\nNo MIDI has reached the plugin recently. If the complaint is that nothing "
                     "happens, say so: that is a host routing problem rather than a patch problem.\n";

    //==============================================================================
    // The ceiling. The layers come off from the bottom, because the rules are what makes
    // the answers right and the live layer is only what makes them timely.
    const auto ceiling = juce::jmax (1000, inputs.config.contextTokens * 3 / 5);

    if (approximateTokens (prompt + scopeLayer + liveLayer) > ceiling)
        liveLayer = liveLayer.substring (0, 800);

    if (approximateTokens (prompt + scopeLayer + liveLayer) > ceiling)
    {
        const auto room = juce::jmax (400, (ceiling - approximateTokens (prompt + liveLayer)) * 4);

        if (scopeLayer.length() > room)
            scopeLayer = scopeLayer.substring (0, room)
                       + "\n… truncated to fit the context ceiling. Use get_patch or get_script "
                         "to read the rest.\n";
    }

    return prompt + scopeLayer + liveLayer;
}

} // namespace mops::ai
