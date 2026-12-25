// Drives the real audio processor without a host: applies a patch, pushes MIDI through
// processBlock, and reads back what the editor would see. This is the last link in the
// chain from the UI to the sound, and the only one a DAW can disagree with us about.

#include "PluginProcessor.h"

#include <cstdio>
#include <limits>
#include <thread>

using namespace mops;

namespace
{

int failures = 0;
int checks = 0;

void check (bool condition, const juce::String& what, const char* file, int line)
{
    ++checks;

    if (! condition)
    {
        ++failures;
        std::printf ("  FAILED: %s\n    at %s:%d\n", what.toRawUTF8(), file, line);
    }
}

#define CHECK(cond) check ((cond), #cond, __FILE__, __LINE__)

const char* const transposeDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",   "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "t",   "type": "transpose", "position": { "x": 340, "y": 200 }, "params": { "semitones": 12 } },
    { "id": "out", "type": "midi.out",  "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "t",   "toPort": 0 },
    { "from": "t",  "fromPort": 0, "to": "out", "toPort": 0 }
  ]
})";

struct Played
{
    std::vector<int> notes;
    int count = 0;
};

Played runBlock (MopsAudioProcessor& processor, int numSamples, int note = 60)
{
    juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), std::max (numSamples, 0));
    buffer.clear();
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);

    processor.processBlock (buffer, midi);

    Played played;

    for (const auto metadata : midi)
    {
        const auto message = metadata.getMessage();
        ++played.count;

        if (message.isNoteOn())
            played.notes.push_back (message.getNoteNumber());
    }

    return played;
}

/** One block with nothing played into it, and everything that came out of it.

    `runBlock` answers what the patch played; this answers what the processor said. A
    panic is mostly the second kind -- note-offs and a sweep, for notes whose note-on was
    a block or several ago.
*/
std::vector<juce::MidiMessage> quietBlock (MopsAudioProcessor& processor, int numSamples)
{
    juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), std::max (numSamples, 0));
    buffer.clear();
    juce::MidiBuffer midi;

    processor.processBlock (buffer, midi);

    std::vector<juce::MidiMessage> messages;

    for (const auto metadata : midi)
        messages.push_back (metadata.getMessage());

    return messages;
}

//==============================================================================
void testProcessBlockTransposes()
{
    std::printf ("the processor transposes what the host sends\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto result = processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));
    CHECK ((bool) result.getProperty ("ok", false));

    const auto played = runBlock (processor, 512);

    CHECK (played.notes.size() == 1);

    if (! played.notes.empty())
        CHECK (played.notes[0] == 72);
}

/** The same, but the host hands us an empty audio buffer -- which is what a MIDI
    effect can legitimately be given. */
void testProcessBlockWithZeroSamples()
{
    std::printf ("a zero-sample block still produces MIDI\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    const auto played = runBlock (processor, 0);

    CHECK (played.notes.size() == 1);

    if (! played.notes.empty())
        CHECK (played.notes[0] == 72);
}

/** Whatever the editor shows in its monitor has to come through getStatus(). */
void testStatusReportsMidiAndGraph()
{
    std::printf ("the status the editor polls carries the traffic\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    runBlock (processor, 512);

    const auto status = processor.getStatus();
    const auto midi = status.getProperty ("midi", {});

    CHECK (midi.isArray());

    int seenIn = 0;
    int seenOut = 0;

    if (midi.isArray())
    {
        for (const auto& entry : *midi.getArray())
        {
            const auto direction = entry.getProperty ("dir", {}).toString();
            seenIn += direction == "in" ? 1 : 0;
            seenOut += direction == "out" ? 1 : 0;
        }
    }

    CHECK (seenIn == 1);
    CHECK (seenOut == 1);

    const auto graph = status.getProperty ("graph", {});
    CHECK ((int) graph.getProperty ("nodes", 0) == 3);
    CHECK ((int) graph.getProperty ("connections", 0) == 2);
}

/** The plugin has to report itself as something the host will feed MIDI to, and in the
    instrument build it needs the audio bus Cubase insists on. */
void testPluginAdvertisesItselfCorrectly()
{
    std::printf ("the plugin announces itself the way the host needs\n");

    MopsAudioProcessor processor;

    CHECK (processor.getName() == "mops");
    CHECK (processor.getName() == juce::File::createLegalFileName (processor.getName()));
    CHECK (processor.acceptsMidi());
    CHECK (processor.producesMidi());

   #if JucePlugin_IsMidiEffect
    CHECK (processor.isMidiEffect());
    CHECK (processor.getTotalNumOutputChannels() == 0);
   #else
    CHECK (! processor.isMidiEffect());
    CHECK (processor.getTotalNumOutputChannels() == 2);
   #endif
}

/** An instrument that makes no sound still has to hand back silence rather than
    whatever happened to be in the buffer. */
void testAudioOutputIsSilent()
{
   #if ! JucePlugin_IsMidiEffect
    std::printf ("the audio output stays silent\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 512);

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), 0.5f, buffer.getNumSamples());

    juce::MidiBuffer midi;
    processor.processBlock (buffer, midi);

    CHECK (buffer.getMagnitude (0, buffer.getNumSamples()) == 0.0f);
   #endif
}

/** Saving and reloading a patch has to bring the graph back, not just the picture. */
void testStateRoundTrip()
{
    std::printf ("a saved patch comes back\n");

    MopsAudioProcessor saved;
    saved.prepareToPlay (48000.0, 512);
    saved.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    juce::MemoryBlock state;
    saved.getStateInformation (state);
    CHECK (state.getSize() > 0);

    MopsAudioProcessor restored;
    restored.prepareToPlay (48000.0, 512);
    restored.setStateInformation (state.getData(), (int) state.getSize());

    const auto played = runBlock (restored, 512);

    CHECK (played.notes.size() == 1);

    if (! played.notes.empty())
        CHECK (played.notes[0] == 72);
}

/** A script node's controls come from its script, so the editor cannot draw its
    inspector from the catalogue. The processor tells it twice -- in the answer to
    applyDocument, so the inspector follows an edit without a round trip, and in every
    status poll, so a reopened editor and a restored state catch up too. */
void testScriptControlsReachTheEditor()
{
    std::printf ("a script's own controls reach the editor\n");

    const char* const scriptDocument = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "s",   "type": "script",   "position": { "x": 1, "y": 0 },
          "params": { "code": "params.semis = Knob(\"Transpose\").range(-24, 24).step(1)\nfunction on.note(n) n.pitch = n.pitch + params.semis end",
                      "semis": 5 } },
        { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
        { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (scriptDocument)));
    CHECK ((bool) applied.getProperty ("ok", false));

    const auto findSemis = [] (const juce::var& published)
    {
        juce::var found;

        if (! published.isArray())
            return found;

        for (const auto& entry : *published.getArray())
        {
            if (entry.getProperty ("nodeId", {}).toString() != "s")
                continue;

            const auto parameters = entry.getProperty ("parameters", {});

            if (! parameters.isArray())
                continue;

            for (const auto& parameter : *parameters.getArray())
                if (parameter.getProperty ("id", {}).toString() == "semis")
                    found = parameter;
        }

        return found;
    };

    const auto fromApply = findSemis (applied.getProperty ("interfaces", {}));
    CHECK (fromApply.getProperty ("name", {}).toString() == "Transpose");
    CHECK (fromApply.getProperty ("type", {}).toString() == "integer");
    CHECK ((double) fromApply.getProperty ("min", {}) == -24.0);

    const auto fromStatus = findSemis (processor.getStatus().getProperty ("interfaces", {}));
    CHECK (fromStatus.getProperty ("name", {}).toString() == "Transpose");

    // And the value the document carried actually reached the running script.
    const auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1);
    CHECK (! played.notes.empty() && played.notes[0] == 65);
}

void testCheckScriptLeavesTheGraphAlone()
{
    std::printf ("checking a script reports on it and changes nothing\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    CHECK (processor.checkScript ("function on.note(n) end").getProperty ("error", {}).toString().isEmpty());

    const auto broken = processor.checkScript ("function on.note(n)").getProperty ("error", {}).toString();
    CHECK (broken.startsWith ("script:"));

    // The running patch is the one that was applied, and it is still transposing.
    const auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1);
    CHECK (! played.notes.empty() && played.notes[0] == 72);

    // Nor did the document quietly gain a script node on the way.
    const auto nodes = processor.getDocument().getProperty ("nodes", {});
    CHECK (nodes.isArray() && nodes.getArray()->size() == 3);
}

/** A rescan is what the editor does whenever its window comes back to the front, so a
    library that has not changed must cost the patch nothing. A script counting what
    it has seen says whether its runtime was closed underneath it. */
void testARescanThatFindsNothingNewLeavesTheScriptsAlone()
{
    std::printf ("a rescan that finds nothing new leaves the scripts running\n");

    const char* const countingDocument = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "s",   "type": "script",   "position": { "x": 1, "y": 0 },
          "params": { "code": "local seen = 0\nfunction on.note(n) seen = seen + 1; n.pitch = 60 + seen end" } },
        { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
        { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (countingDocument)));

    CHECK (runBlock (processor, 512).notes[0] == 61);

    const auto catalog = processor.rescanScripts();

    // Nothing was rebuilt, so there is no recompile to report -- and the count carries on
    // where it was rather than starting again at 61.
    CHECK (! catalog.hasProperty ("apply"));
    CHECK (catalog.getProperty ("nodeTypes", {}).isArray());
    CHECK (runBlock (processor, 512).notes[0] == 62);
}

/** A script holding a note down when the graph is swapped underneath it.

    The Lua state that owed the note-off is freed by the Apply, along with the events it
    had parked for later blocks, so nothing downstream of that moment can end the note by
    the ordinary route. What the processor sent has to be ended by the processor.
*/
void testApplyingAScriptEndsWhatItWasHolding()
{
    std::printf ("applying a script ends the notes it was holding\n");

    // Four bars is longer than any block this test runs, so the note is still down at
    // the moment of the Apply -- which is the whole of the setup.
    const auto holdingDocument = [] (const char* interval)
    {
        return juce::String (R"({
          "version": 1,
          "nodes": [
            { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
            { "id": "s",   "type": "script",   "position": { "x": 1, "y": 0 },
              "params": { "code": "function on.note(n)\n  emit.note { pitch = n.pitch + )")
             + interval + R"(, dur = bar * 4 }\n  return false\nend" } },
            { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
          ],
          "connections": [
            { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
            { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
          ]
        })";
    };

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    CHECK ((bool) processor.applyDocument (juce::JSON::parse (holdingDocument ("12")))
               .getProperty ("ok", false));

    CHECK (runBlock (processor, 512).notes == std::vector<int> { 72 });

    // Still down: the script swallowed the key and is holding a note of its own.
    CHECK (quietBlock (processor, 512).empty());

    // The edit a user makes in the script editor and applies while it plays.
    CHECK ((bool) processor.applyDocument (juce::JSON::parse (holdingDocument ("7")))
               .getProperty ("ok", false));

    const auto afterApply = quietBlock (processor, 512);

    auto ended = 0;
    auto sweeps = 0;

    for (const auto& message : afterApply)
    {
        if (message.isNoteOff() && message.getNoteNumber() == 72 && message.getChannel() == 1)
            ++ended;

        if (message.isAllNotesOff())
            ++sweeps;
    }

    // The note the host was left holding, ended the way it began -- and the sweep as
    // well, for the receivers and the channels this cannot speak for.
    CHECK (ended == 1);
    CHECK (sweeps == 16);

    // A second Apply has nothing left to end: the note-off above was the end of it, and
    // sending another would be a note-off for a note nobody is playing.
    CHECK ((bool) processor.applyDocument (juce::JSON::parse (holdingDocument ("12")))
               .getProperty ("ok", false));

    auto endedAgain = 0;

    for (const auto& message : quietBlock (processor, 512))
        if (message.isNoteOff())
            ++endedAgain;

    CHECK (endedAgain == 0);
}

/** The other half of the same table: a note that ended on its own is not ended twice,
    and a key the host is still holding through the patch is. */
void testPanicEndsOnlyWhatIsStillSounding()
{
    std::printf ("a panic ends what is sounding and invents nothing\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    // Played and released before the panic: nothing is owed.
    CHECK (runBlock (processor, 512).notes == std::vector<int> { 72 });

    juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 512);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
    processor.processBlock (buffer, midi);

    processor.panic();

    for (const auto& message : quietBlock (processor, 512))
        CHECK (! message.isNoteOff());

    // Down again, and this time the panic arrives while it is.
    CHECK (runBlock (processor, 512, 64).notes == std::vector<int> { 76 });

    processor.panic();

    auto ended = 0;

    for (const auto& message : quietBlock (processor, 512))
        if (message.isNoteOff() && message.getNoteNumber() == 76)
            ++ended;

    CHECK (ended == 1);
}

//==============================================================================
// Macros. The engine tests cover the arithmetic and the resolving; these cover the part
// only the real processor has -- sixteen host parameters, automation reaching the graph
// through them, and what they read as.

/** The transpose patch with a macro on the semitones knob. */
const char* const macroDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",   "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "t",   "type": "transpose", "position": { "x": 340, "y": 200 }, "params": { "semitones": 0 } },
    { "id": "out", "type": "midi.out",  "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "t",   "toPort": 0 },
    { "from": "t",  "fromPort": 0, "to": "out", "toPort": 0 }
  ],
  "macros": [
    { "name": "Pitch", "value": 0.5, "targets": [ { "node": "t", "param": "semitones", "min": -12, "max": 12 } ] }
  ]
})";

MacroParameter* macroParameter (MopsAudioProcessor& processor, int index)
{
    int seen = 0;

    for (auto* parameter : processor.getParameters())
        if (auto* macro = dynamic_cast<MacroParameter*> (parameter))
            if (seen++ == index)
                return macro;

    return nullptr;
}

/** The host caches this list when it instantiates the plugin, so it has to be the same
    list whatever the patch is -- before one is loaded, and after. */
void testSixteenParametersWhateverThePatch()
{
    std::printf ("sixteen macros exist, whatever the patch is\n");

    MopsAudioProcessor processor;

    CHECK (processor.getParameters().size() == (int) numMacros);
    CHECK (macroParameter (processor, 0) != nullptr);
    CHECK (macroParameter (processor, 0)->paramID == "macro1");
    CHECK (macroParameter (processor, (int) numMacros - 1)->paramID == "macro16");

    for (auto* parameter : processor.getParameters())
        CHECK (parameter->isAutomatable());

    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));
    CHECK (processor.getParameters().size() == (int) numMacros);

    // And a patch that predates macros entirely leaves the list alone.
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));
    CHECK (processor.getParameters().size() == (int) numMacros);
}

void testAutomationReachesTheGraph()
{
    std::printf ("moving a macro moves what it drives\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));
    CHECK ((bool) applied.getProperty ("ok", false));

    auto* macro = macroParameter (processor, 0);
    CHECK (macro != nullptr);

    // Where the host puts the lane is where the note comes out.
    macro->setValueNotifyingHost (1.0f);
    auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 72);

    macro->setValueNotifyingHost (0.0f);
    played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 48);

    macro->setValueNotifyingHost (0.5f);
    played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 60);
}

/** Automation moves a parameter far faster and far oftener than a hand does. The
    note-off has to follow the note-on it belongs to regardless. */
void testHeldNoteSurvivesASweep()
{
    std::printf ("a note held through a macro sweep is released at its own pitch\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    auto* macro = macroParameter (processor, 0);
    macro->setValueNotifyingHost (1.0f);

    juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 512);
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    processor.processBlock (buffer, midi);

    auto startedOn = -1;

    for (const auto metadata : midi)
        if (metadata.getMessage().isNoteOn())
            startedOn = metadata.getMessage().getNoteNumber();

    CHECK (startedOn == 72);

    // The lane sweeps while the key is down.
    for (int i = 0; i <= 16; ++i)
    {
        macro->setValueNotifyingHost (1.0f - static_cast<float> (i) / 16.0f);
        midi.clear();
        processor.processBlock (buffer, midi);
    }

    midi.clear();
    midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
    processor.processBlock (buffer, midi);

    auto releasedOn = -1;

    for (const auto metadata : midi)
        if (metadata.getMessage().isNoteOff())
            releasedOn = metadata.getMessage().getNoteNumber();

    CHECK (releasedOn == startedOn);
}

/** A mapping is edited without recompiling the graph, and it dies with its target. */
void testMappingsAreEditedWithoutARebuild()
{
    std::printf ("a mapping can be changed without rebuilding the graph\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    auto* macro = macroParameter (processor, 0);
    macro->setValueNotifyingHost (1.0f);
    CHECK (runBlock (processor, 512).notes[0] == 72);

    // Narrow the range. Same graph, same script runtimes, different mapping.
    const auto narrowed = juce::JSON::parse (R"([
      { "name": "Pitch", "targets": [ { "node": "t", "param": "semitones", "min": 0, "max": 5 } ] }
    ])");

    const auto after = processor.setMacros (narrowed);
    CHECK (after.isArray());
    CHECK (runBlock (processor, 512).notes[0] == 65);

    // A mapping onto a node the running graph does not have is *not* thrown away here:
    // setMacros cannot tell "deleted" from "drawn a moment ago and not yet compiled".
    const auto ahead = juce::JSON::parse (R"([
      { "name": "Pitch", "targets": [ { "node": "not_yet", "param": "semitones", "min": 0, "max": 5 } ] }
    ])");

    const auto kept = processor.setMacros (ahead);
    CHECK (kept.isArray());
    CHECK ((*kept.getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    // Still playing, and no longer driven.
    CHECK (runBlock (processor, 512).notes.size() == 1);
}

/** What the editor sends when somebody maps a control: the node and the parameter, and
    nothing about the range, because only the engine knows what the range is. It has to
    come back filled in, or the editor has nothing to draw the mapping with. */
void testAMappingWithoutARangeGetsTheParametersOwn()
{
    std::printf ("a mapping with no range is given the parameter's own\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    const auto bare = juce::JSON::parse (R"([
      { "name": "", "targets": [ { "node": "t", "param": "semitones" } ] }
    ])");

    const auto resolved = processor.setMacros (bare);
    const auto target = (*(*resolved.getArray())[0].getProperty ("targets", {}).getArray())[0];

    CHECK ((double) target.getProperty ("min", {}) == -48.0);
    CHECK ((double) target.getProperty ("max", {}) == 48.0);

    // And it drives the whole control, which is what mapping something means before
    // anything more specific has been said.
    macroParameter (processor, 0)->setValueNotifyingHost (1.0f);
    CHECK (runBlock (processor, 512).notes[0] == 108);   // 60 + 48

    macroParameter (processor, 0)->setValueNotifyingHost (0.5f);
    CHECK (runBlock (processor, 512).notes[0] == 60);

    macroParameter (processor, 0)->setValueNotifyingHost (0.0f);
    CHECK (runBlock (processor, 512).notes[0] == 12);    // 60 - 48
}

/** Relinking a mapping touches no node's structure, so it must not recompile the graph
    -- a rebuild would restart every script runtime in the patch and interrupt whatever
    they were in the middle of. A script counting what it has seen proves it either way. */
void testChangingAMappingDoesNotRestartTheScripts()
{
    std::printf ("changing a mapping does not restart the scripts\n");

    const char* const countingDocument = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "s",   "type": "script",   "position": { "x": 1, "y": 0 },
          "params": { "code": "local seen = 0\nparams.base = Knob(\"Base\").range(0, 24).step(1)\nfunction on.note(n) seen = seen + 1; n.pitch = 60 + seen end" } },
        { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
        { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (countingDocument)));
    CHECK ((bool) applied.getProperty ("ok", false));

    CHECK (runBlock (processor, 512).notes[0] == 61);
    CHECK (runBlock (processor, 512).notes[0] == 62);

    processor.setMacros (juce::JSON::parse (R"([
      { "name": "Base", "targets": [ { "node": "s", "param": "base", "min": 0, "max": 24 } ] }
    ])"));

    // Still counting from where it was: the runtime was never closed.
    CHECK (runBlock (processor, 512).notes[0] == 63);

    processor.setMacros (juce::JSON::parse ("[]"));
    CHECK (runBlock (processor, 512).notes[0] == 64);
}

/**
    The editor is ahead of the engine, and mapping has to survive that.

    A node is drawn, and the graph only catches up when the rebuild debounce fires -- or
    never, while the patch does not compile. A mapping made in that window points at
    something the running graph has never heard of, and dropping it would delete the
    user's work for being early.
*/
void testAMappingMadeBeforeTheRebuildSurvives()
{
    std::printf ("a mapping made before the graph catches up survives\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    // Mapped onto a second transpose that only exists in the editor so far.
    processor.setMacros (juce::JSON::parse (R"([
      { "name": "Pitch", "targets": [ { "node": "u", "param": "semitones", "min": 0, "max": 5 } ] }
    ])"));

    CHECK ((*processor.getMacros().getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    // The patch the editor sends carries no macro section of its own -- flowToDocument
    // never writes one -- so this is also the case that must not clear them.
    const auto withSecond = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",   "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "t",   "type": "transpose", "position": { "x": 1, "y": 0 }, "params": { "semitones": 12 } },
        { "id": "u",   "type": "transpose", "position": { "x": 2, "y": 0 }, "params": { "semitones": 0 } },
        { "id": "out", "type": "midi.out",  "position": { "x": 3, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "t",   "toPort": 0 },
        { "from": "t",  "fromPort": 0, "to": "u",   "toPort": 0 },
        { "from": "u",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (withSecond)));
    CHECK ((bool) applied.getProperty ("ok", false));

    // Now it resolves, and drives.
    CHECK ((*processor.getMacros().getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    macroParameter (processor, 0)->setValueNotifyingHost (1.0f);
    CHECK (runBlock (processor, 512).notes[0] == 77);   // 60 + 12 + 5
}

/** A patch that does not compile keeps the graph that does, and must not take the
    macros down with it: the mappings describe the patch, not the failure. */
void testAFailedCompileLeavesTheMacrosAlone()
{
    std::printf ("a patch that does not compile leaves the macros alone\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    // A cycle: rejected at compile time, so the old graph stays installed.
    const auto looped = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",   "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "a",   "type": "transpose", "position": { "x": 1, "y": 0 }, "params": {} },
        { "id": "b",   "type": "transpose", "position": { "x": 2, "y": 0 }, "params": {} },
        { "id": "out", "type": "midi.out",  "position": { "x": 3, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "a",   "toPort": 0 },
        { "from": "a",  "fromPort": 0, "to": "b",   "toPort": 0 },
        { "from": "b",  "fromPort": 0, "to": "a",   "toPort": 0 },
        { "from": "b",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (looped)));
    CHECK (! (bool) applied.getProperty ("ok", true));

    const auto macros = processor.getMacros();
    CHECK ((*macros.getArray())[0].getProperty ("name", {}).toString() == "Pitch");
    CHECK ((*macros.getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    // And the patch that is still installed is still being driven.
    macroParameter (processor, 0)->setValueNotifyingHost (1.0f);
    CHECK (runBlock (processor, 512).notes[0] == 72);
}

/** Deleting the node a macro drove must leave the plugin playing, and must take the
    mapping with it -- there is nothing left for it to point at. */
void testDeletingTheTargetDropsTheMapping()
{
    std::printf ("deleting the target node drops the mapping\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    CHECK ((*processor.getMacros().getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    // The same patch with the transpose taken out.
    const auto withoutTranspose = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 80,  "y": 200 }, "params": {} },
        { "id": "out", "type": "midi.out", "position": { "x": 620, "y": 200 }, "params": {} }
      ],
      "connections": [ { "from": "in", "fromPort": 0, "to": "out", "toPort": 0 } ],
      "macros": [
        { "name": "Pitch", "value": 0.5, "targets": [ { "node": "t", "param": "semitones", "min": -12, "max": 12 } ] }
      ]
    })";

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (withoutTranspose)));
    CHECK ((bool) applied.getProperty ("ok", false));

    const auto macros = processor.getMacros();
    CHECK ((*macros.getArray())[0].getProperty ("targets", {}).getArray()->isEmpty());
    CHECK ((*macros.getArray())[0].getProperty ("name", {}).toString() == "Pitch");   // the macro stays

    const auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 60);
}

/** A macro driving one thing speaks that thing's language, so the automation lane
    reads in semitones or note names rather than in per cent. */
void testTheLaneReadsInTheTargetsUnits()
{
    std::printf ("the automation lane reads in the target's own units\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    auto* macro = macroParameter (processor, 0);

    // Nothing mapped: a percentage, and continuous.
    CHECK (macro->getText (0.35f, 0) == "35");
    CHECK (macro->getLabel() == "%");
    CHECK (! macro->isDiscrete());

    processor.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    CHECK (macro->getName (64) == "Pitch");
    CHECK (macro->getText (1.0f, 0) == "+12st");
    CHECK (macro->getText (0.0f, 0) == "-12st");
    CHECK (macro->isDiscrete());
    CHECK (macro->getNumSteps() == 25);            // -12…12 inclusive

    // A note parameter reads as a note name.
    const auto splitDocument = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "s",   "type": "split",    "position": { "x": 1, "y": 0 }, "params": {} },
        { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
        { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
      ],
      "macros": [
        { "name": "Split", "targets": [ { "node": "s", "param": "point", "min": 48, "max": 60 } ] }
      ]
    })";

    processor.applyDocument (juce::JSON::parse (juce::String (splitDocument)));

    CHECK (macro->getText (0.0f, 0) == "C2");
    CHECK (macro->getText (1.0f, 0) == "C3");
    CHECK (macro->getValueForText ("C3") == 1.0f);

    // Two targets have no single language between them, so it goes back to per cent.
    const auto several = juce::JSON::parse (R"([
      { "name": "Both", "targets": [ { "node": "s", "param": "point", "min": 48, "max": 60 },
                                     { "node": "s", "param": "others" } ] }
    ])");

    processor.setMacros (several);

    CHECK (macro->getText (1.0f, 0) == "100");
    CHECK (! macro->isDiscrete());
}

/** Names, mappings and values all have to come back, and the values are the part that
    is easy to lose: they live in the parameters, not in the document the editor sends. */
void testMacrosSurviveASaveAndLoad()
{
    std::printf ("macros come back from a saved state\n");

    MopsAudioProcessor saved;
    saved.prepareToPlay (48000.0, 512);
    saved.applyDocument (juce::JSON::parse (juce::String (macroDocument)));

    macroParameter (saved, 0)->setValueNotifyingHost (0.75f);

    juce::MemoryBlock state;
    saved.getStateInformation (state);

    MopsAudioProcessor restored;
    restored.prepareToPlay (48000.0, 512);
    restored.setStateInformation (state.getData(), (int) state.getSize());

    const auto macros = restored.getMacros();
    CHECK ((*macros.getArray())[0].getProperty ("name", {}).toString() == "Pitch");
    CHECK ((*macros.getArray())[0].getProperty ("targets", {}).getArray()->size() == 1);

    CHECK (std::abs (macroParameter (restored, 0)->getValue() - 0.75f) < 1.0e-6f);

    // 0.75 across -12…12 is +6.
    const auto played = runBlock (restored, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 66);
}

//==============================================================================
/** The whole point of the Value node, end to end: the DAW drives a macro, the macro
    turns a knob, and a script that never heard of either sees the number. */
const char* const valueDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",  "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "v",   "type": "value",    "position": { "x": 80,  "y": 340 }, "params": { "value": 0 } },
    { "id": "s",   "type": "script",   "position": { "x": 340, "y": 200 },
      "params": { "code": "node.inlets = { 'cue' }\nlocal heard = 0\nfunction on.signal(sig) heard = sig.value end\nfunction on.note(n) n.pitch = 48 + heard * 24 end" } },
    { "id": "out", "type": "midi.out", "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
    { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 },
    { "from": "v",  "fromPort": 0, "to": "s",   "toPort": 0, "kind": "signal" }
  ],
  "macros": [
    { "name": "Colour", "value": 0, "targets": [ { "node": "v", "param": "value" } ] }
  ]
})";

void testAMacroReachesAScriptThroughAValueNode()
{
    std::printf ("a macro drives a Value node, and a script hears the number\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (valueDocument)));
    CHECK ((bool) applied.getProperty ("ok", false));

    auto* macro = macroParameter (processor, 0);
    CHECK (macro != nullptr);

    macro->setValueNotifyingHost (1.0f);
    auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 72);

    macro->setValueNotifyingHost (0.5f);
    played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 60);

    // And the patch survives being saved and loaded with its signal cable in it.
    juce::MemoryBlock stored;
    processor.getStateInformation (stored);

    MopsAudioProcessor reloaded;
    reloaded.prepareToPlay (48000.0, 512);
    reloaded.setStateInformation (stored.getData(), (int) stored.getSize());

    const auto status = reloaded.getStatus();
    const auto graph = status.getProperty ("graph", {});

    CHECK ((int) graph.getProperty ("connections", 0) == 3);
}


/** Two senders on one inlet, through the real processor: the receiver counts how many
    distinct nodes it has heard from, which is only possible if `from` tells them apart. */
const char* const twoSendersDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
    { "id": "a",   "type": "script",   "position": { "x": 1, "y": 0 },
      "params": { "code": "node.name = 'Alpha'\nnode.outlets = { 'out' }\nfunction on.note(n) emit.signal { outlet = 'out' } end" } },
    { "id": "b",   "type": "script",   "position": { "x": 2, "y": 0 },
      "params": { "code": "node.name = 'Beta'\nnode.outlets = { 'out' }\nfunction on.note(n) emit.signal { outlet = 'out' } end" } },
    { "id": "c",   "type": "script",   "position": { "x": 3, "y": 0 },
      "params": { "code": "node.inlets = { 'cue' }\nlocal heard = {}\nlocal count = 0\nfunction on.signal(s)\n  local who = s.from .. '.' .. s.outlet\n  if not heard[who] then heard[who] = true; count = count + 1 end\nend\nfunction on.note(n) n.pitch = 60 + count end" } },
    { "id": "out", "type": "midi.out", "position": { "x": 4, "y": 0 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "a",   "toPort": 0 },
    { "from": "a",  "fromPort": 0, "to": "b",   "toPort": 0 },
    { "from": "b",  "fromPort": 0, "to": "c",   "toPort": 0 },
    { "from": "c",  "fromPort": 0, "to": "out", "toPort": 0 },
    { "from": "a",  "fromPort": 0, "to": "c",   "toPort": 0, "kind": "signal" },
    { "from": "b",  "fromPort": 0, "to": "c",   "toPort": 0, "kind": "signal" }
  ]
})";

void testTwoSendersOnOneInletAreToldApart()
{
    std::printf ("two senders on one inlet are told apart by name\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);

    const auto applied = processor.applyDocument (juce::JSON::parse (juce::String (twoSendersDocument)));
    CHECK ((bool) applied.getProperty ("ok", false));

    // 62 is two distinct senders. One name for both would be 61, and no signals 60.
    const auto played = runBlock (processor, 512);

    CHECK (played.notes.size() == 1 && played.notes[0] == 62);
}

void testZeroSampleBlockPreservesSysExPassthrough()
{
    std::printf ("zero-sample blocks still pass SysEx through untouched\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    juce::AudioBuffer<float> audio (2, 0);
    juce::MidiBuffer midi;
    const uint8_t sysexPayload[] = { 0x7E, 0x7F, 0x06, 0x01 };
    midi.addEvent (juce::MidiMessage::createSysExMessage (sysexPayload, (int) sizeof (sysexPayload)), 0);

    processor.processBlock (audio, midi);

    auto sawSysEx = false;

    for (const auto metadata : midi)
        if (metadata.getMessage().isSysEx())
            sawSysEx = true;

    CHECK (sawSysEx);
}

void testSetNodeParameterClampsAndRejectsNaN()
{
    std::printf ("setNodeParameter clamps to range and ignores NaN\n");

    MopsAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    processor.applyDocument (juce::JSON::parse (juce::String (transposeDocument)));

    // Semitones range is -48..48; setting 200 must clamp to 48, and NaN must be ignored.
    processor.setNodeParameter ("t", "semitones", 200.0);
    processor.setNodeParameter ("t", "semitones", std::numeric_limits<double>::quiet_NaN());

    // 60 + 48 = 108 (in range, whereas unclamped 260 would be dropped).
    const auto played = runBlock (processor, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 108);
}

void testMacroParameterParsesFlatsCCNamesAndAllChannel()
{
    std::printf ("MacroParameter parses flat notes, CC names and all channels\n");

    ParamDescriptor noteParam;
    noteParam.type = ParamType::note;
    noteParam.minValue = 0.0;
    noteParam.maxValue = 127.0;

    const auto db3 = parseParameterValue (noteParam, "Db3");
    CHECK (db3.has_value() && *db3 == 61.0);

    ParamDescriptor ccParam;
    ccParam.type = ParamType::cc;
    ccParam.minValue = 0.0;
    ccParam.maxValue = 127.0;

    const auto sustainCc = parseParameterValue (ccParam, "Sustain");
    CHECK (sustainCc.has_value() && *sustainCc == 64.0);

    ParamDescriptor chParam;
    chParam.type = ParamType::channel;
    chParam.minValue = 0.0;
    chParam.maxValue = 16.0;

    const auto allCh = parseParameterValue (chParam, "all");
    CHECK (allCh.has_value() && *allCh == 0.0);
}

void testAiServiceReceivesLiveStringLogsAndCancelsOnDelete()
{
    std::printf ("AiService injects string logs from status and stops active turns on delete\n");

    struct StubAiHost final : ai::AiHost
    {
        juce::var patchDocument() override { return juce::JSON::parse (R"({"version":1,"nodes":[],"connections":[]})"); }
        juce::var catalogue() override { return juce::JSON::parse (R"({"nodeTypes":[]})"); }

        juce::var status() override
        {
            auto* obj = new juce::DynamicObject();
            obj->setProperty ("scripts", juce::Array<juce::var> {});
            juce::Array<juce::var> logs;
            logs.add (juce::String ("s1: hello from lua"));
            obj->setProperty ("logs", logs);
            obj->setProperty ("midiEvents", 3);
            return juce::var (obj);
        }

        juce::String scriptSource (const juce::String&, juce::String&) override { return "on.other = pass"; }
        juce::String checkScriptSource (const juce::String&) override { return {}; }
        juce::String applyScript (const juce::String&, const juce::String&) override { return {}; }
        juce::String applyPatch (const juce::var&) override { return {}; }
    };

    struct GatedTransport final : ai::HttpTransport
    {
        juce::String capturedBody;
        juce::WaitableEvent started;
        juce::WaitableEvent release;
        juce::WaitableEvent finished;
        std::atomic<bool> sawCancel { false };

        ai::HttpResult post (const ai::HttpRequest& request, const ChunkHandler& onChunk,
                             const ContinueCheck& shouldContinue) override
        {
            capturedBody = request.body;
            started.signal();
            release.wait (2000);

            if (shouldContinue != nullptr && ! shouldContinue())
            {
                sawCancel.store (true);
                finished.signal();
                return { 0, "cancelled" };
            }

            onChunk (R"(data: {"choices":[{"delta":{"content":"Done"},"finish_reason":"stop"}]})" "\n\n"
                     "data: [DONE]\n\n");
            finished.signal();
            return { 200, {} };
        }

        void cancel() override { release.signal(); }
    };

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("mops_ai_service_test_" + juce::Uuid().toString());
    tempDir.createDirectory();

    StubAiHost host;
    auto transport = std::make_unique<GatedTransport>();
    auto* transportPtr = transport.get();

    {
        ai::AiService service (host, tempDir, std::move (transport));
        service.adoptPatchChatId ("testpatch");

        auto* cfg = new juce::DynamicObject();
        cfg->setProperty ("endpoint", "http://localhost:1234/v1");
        cfg->setProperty ("model", "test-model");
        service.setConfig (juce::var (cfg), {}, false);

        const ai::Scope scope { ai::ScopeKind::scriptNode, "s1" };
        const auto chatId = service.chatToVar (scope).getProperty ("id", "").toString();

        service.send (scope, "why did it log?", {});

        CHECK (transportPtr->started.wait (2000));
        CHECK (transportPtr->capturedBody.contains ("s1: hello from lua"));

        // Deleting the active chat cancels the in-flight turn and removes it from disk.
        service.deleteChat (chatId);
        CHECK (transportPtr->finished.wait (2000));
        CHECK (transportPtr->sawCancel.load());

        const auto remaining = service.listChats();
        auto stillListed = false;

        if (auto* arr = remaining.getArray())
            for (const auto& entry : *arr)
                if (entry.getProperty ("id", "").toString() == chatId)
                    stillListed = true;

        CHECK (! stillListed);
    }

    tempDir.deleteRecursively();
}

void testSetStateInformationFromBackgroundThread()
{
    std::printf ("setStateInformation works safely when called off the message thread\n");

    MopsAudioProcessor source;
    source.prepareToPlay (48000.0, 512);
    CHECK ((bool) source.applyDocument (juce::JSON::parse (juce::String (transposeDocument)))
               .getProperty ("ok", false));

    juce::MemoryBlock state;
    source.getStateInformation (state);
    CHECK (state.getSize() > 0);

    MopsAudioProcessor target;
    target.prepareToPlay (48000.0, 512);

    std::thread loader ([&]
    {
        target.setStateInformation (state.getData(), (int) state.getSize());
    });
    loader.join();

    // The restored transpose (+12) is active even though state was loaded off-thread.
    const auto played = runBlock (target, 512);
    CHECK (played.notes.size() == 1 && played.notes[0] == 72);
}

} // anonymous namespace


//==============================================================================
int main()
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;

    testProcessBlockTransposes();
    testProcessBlockWithZeroSamples();
    testStatusReportsMidiAndGraph();
    testPluginAdvertisesItselfCorrectly();
    testAudioOutputIsSilent();
    testScriptControlsReachTheEditor();
    testCheckScriptLeavesTheGraphAlone();
    testARescanThatFindsNothingNewLeavesTheScriptsAlone();
    testStateRoundTrip();
    testApplyingAScriptEndsWhatItWasHolding();
    testPanicEndsOnlyWhatIsStillSounding();

    testSixteenParametersWhateverThePatch();
    testAutomationReachesTheGraph();
    testHeldNoteSurvivesASweep();
    testMappingsAreEditedWithoutARebuild();
    testAMappingWithoutARangeGetsTheParametersOwn();
    testChangingAMappingDoesNotRestartTheScripts();
    testAMappingMadeBeforeTheRebuildSurvives();
    testAFailedCompileLeavesTheMacrosAlone();
    testDeletingTheTargetDropsTheMapping();
    testTheLaneReadsInTheTargetsUnits();
    testMacrosSurviveASaveAndLoad();
    testAMacroReachesAScriptThroughAValueNode();
    testTwoSendersOnOneInletAreToldApart();
    testZeroSampleBlockPreservesSysExPassthrough();
    testSetNodeParameterClampsAndRejectsNaN();
    testMacroParameterParsesFlatsCCNamesAndAllChannel();
    testAiServiceReceivesLiveStringLogsAndCancelsOnDelete();
    testSetStateInformationFromBackgroundThread();

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
