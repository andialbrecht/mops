// The Lua callback API: on.* handlers, emit.*, the musical vocabulary, and the
// promise that runs through all of it -- a script cannot produce a stuck note.
//
// Every test is one script node wired between MIDI in and MIDI out, which is the
// patch the API is written for.

#include "TestSupport.h"

#include <algorithm>

using namespace mops;
using namespace mops::test;

namespace
{

inline std::vector<std::string> oneLog (const char* text) { return { text }; }

//==============================================================================
struct Script
{
    TestGraph test;

    explicit Script (const char* code)
    {
        built = test.build ({ { node ("in", "midi.in"),
                                node ("s", "script", {}, { { "code", code } }),
                                node ("out", "midi.out") },
                              { cable ("in", "s"), cable ("s", "out") } });
    }

    bool built = false;

    const std::vector<ParamDescriptor>* declared()
    {
        return test.graph->findNode ("s")->declaredParameters();
    }

    void setParam (const char* id, double value)
    {
        test.graph->findNode ("s")->parameters.setById (id, value);
    }

    std::string error() { return test.errorOf ("s"); }
    std::vector<std::string> logs() { return test.logsOf ("s"); }

    Script& send (const MidiEvent& event)
    {
        test.input.add (event);
        return *this;
    }

    Script& run (int numSamples = 512)
    {
        test.run (numSamples);
        test.input.clear();
        return *this;
    }

    const EventBuffer& out() const { return test.output; }
    size_t size() const { return test.output.size(); }
    const MidiEvent& at (size_t i) const { return test.output[i]; }

    bool contains (MidiType type, int note, int channel = -1) const
    {
        return std::any_of (test.output.begin(), test.output.end(), [&] (const MidiEvent& e)
        {
            return e.type() == type && e.data1 == note && (channel < 0 || e.channel() == channel);
        });
    }

    /** How many blocks it takes for a note-off of `note` to appear, up to a limit. */
    int blocksUntilNoteOff (int note, int limit = 64)
    {
        for (int block = 1; block <= limit; ++block)
        {
            run();

            for (const auto& e : test.output)
                if (e.isNoteOff() && e.noteNumber() == note)
                    return block;
        }

        return -1;
    }
};

//==============================================================================
void testEmptyHandlerPassesEventsThrough()
{
    std::printf ("an empty handler is a no-op, not a black hole\n");

    Script s { "function on.note(n) end" };
    CHECK (s.built);
    CHECK (s.error().empty());

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 60);
    CHECK (s.at (0).velocity() == 100);
}

void testUnhandledEventsDoNotComeOut()
{
    std::printf ("an event with no handler does not come out at all\n");

    Script s { "function on.note(n) end" };

    s.send (MidiEvent::controlChange (1, 11, 64, 0)).run();
    CHECK (s.size() == 0);

    // ...until the script says otherwise, in one line.
    Script t { "on.other = pass\nfunction on.note(n) end" };
    t.send (MidiEvent::controlChange (1, 11, 64, 0)).run();
    CHECK (t.size() == 1);
    CHECK (t.at (0).isCC());
}

void testMutationChangesTheEvent()
{
    std::printf ("mutating the event changes what comes out\n");

    Script s { "function on.note(n) n.pitch = n.pitch + fifth; n.vel = mp end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 67);
    CHECK (s.at (0).velocity() == 64);
}

void testReturningFalseDropsTheEvent()
{
    std::printf ("return false drops the event\n");

    Script s { "function on.cc(c)\n"
               "  if c.number == sustain then return false end\n"
               "end" };

    s.send (MidiEvent::controlChange (1, 64, 127, 0))
     .send (MidiEvent::controlChange (1, 11, 90, 0))
     .run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).ccNumber() == 11);
}

//==============================================================================
/** The bug every API in the survey hands to its users: transpose the note-on and the
    note-off arrives at the old pitch, so the synth never hears the end of what it is
    playing. Here the engine follows the note-on wherever the script put it. */
void testTheNoteOffFollowsTheNoteOn()
{
    std::printf ("the note-off is transposed with the note-on, automatically\n");

    Script s { "function on.note(n) n.pitch = n.pitch + octave; n.chan = 3 end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 72);
    CHECK (s.at (0).channel() == 3);

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOff());
    CHECK (s.at (0).noteNumber() == 72);
    CHECK (s.at (0).channel() == 3);
}

void testDroppingANoteOnDropsItsNoteOff()
{
    std::printf ("dropping a note-on drops its note-off too\n");

    Script s { "function on.note(n) return false end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.size() == 0);

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (s.size() == 0);
}

/** Turning a knob under held notes must not strand them: a note keeps the routing it
    started with, and only the next one gets the new setting. */
void testHeldNotesKeepTheirRouting()
{
    std::printf ("notes already sounding keep the routing they started with\n");

    Script s { "params.octaves = Knob().range(0, 2).step(1)\n"
               "function on.note(n) n.pitch = n.pitch + params.octaves * 12 end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.at (0).noteNumber() == 60);

    s.setParam ("octaves", 1.0);

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 60);   // not 72
}

void testReleaseIsKeyedByTheIncomingNote()
{
    std::printf ("on.release is keyed by the incoming pitch, and reports how long it was held\n");

    Script s { "function on.note(n) n.pitch = n.pitch + octave end\n"
               "function on.release(n)\n"
               "  log('released', n.pitch, 'after', n.held)\n"
               "  n.vel = 40\n"
               "end" };

    // A block of 24000 samples is exactly one beat at 120bpm and 48k, which makes the
    // number in the log a musical one rather than an arithmetic accident.
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (24000);
    s.logs();

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run (24000);

    const auto logs = s.logs();
    CHECK (logs.size() == 1);
    CHECK (! logs.empty() && logs[0] == "released 60.0 after 1.0");

    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 72);    // where it actually went
    CHECK (s.at (0).velocity() == 40);      // release velocity is the script's to set
}

/** The arpeggiator case: the note-on was swallowed, so nothing comes out -- but the
    script still has to hear that the key came up, or `held` never empties. */
void testReleaseFiresEvenForADroppedNote()
{
    std::printf ("on.release fires even when the note-on was dropped\n");

    Script s { "count = 0\n"
               "function on.note(n) return false end\n"
               "function on.release(n) count = count + 1; log('releases', count) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 1);
    CHECK (! logs.empty() && logs[0] == "releases 1");
    CHECK (s.size() == 0);
}

//==============================================================================
void testEmitNoteEndsItself()
{
    std::printf ("a generated note owns its note-off\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = quarter, vel = mp }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOn());
    CHECK (s.at (0).noteNumber() == 67);
    CHECK (s.at (0).velocity() == 64);

    // A quarter note at 120bpm is 24000 samples: 46 more blocks of 512.
    CHECK (s.blocksUntilNoteOff (67) == 46);
}

void testGatedNoteEndsWithItsTrigger()
{
    std::printf ("dur = \"gate\" ends the generated note with the one that made it\n");

    Script s { "function on.note(n)\n"
               "  for _, iv in ipairs(chord.min7) do\n"
               "    emit.note { pitch = n.pitch + iv, dur = 'gate' }\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 4);
    CHECK (s.contains (MidiType::noteOn, 60));
    CHECK (s.contains (MidiType::noteOn, 63));
    CHECK (s.contains (MidiType::noteOn, 67));
    CHECK (s.contains (MidiType::noteOn, 70));

    // Held for as long as the key is, then all four end together.
    s.run();
    CHECK (s.size() == 0);

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (s.size() == 4);
    CHECK (s.contains (MidiType::noteOff, 63));
    CHECK (s.contains (MidiType::noteOff, 70));
}

void testEmittedEventsComeOutBeforeTheEventTheyShape()
{
    std::printf ("what a handler emits lands before the event it was emitted for\n");

    Script s { "function on.note(n)\n"
               "  emit.cc { number = expression, value = n.vel }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 2);
    CHECK (s.at (0).isCC());
    CHECK (s.at (0).ccNumber() == 11);
    CHECK (s.at (0).ccValue() == 100);
    CHECK (s.at (1).isNoteOn());
}

void testEmitAtDelaysInBeats()
{
    std::printf ("at delays an emitted event, in beats\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch, dur = sixteenth, at = eighth }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    // An eighth at 120bpm is 12000 samples, so the note-on is parked meanwhile.
    CHECK (s.size() == 0);

    auto blocks = 0;

    while (s.size() == 0 && blocks < 40)
    {
        s.run();
        ++blocks;
    }

    CHECK (blocks == 23);
    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOn());
}

/** An echo is a second note at the pitch the first one is still holding, which is where
    "cancel the parked note-on this note-off belongs to" has to know which note-on it
    means. By pitch alone it does not: the first note's note-off cancelled the echo, and
    two sixteenths an eighth apart came out as one note held across both. */
void testAnEchoAtAPitchAlreadySoundingIsNotCancelled()
{
    std::printf ("a delayed note is not cancelled by the note it echoes\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, vel = 100 }\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, vel = 50, at = eighth }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    std::vector<int> when;          // the block each one came out in
    std::vector<int> what;          // its velocity, or -1 for a note-off

    for (auto block = 0; block < 40; ++block)
    {
        for (const auto& e : s.out())
        {
            CHECK (e.noteNumber() == 60);
            when.push_back (block);
            what.push_back (e.isNoteOn() ? e.velocity() : -1);
        }

        s.run();
    }

    // Two notes, not one: note-on, its end a sixteenth on, then the echo and its end.
    CHECK (what == std::vector<int> ({ 100, -1, 50, -1 }));

    // At 120bpm a beat is 24000 samples, so a sixteenth is 6000 and an eighth 12000 --
    // blocks 11, 23 and 35 of 512 are where those land.
    CHECK (when == std::vector<int> ({ 0, 11, 23, 35 }));
}

void testUnknownEmitKeyIsAnError()
{
    std::printf ("a typo in an emit table is an error, not a default\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch, dur = eighth, velocity = 100 }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("velocity") != std::string::npos);
    CHECK (s.size() == 1);   // the node degrades to pass-through
}

void testEmitNoteNeedsADuration()
{
    std::printf ("emit.note without a dur is an error\n");

    Script s { "function on.note(n) emit.note { pitch = 'C3' } end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("dur") != std::string::npos);
    CHECK (s.error().find ("needs a dur") != std::string::npos);
}

void testADurThatIsNotALengthSaysWhatItIs()
{
    std::printf ("a dur that is there but is not a length says so, not \"needs a dur\"\n");

    Script s { "function on.note(n) emit.note { pitch = 'C3', dur = {} } end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("table") != std::string::npos);
    CHECK (s.error().find ("needs a dur") == std::string::npos);
}

void testEmitCcBendTouchAndProgram()
{
    std::printf ("the other emitters mirror their callbacks\n");

    Script s { "function on.note(n)\n"
               "  emit.cc { number = modwheel, value = 100 }\n"
               "  emit.bend { value = -4096 }\n"
               "  emit.touch { value = 70 }\n"
               "  emit.touch { value = 70, pitch = 'C3' }\n"
               "  emit.program { number = 5 }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 5);
    CHECK (s.at (0).isCC() && s.at (0).ccNumber() == 1);
    CHECK (s.at (1).isPitchBend() && s.at (1).pitchBendValue() == 4096);
    CHECK (s.at (2).type() == MidiType::channelPressure && s.at (2).data1 == 70);
    CHECK (s.at (3).type() == MidiType::polyPressure && s.at (3).data1 == 60 && s.at (3).data2 == 70);
    CHECK (s.at (4).type() == MidiType::programChange && s.at (4).data1 == 5);
}

//==============================================================================
void testEventFieldsPerType()
{
    std::printf ("every event kind wears the field names its emitter takes\n");

    Script s { "function on.cc(c) c.value = c.value + 1 end\n"
               "function on.bend(b) b.value = b.value + 1 end\n"
               "function on.touch(t) log('touch', t.value, t.pitch) end\n"
               "function on.program(p) p.number = p.number + 1 end" };

    s.send (MidiEvent::controlChange (1, 11, 40, 0))
     .send (MidiEvent::make (MidiType::pitchBend, 1, 0, 0, 0))
     .send (MidiEvent::make (MidiType::channelPressure, 1, 55, 0, 0))
     .send (MidiEvent::make (MidiType::polyPressure, 1, 60, 55, 0))
     .send (MidiEvent::make (MidiType::programChange, 1, 4, 0, 0))
     .run();

    CHECK (s.size() == 5);
    CHECK (s.at (0).ccValue() == 41);
    CHECK (s.at (1).pitchBendValue() == 8192 - 8192 + 1);   // raw 0 reads as -8192
    CHECK (s.at (4).data1 == 5);

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (! logs.empty() && logs[0] == "touch 55.0 nil");
    CHECK (logs.size() > 1 && logs[1] == "touch 55.0 60.0");
}

void testOnOtherSeesTheRawForm()
{
    std::printf ("on.other is the raw escape hatch\n");

    Script s { "function on.other(e) e.data2 = 7 end" };

    s.send (MidiEvent::controlChange (1, 11, 40, 0)).run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).ccValue() == 7);
}

void testAtRetimesAnEvent()
{
    std::printf ("writing at re-times the event\n");

    Script s { "function on.note(n) n.at = n.at + sixteenth end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    // A sixteenth at 120bpm and 48k is 6000 samples, well past a 512-sample block.
    CHECK (s.size() == 0);
    CHECK (s.blocksUntilNoteOff (60) == -1);
}

//==============================================================================
void testTheVocabularyIsNumbers()
{
    std::printf ("the musical names are plain numbers\n");

    Script s { "function on.note(n)\n"
               "  log(fifth, octave, eighth, quarter / 3, mf, sustain, all)\n"
               "  log(note_number('C3'), note_number('C#3'), note_number('Db3'), note_number('C-1'))\n"
               "  log(note_name(61), note_name(60))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 3);
    CHECK (logs.size() > 0 && logs[0] == "7 12 0.5 0.33333333333333 80 64 0");
    CHECK (logs.size() > 1 && logs[1] == "60 61 61 12");
    CHECK (logs.size() > 2 && logs[2] == "C#3 C3");
}

void testPitchNamesAreAcceptedWhereverAPitchIs()
{
    std::printf ("a pitch name goes in wherever a pitch does\n");

    Script s { "function on.note(n)\n"
               "  n.pitch = 'C2'\n"
               "  emit.note { pitch = 'G#3', dur = eighth }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 2);
    CHECK (s.contains (MidiType::noteOn, 48));
    CHECK (s.contains (MidiType::noteOn, 68));
}

void testABadPitchNameIsAnError()
{
    std::printf ("a pitch name that is not one says so\n");

    Script s { "function on.note(n) n.pitch = 'H3' end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("not a note name") != std::string::npos);
}

void testScalesAreIndexedByDegree()
{
    std::printf ("a scale is indexed by degree and wraps its own octaves\n");

    // D3 is 62, because middle C is C3 = 60.
    Script s { "local s = scale('D3', 'dorian')\n"
               "function on.note(n)\n"
               "  log(s[0], s[2], s[7], s[-1], s.size)\n"
               "  log(s.snap(61), s:snap(61), s.contains(61), s:contains(62))\n"
               "  log(scale('C3', 'minor_pentatonic').size, scale('C3', { 0, 1, 5 }).size)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 3);
    CHECK (logs.size() > 0 && logs[0] == "62 65 74 60 7");
    CHECK (logs.size() > 1 && logs[1] == "60 60 false true");
    CHECK (logs.size() > 2 && logs[2] == "5 3");
}

//==============================================================================
/** What `log` says about the things the API hands out. A console line is read by a
    person in the middle of writing something, so an address in it is a dead end: the
    question was always which scale, which note, which step. */
void testLogNamesAScale()
{
    std::printf ("log names a scale rather than printing its address\n");

    Script s { "local notes = scale('G3', 'blues')\n"
               "function on.note(n)\n"
               "  log('Scale:', notes, 'Length:', notes.size)\n"
               "  log(scale('C3', { 0, 1, 5 }), scale('C3', 'minor').kind)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (logs.size() > 0 && logs[0] == "Scale: scale G3 blues [G3 A#3 C4 C#4 D4 F4] Length: 6");
    CHECK (logs.size() > 1 && logs[1] == "scale C3 custom [C3 C#3 F3] minor");
}

//==============================================================================
/** A chord chart is notation, and notation is the one kind of string this API takes
    apart. What `progression` has to get right is not the parsing but the reading: which
    chord covers which beat, and how long the notation says to hold it. */
void testAProgressionReadsAChart()
{
    std::printf ("a progression reads a chart and says which chord covers a beat\n");

    Script s { "local p = progression [[\n"
               "Title = Something\n"
               "A:\n"
               "Dm7 | G7 | CM7 | CM7 |\n"
               "]]\n"
               "function on.note(n)\n"
               "  log(p.bars, p.chords, p.beats)\n"
               "  log(p:at(0).symbol, p.at(4).symbol, p:at(9).symbol, p:at(16).symbol)\n"
               // The two CM7s are one chord written twice, which is the notation's way
               // of saying hold it -- so the span is eight beats and not four.
               "  log(p:at(9).from, p:at(9).to, p:at(9).beats, p:at(9).bar)\n"
               "  log(p:cycle(0), p:cycle(16), p:cycle(33))\n"
               "  log(p:at(0).next.symbol, p:at(0).previous.symbol, p:at(0).index)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 5);
    CHECK (logs.size() > 0 && logs[0] == "4 3 16.0");
    CHECK (logs.size() > 1 && logs[1] == "Dm7 G7 CM7 Dm7");     // 16 is the form coming round
    CHECK (logs.size() > 2 && logs[2] == "8.0 16.0 8.0 3");
    CHECK (logs.size() > 3 && logs[3] == "0 1 2");
    CHECK (logs.size() > 4 && logs[4] == "G7 CM7 1");           // previous wraps too
}

/** The bar's beats are shared by the chords in it, which is the lead sheet's rule: two
    chords in a 4/4 bar are two beats each and three are 2-1-1. It is the host that says
    how many beats there are, so the same chart in 3/4 divides differently. */
void testAProgressionSharesTheBeatsOfABar()
{
    std::printf ("chords in one bar share its beats, and the host owns how many\n");

    Script s { "local p = progression('Dm7 G7 CM7 | Am7 |')\n"
               "function on.note(n)\n"
               "  log(p:at(0).symbol, p:at(1).symbol, p:at(2).symbol, p:at(3).symbol)\n"
               "  log(p:at(2).from, p:at(2).to, p:at(3).from, p:at(3).to)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (logs.size() > 0 && logs[0] == "Dm7 Dm7 G7 CM7");
    CHECK (logs.size() > 1 && logs[1] == "2.0 3.0 3.0 4.0");
}

/** What the bass player was allowed to ignore and a pad is not. A number in the symbol
    names the top of a stack of thirds; an accidental in front of one names a single
    note instead. */
void testAChordCarriesItsTensions()
{
    std::printf ("a chord symbol reads back as the notes it names, tensions included\n");

    Script s { "local p = progression('Dm9 | Bbmaj7#11 | F6/9 | Csus2/E | C13 | NC |')\n"
               "local function tones(beat)\n"
               "  local c = p:at(beat)\n"
               "  local out = {}\n"
               "  for i, interval in ipairs(c.tones) do out[i] = c.root + interval end\n"
               "  return out\n"
               "end\n"
               "function on.note(n)\n"
               "  log(tones(0), p:at(0).scale.kind)\n"
               "  log(tones(4), tones(8), tones(12))\n"
               "  log(tones(16), p:at(12).bass, p:at(20).silent, tones(20))\n"
               "  log(p:at(0).contains(74), p:at(0):contains(73), p:at(0).snap(73))\n"
               // Indexed by its own notes: the ninth comes back as a second, and the
               // octave wrapping is the chord's job, exactly as it is a scale's.
               "  log(p:at(0).size, p:at(0)[0], p:at(0)[1], p:at(0)[4], p:at(0)[5], p:at(0)[-1])\n"
               "  log(p:at(20).size, p:at(20)[0], p:at(0).snap(66.6))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 6);
    // D F A C E -- the ninth is there, which is the whole difference from a Dm7.
    CHECK (logs.size() > 0 && logs[0] == "{62, 65, 69, 72, 76} dorian");
    CHECK (logs.size() > 1 && logs[1] == "{70, 74, 77, 81, 88} {65, 69, 72, 74, 79} {60, 62, 67}");
    // A thirteenth brings its ninth and leaves the eleventh out; NC has no notes at all.
    CHECK (logs.size() > 2 && logs[2] == "{60, 64, 67, 70, 74, 81} 64 true {}");
    CHECK (logs.size() > 3 && logs[3] == "true false 72");
    // D E F A C, then the octave; -1 walks down into the one below.
    CHECK (logs.size() > 4 && logs[4] == "5 62 64 72 74 60");
    // A silence has no notes to index. 66.6 is nearest F (65) measured from where it
    // actually is, and 73 sits exactly between C (72) and D (74), where the lower wins.
    CHECK (logs.size() > 5 && logs[5] == "0 nil 65");
}

/** Two rules about what a suffix names, both of which had been wrong. An accidental in
    front of a number says *that* note instead of the natural one, not as well as it; and
    an `add` names one note above the fifth without bringing a seventh with it. */
void testAnAlteredTensionReplacesTheNaturalOne()
{
    std::printf ("a bent tension replaces the natural one, and `add` brings no seventh\n");

    Script s { "local p = progression('C13b9 | Cm13#11 | CMadd9 | Cmaj9 |')\n"
               "local function tones(beat)\n"
               "  local c = p:at(beat)\n"
               "  local out = {}\n"
               "  for i, interval in ipairs(c.tones) do out[i] = c.root + interval end\n"
               "  return out\n"
               "end\n"
               "function on.note(n)\n"
               "  log(tones(0), tones(4))\n"
               "  log(tones(8), tones(12))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);

    // A thirteenth whose ninth is flat: Db, and no D beside it a semitone up. And a
    // minor thirteenth with a raised eleventh takes that one instead of its natural.
    CHECK (logs.size() > 0 && logs[0] == "{60, 64, 67, 70, 73, 81} {60, 63, 67, 70, 74, 78, 81}");

    // `Madd9` is a triad with a ninth in it; `maj9` is a seventh chord.
    CHECK (logs.size() > 1 && logs[1] == "{60, 64, 67, 74} {60, 64, 67, 71, 74}");
}

void testLogNamesAChordAndAProgression()
{
    std::printf ("log names a chord and a progression rather than printing an address\n");

    Script s { "local p = progression('Dm9 | NC |')\n"
               "function on.note(n)\n"
               "  log(p)\n"
               "  log(p:at(0))\n"
               "  log(p:at(4))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 3);
    CHECK (logs.size() > 0 && logs[0] == "progression 2 bars 2 chords");
    CHECK (logs.size() > 1 && logs[1] == "chord Dm9 [D3 F3 A3 C4 E4] dorian");
    CHECK (logs.size() > 2 && logs[2] == "chord NC");
}

/** The chart is a thing a person typed, so what it cannot read is said out loud rather
    than played as something else without a word. */
void testAProgressionIsLoudAboutWhatItCannotRead()
{
    std::printf ("a progression says what it could not read, and what it did instead\n");

    Script s { "local p = progression('C7 | Xyz9 | Cwobble |')\n"
               "function on.note(n) log(p.chords) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 3);
    CHECK (logs.size() > 0 && logs[0].find ("'Xyz9' is not a chord I can read") != std::string::npos);
    CHECK (logs.size() > 1 && logs[1].find ("I do not know 'Cwobble'") != std::string::npos);

    // A text control read at the top level is a 0, and this is where somebody finds out.
    Script t { "local p = progression(0)\nfunction on.note(n) end" };
    CHECK (t.error().find ("wants the text of a chord chart") != std::string::npos);

    Script u { "local p = progression('C7 |')\nlocal x = p.wobble\nfunction on.note(n) end" };
    CHECK (u.error().find ("nothing called p.wobble") != std::string::npos);

    Script v { "local p = progression('C7 |')\nlocal x = p:at(0).wobble\nfunction on.note(n) end" };
    CHECK (v.error().find ("nothing called c.wobble") != std::string::npos);
}

//==============================================================================
void testLogSaysWhatAnEventIs()
{
    std::printf ("log says what an event is, in the fields its handler sees\n");

    Script s { "function on.note(n) log(n) end\n"
               "function on.release(n) log(n) end\n"
               "function on.cc(c) log(c) end\n"
               "function on.bend(b) log(b) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    s.send (MidiEvent::controlChange (2, 1, 64)).run();
    s.send (MidiEvent::make (MidiType::pitchBend, 1, 0, 64)).run();
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 4);
    CHECK (logs.size() > 0 && logs[0] == "note C3 vel 100 ch 1");
    CHECK (logs.size() > 1 && logs[1] == "cc 1 value 64 ch 2");
    CHECK (logs.size() > 2 && logs[2] == "bend 0 ch 1");
    CHECK (logs.size() > 3 && logs[3] == "release C3 vel 0 ch 1");
}

void testLogSaysWhereAStepIs()
{
    std::printf ("log says which step a grid is on, and where in the bar\n");

    Script s { "every(quarter, function(x) log(x) end)" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.logs() == oneLog ("step 0 bar 1 beat 1"));
}

/** The other half of the same promise: a table nobody gave a metatable to -- a chord,
    a note-end, one a script built for itself -- is shown as what it holds. */
void testLogShowsWhatATableHolds()
{
    std::printf ("log shows a plain table as what it holds\n");

    Script s { "function on.note(n)\n"
               "  log(chord.min7)\n"
               "  log({ pitch = 60, vel = mf, ok = true })\n"
               "  log({ 1, 'two', { 3, { 4 } } })\n"
               "  log({}, 'and', { done = false })\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 4);
    CHECK (logs.size() > 0 && logs[0] == "{0, 3, 7, 10}");

    // Alphabetical: Lua seeds its string hashes per state, so its own order is not the
    // same twice, and two runs of one script have to read the same.
    CHECK (logs.size() > 1 && logs[1] == "{ok=true, pitch=60, vel=80}");

    // Two levels deep, and the third says there is more rather than pretending.
    CHECK (logs.size() > 2 && logs[2] == "{1, \"two\", {3, {...}}}");
    CHECK (logs.size() > 3 && logs[3] == "{} and {done=false}");
}

/** A line is built where it will end up, in a slot of a fixed size. What does not fit
    is lost from the end of the line -- never from the audio thread, which is the whole
    reason the ring is shaped this way. */
void testALongLogLineIsCutRatherThanDropped()
{
    std::printf ("a log line longer than the slot is cut, and the rest still arrives\n");

    Script s { "function on.note(n)\n"
               "  local t = {}\n"
               "  for i = 1, 100 do t[i] = i * 1000 end\n"
               "  log(t)\n"
               "  local wide = {}\n"
               "  for i = 1, 40 do wide['k' .. i] = i end\n"
               "  log(wide)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (logs.size() > 0 && logs[0].size() < 200 && logs[0].rfind ("{1000, 2000, ", 0) == 0);
    CHECK (logs.size() > 1 && logs[1].rfind ("{k1=1, k10=10, ", 0) == 0);
}

void testAnUnknownScaleOrChordIsAnError()
{
    std::printf ("an unknown scale or chord name is an error\n");

    Script s { "local s = scale('C3', 'phyrgian')\nfunction on.note(n) end" };
    CHECK (s.error().find ("no scale called") != std::string::npos);

    Script t { "local c = chord.minor7\nfunction on.note(n) end" };
    CHECK (t.error().find ("no chord called") != std::string::npos);
}

void testTransportIsReadable()
{
    std::printf ("transport is refreshed once per block\n");

    Script s { "function on.note(n)\n"
               "  log(transport.bpm, transport.playing, transport.sig_num, bar)\n"
               "  log(ms(20), sec(0.5))\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (logs.size() > 0 && logs[0] == "120.0 true 4 4.0");
    CHECK (logs.size() > 1 && logs[1] == "0.04 1.0");
}

void testRandomIsSeededPerNodeAndReseedable()
{
    std::printf ("random is deterministic, and the seed is the script's to choose\n");

    const char* code = "function on.note(n)\n"
                       "  random.seed(7)\n"
                       "  log(random(0, 100), random(0, 100), random(1))\n"
                       "end";

    Script a { code };
    a.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    Script b { code };
    b.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto first = a.logs();
    CHECK (first.size() == 1);
    CHECK (first == b.logs());
}

void testBiasedRandomLeansWhereItIsAsked()
{
    std::printf ("random.low, .high and .mid lean, and \"strong\" leans further\n");

    // The mean of a few hundred draws is enough to see a lean, and the sequence is
    // seeded, so what this measures is the same on every run.
    Script s { "function on.note(n)\n"
               "  local function mean(draw)\n"
               "    local total = 0\n"
               "    for i = 1, 400 do total = total + draw() end\n"
               "    return total / 400\n"
               "  end\n"
               "\n"
               "  random.seed(3)\n"
               "  local lo   = mean(function() return random.low() end)\n"
               "  local mid  = mean(function() return random.mid() end)\n"
               "  local hi   = mean(function() return random.high() end)\n"
               "  local lo_s = mean(function() return random.low(\"strong\") end)\n"
               "  local hi_s = mean(function() return random.high(\"strong\") end)\n"
               "\n"
               "  -- The same seed and the same draws: saying \"soft\" is saying the default.\n"
               "  random.seed(11)\n"
               "  local implied = mean(function() return random.mid() end)\n"
               "  random.seed(11)\n"
               "  local stated  = mean(function() return random.mid(\"soft\") end)\n"
               "\n"
               "  log(lo < mid, mid < hi, lo_s < lo, hi < hi_s,\n"
               "      math.abs(mid - 0.5) < 0.05, implied == stated)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true true true true true"));
}

void testBiasedRandomReadsARangeTheWayRandomDoes()
{
    std::printf ("a biased draw takes the ranges random() takes, strength or not\n");

    Script s { "local function within(v, lo, hi) return v >= lo and v <= hi end\n"
               "\n"
               "function on.note(n)\n"
               "  local unit, six, wide, seeded = true, true, true, true\n"
               "\n"
               "  for i = 1, 200 do\n"
               "    unit   = unit   and within(random.mid(), 0, 1) and random.mid() < 1\n"
               "    six    = six    and within(random.low(6), 1, 6)\n"
               "    wide   = wide   and within(random.high(10, 467, \"strong\"), 10, 467)\n"
               "    seeded = seeded and within(random.mid(-20, 20), -20, 20)\n"
               "  end\n"
               "\n"
               "  -- Both ends of a range are reachable, and a range of one is that one.\n"
               "  local lowest, highest = 99, -99\n"
               "\n"
               "  for i = 1, 400 do\n"
               "    local v = random.mid(1, 5)\n"
               "    lowest, highest = math.min(lowest, v), math.max(highest, v)\n"
               "  end\n"
               "\n"
               "  log(unit, six, wide, seeded, lowest, highest, random.low(4, 4))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true true true 1 5 4"));
}

void testAnUnknownBiasStrengthIsAnError()
{
    std::printf ("a strength that is not one of the two says so\n");

    Script s { "function on.note(n) log(random.low(1, 10, \"gentle\")) end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("not a strength") != std::string::npos);
}

/** The strength is the last argument if there is one, and with no arguments at all there
    is no last argument -- index 0 is not an empty slot, it is the one above the top, and
    it holds whatever the previous call at this depth left behind. `type("hello")` on the
    line before was enough to make the bare draw refuse "string" as a strength. */
void testABiasedDrawWithNoArgumentsReadsNoStrength()
{
    std::printf ("a biased draw with no arguments finds no strength, whatever is on the stack\n");

    // Each draw on a line of its own, which is the shape that finds it: the call lands on
    // the same stack slots type() has just finished with, and "string" is sitting in the
    // one a strength would have come in on.
    Script s { "function on.note(n)\n"
               "  local what = type('hello')\n"
               "  local a = random.low()\n"
               "  local b = random.high()\n"
               "  local c = random.mid()\n"
               "  log(what, a >= 0 and a <= 1, b >= 0 and b <= 1, c >= 0 and c <= 1)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();

    CHECK (s.error().empty());
    CHECK (logs.size() == 1);
    CHECK (logs.size() == 1 && logs[0] == "string true true true");
}

void testChanceIsTrueAsOftenAsItIsAsked()
{
    std::printf ("chance(odds) is true that often, and the odds are plain numbers\n");

    // A few hundred draws is enough to see the odds, and the sequence is seeded, so
    // what this measures is the same on every run.
    Script s { "function on.note(n)\n"
               "  local function share(odds)\n"
               "    local hits = 0\n"
               "    for i = 1, 600 do if chance(odds) then hits = hits + 1 end end\n"
               "    return hits / 600\n"
               "  end\n"
               "\n"
               "  random.seed(5)\n"
               "  local seldom, now_and_then, mostly = share(rarely), share(sometimes), share(often)\n"
               "  local coin = share(nil)\n"
               "\n"
               "  -- The odds are numbers, so arithmetic on them is arithmetic.\n"
               "  local halved = share(sometimes / 2)\n"
               "\n"
               "  log(rarely, sometimes, often,\n"
               "      math.abs(seldom - 0.1) < 0.05, math.abs(now_and_then - 0.3) < 0.05,\n"
               "      math.abs(mostly - 0.7) < 0.05, math.abs(coin - 0.5) < 0.05,\n"
               "      math.abs(halved - 0.15) < 0.05,\n"
               "      chance(0), chance(1))\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("0.1 0.3 0.7 true true true true true false true"));
}

void testChanceDrawsFromTheNodesOwnSequence()
{
    std::printf ("chance is the seeded sequence, so a bounce decides the same way twice\n");

    const char* code = "function on.note(n)\n"
                       "  random.seed(21)\n"
                       "  local answers = {}\n"
                       "  for i = 1, 8 do answers[i] = chance(often) and \"y\" or \"n\" end\n"
                       "  log(table.concat(answers))\n"
                       "end";

    Script a { code };
    a.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    Script b { code };
    b.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    // logs() drains what it reads, so the first answer is the one to keep.
    const auto first = a.logs();

    CHECK (first.size() == 1);
    CHECK (first == b.logs());
}

void testOddsOutsideZeroToOneAreAnError()
{
    std::printf ("chance(70) is percent, and percent is an error rather than an always\n");

    Script s { "function on.note(n) log(chance(70)) end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("odds are between 0 and 1") != std::string::npos);

    Script t { "function on.note(n) log(chance(-1)) end" };
    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (t.error().find ("odds are between 0 and 1") != std::string::npos);

    Script u { "function on.note(n) log(chance(\"often\")) end" };
    u.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (u.error().find ("wants odds between 0 and 1") != std::string::npos);
}

//==============================================================================
void testAWanderTakesTheRangesRandomTakes()
{
    std::printf ("a wander reads a range the way random does, and answers in kind\n");

    Script s { "local function within(v, lo, hi) return v >= lo and v <= hi end\n"
               "\n"
               "function on.note(n)\n"
               "  local unit, six, wide = true, true, true\n"
               "  local u, half_dozen, w = wander(), wander(6), wander(10, 467)\n"
               "\n"
               "  for i = 1, 200 do\n"
               "    local v = u()\n"
               "    unit = unit and within(v, 0, 1) and math.type(v) == \"float\"\n"
               "    six  = six  and within(half_dozen(), 1, 6)\n"
               "    wide = wide and within(w(), 10, 467)\n"
               "  end\n"
               "\n"
               "  -- Whole numbers wherever random() answers in whole numbers.\n"
               "  local whole = math.type(half_dozen()) == \"integer\" and math.type(w()) == \"integer\"\n"
               "\n"
               "  log(unit, six, wide, whole, wander(4, 4)())\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true true true 4"));
}

/** The reason a wander is declared rather than drawn out of the air. Two voices that
    ask at different rates each get a walk of their own; one wander between them would
    hand the slower of the two every eleventh value of a single walk, which is not a
    walk at all but a set of snapshots taken from one.
*/
void testTwoWandersAreTwoWalks()
{
    std::printf ("two wanders are two walks, whatever rate each of them is asked at\n");

    Script s { "function on.note(n)\n"
               "  random.seed(9)\n"
               "\n"
               "  local function furthest(take, times)\n"
               "    local far, last = 0, nil\n"
               "\n"
               "    for i = 1, times do\n"
               "      local v = take()\n"
               "      if last ~= nil then far = math.max(far, math.abs(v - last)) end\n"
               "      last = v\n"
               "    end\n"
               "\n"
               "    return far\n"
               "  end\n"
               "\n"
               "  -- One voice asks ten times a tick, the other once. Each owns its wander,\n"
               "  -- and each sees a walk: no two values it is handed are strangers.\n"
               "  local busy, sparse = wander(0, 100).step(3), wander(0, 100).step(3)\n"
               "  local far_busy   = furthest(busy, 600)\n"
               "  local far_sparse = furthest(sparse, 60)\n"
               "\n"
               "  -- And what one wander shared between the two would have handed the sparse\n"
               "  -- voice: every eleventh value of a single walk, which is no walk at all.\n"
               "  local shared = wander(0, 100).step(3)\n"
               "  local far_shared = furthest(function()\n"
               "    for i = 1, 10 do shared() end\n"
               "    return shared()\n"
               "  end, 60)\n"
               "\n"
               "  log(far_busy <= 4, far_sparse <= 4, far_shared > 10)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true true"));
}

void testAWanderStepsAsFarAsItIsTold()
{
    std::printf ("step() is how far one step may go, and a step of nothing holds still\n");

    Script s { "function on.note(n)\n"
               "  local held = wander(0, 100).step(0)\n"
               "  local first, second = held(), held()\n"
               "\n"
               "  local w = wander(0, 100)\n"
               "  w:step(1)                      -- the colon reaches it too\n"
               "\n"
               "  local far, last = 0, w()\n"
               "\n"
               "  for i = 1, 300 do\n"
               "    local v = w()\n"
               "    far = math.max(far, math.abs(v - last))\n"
               "    last = v\n"
               "  end\n"
               "\n"
               "  log(first, second, far <= 2)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("50 50 true"));
}

/** Reflected at the ends rather than clamped: both ends are reached and neither is
    a place the walk settles on.
*/
void testAWanderTurnsBackAtItsEnds()
{
    std::printf ("a wander turns back at its ends rather than piling up against them\n");

    Script s { "function on.note(n)\n"
               "  random.seed(2)\n"
               "  local w = wander(1, 5)\n"
               "  local lowest, highest, pinned = 99, -99, 0\n"
               "\n"
               "  for i = 1, 400 do\n"
               "    local v = w()\n"
               "    lowest, highest = math.min(lowest, v), math.max(highest, v)\n"
               "    if v == 1 or v == 5 then pinned = pinned + 1 end\n"
               "  end\n"
               "\n"
               "  log(lowest, highest, pinned < 200)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("1 5 true"));
}

void testAWanderAsksItsRangeEveryStep()
{
    std::printf ("a range that is a function is asked at every step, so a knob can move it\n");

    Script s { "function on.note(n)\n"
               "  local top = 3\n"
               "  local w = wander(0, function() return top end)\n"
               "  local inside = true\n"
               "\n"
               "  for i = 1, 50 do inside = inside and w() <= 3 end\n"
               "\n"
               "  top = 30\n"
               "  local reached = false\n"
               "\n"
               "  for i = 1, 200 do\n"
               "    local v = w()\n"
               "    inside = inside and v >= 0 and v <= 30\n"
               "    reached = reached or v > 3\n"
               "  end\n"
               "\n"
               "  log(inside, reached)\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true"));
}

void testAWanderDrawsFromTheNodesOwnSequence()
{
    std::printf ("a wander walks the seeded sequence, so a bounce walks the same way twice\n");

    const char* code = "function on.note(n)\n"
                       "  random.seed(13)\n"
                       "  local w = wander(0, 24)\n"
                       "  local steps = {}\n"
                       "  for i = 1, 12 do steps[i] = w() end\n"
                       "  log(table.concat(steps, \" \"))\n"
                       "end";

    Script a { code };
    a.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    Script b { code };
    b.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    // logs() drains what it reads, so the first answer is the one to keep.
    const auto first = a.logs();

    CHECK (first.size() == 1);
    CHECK (first == b.logs());
}

void testAWanderSaysWhereItStands()
{
    std::printf ("log(w) says where a wander stands and what it is walking in\n");

    Script s { "function on.note(n)\n"
               "  local w = wander(0, 10).step(0)\n"
               "  log(w)\n"
               "  w()\n"
               "  log(w)\n"
               "  log(wander())\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();

    CHECK (s.error().empty());
    CHECK (logs.size() == 3);
    CHECK (logs.size() > 0 && logs[0] == "wander of 0 to 10, not stepped yet");
    CHECK (logs.size() > 1 && logs[1] == "wander 5 of 0 to 10");
    CHECK (logs.size() > 2 && logs[2] == "wander of 0 to 1, not stepped yet");
}

void testAWanderRefusesWhatIsNotARange()
{
    std::printf ("a wander says so when its range, or its step, is not a distance\n");

    Script s { "function on.note(n) log(wander(\"wide\")()) end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("wants its top to be a number") != std::string::npos);

    Script t { "function on.note(n) log(wander(0, 9).step(-1)()) end" };
    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (t.error().find ("steps by a distance") != std::string::npos);

    Script u { "function on.note(n)\n"
               "  local w = wander(0, function() return \"nine\" end)\n"
               "  log(w())\n"
               "end" };
    u.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (u.error().find ("has to return a number") != std::string::npos);

    // A third number is the shape random() would suggest, and it is the step. Said,
    // rather than accepted and ignored.
    Script v { "function on.note(n) log(wander(0, 9, 2)()) end" };
    v.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (v.error().find ("with .step(x)") != std::string::npos);
}

//==============================================================================
void testMisspelledCallbackIsAnError()
{
    std::printf ("a misspelled callback is an error, not a handler that never fires\n");

    Script s { "function on.noteOn(n) end" };
    CHECK (s.error().find ("no callback called on.noteOn") != std::string::npos);

    Script t { "on.note = 3" };
    CHECK (t.error().find ("has to be a function") != std::string::npos);
}

/** Lua would have kept the second and said nothing, which is one handler that never
    runs. A part has been refused this since it was written; a callback had not. */
void testACallbackDeclaredTwiceIsAnError()
{
    std::printf ("a callback declared twice is an error, not the second one winning\n");

    Script s { "function on.note(n) end\n"
               "function on.note(n) end" };

    CHECK (s.error().find ("on.note is declared twice") != std::string::npos);

    // Taking one away on purpose is not declaring it twice.
    Script t { "function on.note(n) end\n"
               "on.note = nil\n"
               "function on.note(n) log('second') end" };

    CHECK (t.error().empty());
}

/** A parameter named after something the API already means, caught before the script
    ever runs from the function's own parameter names so the whole class goes at once. */
void testAParameterMayNotShadowTheVocabulary()
{
    std::printf ("a handler parameter that shadows the vocabulary is a compile error\n");

    Script s { "function on.note(sixteenth)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth }\n"
               "end" };

    CHECK (s.error().find ("sixteenth") != std::string::npos);
    CHECK (s.error().find ("already") != std::string::npos);

    // Parts are read the same way, and so is anything else the API brought.
    Script t { "function part.a(transport) end" };
    CHECK (t.error().find ("transport") != std::string::npos);

    // One letter is obviously a local, and `n`, `s` and `p` are what people write.
    Script u { "function on.note(p) log(p.pitch) end" };
    CHECK (u.error().empty());

    // A name the script itself declared is the script's own business.
    Script v { "riff = 3\n"
               "function on.note(riff) end" };

    CHECK (v.error().empty());

    // What lands in `parts` for every(d, f) is a wrapper the prelude wrote, so the body
    // has to be read separately -- and it is the idiom that replaced on.step, which is
    // where this mistake was reported from in the first place.
    Script w { "every(sixteenth, function(sixteenth)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth }\n"
               "end)" };

    CHECK (w.error().find ("sixteenth") != std::string::npos);
    CHECK (w.error().find ("already") != std::string::npos);
}

/** The pool a line runs on is built after the top level, so a line asked for there was
    handed a slot with no thread in it. Taking the host down is not an answer to "start
    this now": it says what to reach for instead. */
void testALineAtTheTopLevelIsAnError()
{
    std::printf ("line() at the top level says so, rather than running on nothing\n");

    Script s { "line(function() rest(quarter) end)\n"
               "function on.note(n) end" };

    CHECK (s.error().find ("top level") != std::string::npos);

    // From a handler it is what it always was.
    Script t { "function on.note(n) line(function() rest(quarter) end) end" };
    CHECK (t.error().empty());

    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (t.error().empty());
}

/** A host reporting a bar of no beats is reporting that it has nothing to say. `bar`
    would be zero, and a script dividing a position by it gets NaN -- which spreads
    silently through the arithmetic and back out through an emit. */
void testAZeroTimeSignatureDoesNotPoisonTheArithmetic()
{
    std::printf ("a time signature of zero is corrected, not turned into NaN\n");

    Script s { "every(quarter, function(x) log(x.bar, x.beat_in_bar, x.phase, bar) end)" };

    s.test.context.transport.isPlaying = true;
    s.test.context.transport.timeSigNumerator = 0;
    s.run (24000);

    CHECK (s.logs() == oneLog ("1 1 0.0 4.0"));
}

/** The epsilon that picks the next grid point does not protect the wait it implies: a
    start position a bit-width above a multiple made that point a hair behind the loop,
    and a negative rest is refused -- which took the whole node into pass-through. */
void testAGridStartingJustPastAPointStillRuns()
{
    std::printf ("a grid starting a bit-width past a point runs, rather than failing\n");

    for (const auto ppq : { 8.0, 8.000000000000002, 16.000000000000004, 4.000000000000001 })
    {
        Script s { "every(quarter, function(x) log(x.index) end)" };

        s.test.context.transport.isPlaying = true;
        s.test.context.transport.ppqPosition = ppq;
        s.run (24000);

        CHECK (s.error().empty());
        CHECK (! s.logs().empty());
    }
}

void testASyntaxErrorIsReportedWithoutRunningTheScript()
{
    std::printf ("a script can be checked for syntax without being run\n");

    // The line, and the same "script:" prefix every other message carries, because the
    // editor lights the line up by reading it back out of the text.
    const auto missingEnd = checkScriptSyntax ("function on.note(n)\n  n.pitch = 60\n");
    CHECK (missingEnd.find ("script:") == 0);
    CHECK (missingEnd.find ("'end'") != std::string::npos);

    CHECK (checkScriptSyntax ("function on.note(n) n.pitch = 60 end").empty());

    // Everything the top level would say is beyond a parse: half-written is not broken.
    CHECK (checkScriptSyntax ("local x = 1").empty());
    CHECK (checkScriptSyntax ("params.amount = Wobble(\"nope\")").empty());

    // And nothing of it runs, so a script that would hang the moment it did cannot hang
    // the editor for asking whether it parses.
    CHECK (checkScriptSyntax ("while true do end\nfunction on.note(n) end").empty());
}

void testATopLevelThatNeverFinishesIsStopped()
{
    std::printf ("a loop outside a handler is stopped rather than hanging whoever asked\n");

    // Building the node *runs* the top level -- that is how anything finds out what a
    // script declares -- and everything that does it does it on the message thread: the
    // editor applying a patch, a rescan of the library, the assistant checking a script
    // it has just written. So this test hanging is the bug it is here for. The loop
    // allocates nothing, which is what gets it past the memory ceiling.
    const auto spinning = inspectScript ("while true do end\nfunction on.note(n) end");
    CHECK (spinning.error.find ("top level never finished") != std::string::npos);

    // Through the graph as well, which is the path a patch takes.
    Script s { "while true do end\nfunction on.note(n) end" };
    CHECK (s.error().find ("top level never finished") != std::string::npos);

    // The budget is for a script that never ends, not for one that thinks first: a top
    // level may work something out, and this is far more than any of them spends.
    const auto working = inspectScript ("local t = {}\n"
                                        "for i = 1, 100000 do t[i] = i % 12 end\n"
                                        "function on.note(n) n.pitch = n.pitch + t[1] end");
    CHECK (working.error.empty());
}

void testAScriptHasToClaimSomething()
{
    std::printf ("a script that claims nothing would never be reached\n");

    Script s { "local x = 1" };
    CHECK (s.error().find ("no on.* handler") != std::string::npos);

    // The node keeps running -- it just passes what comes in straight through.
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.size() == 1);
}

void testTransportStartAndReset()
{
    std::printf ("on.start and on.reset follow the transport\n");

    Script s { "function on.start() log('start') end\n"
               "function on.reset() log('reset') end\n"
               "function on.note(n) end" };

    s.run();                     // the node was just built, so it starts from reset
    CHECK (s.logs() == oneLog ("reset"));

    s.test.context.transport.isPlaying = true;
    s.run();
    CHECK (s.logs() == oneLog ("start"));

    s.run();
    CHECK (s.logs().empty());

    s.test.context.transport.isPlaying = false;
    s.run();
    CHECK (s.logs() == oneLog ("reset"));
}

/** A line resting until bar 5 has no answer when the playhead jumps to bar 9, and
    neither has a note the script is holding down. */
void testRelocatingTheTransportEndsGeneratedNotes()
{
    std::printf ("a transport jump kills what the script was holding\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch, dur = bar * 4 }\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run();                                              // consume the initial reset
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOn());

    s.test.context.transport.ppqPosition += 16.0;         // the user drags the playhead
    s.run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOff());
    CHECK (s.at (0).noteNumber() == 60);
}

void testTooManyHeldNotesIsReported()
{
    std::printf ("the ceiling on held generated notes is reported, not silently hit\n");

    // Past whatever the ceiling is, without caring what the number is: a chord under a
    // delay is meant to fit, and a script holding hundreds of notes at once is not.
    Script s { "function on.note(n)\n"
               "  for i = 0, 399 do emit.note { pitch = 20 + i % 100, dur = 'gate' } end\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("notes at once") != std::string::npos);
}

//==============================================================================
void testParametersBuildTheDescriptor()
{
    std::printf ("the controls a script declares are the ones the inspector shows\n");

    Script s { "params.semis = Knob(\"Transpose\").range(-24, 24).step(1).unit(\"st\")\n"
               "params.mode  = Choice():options(\"up\", \"down\", \"random\"):default(\"down\")\n"
               "params.root  = Note().default(\"C3\")\n"
               "params.latch = Toggle()\n"
               "params.chan  = Channel().default(all)\n"
               "params.which = Controller().default(expression)\n"
               "params.label = Text().default(\"hello\")\n"
               "params.chart = TextArea().default(\"C7 | F7\")\n"
               "function on.note(n) end" };

    CHECK (s.error().empty());

    const auto* p = s.declared();
    CHECK (p != nullptr);

    if (p == nullptr)
        return;

    // Slot 0 is the script body; the rest are in declaration order, which is the
    // whole reason parameters are assigned one at a time rather than as a table.
    CHECK (p->size() == 9);
    CHECK ((*p)[0].id == "code" && (*p)[0].type == ParamType::code);

    CHECK ((*p)[1].id == "semis" && (*p)[1].name == "Transpose");
    CHECK ((*p)[1].type == ParamType::integer);       // .step(1) is what makes it integral
    CHECK ((*p)[1].minValue == -24 && (*p)[1].maxValue == 24);
    CHECK ((*p)[1].unit == "st");
    CHECK ((*p)[1].defaultValue == 0);

    CHECK ((*p)[2].type == ParamType::choice);
    const std::vector<std::string> options { "up", "down", "random" };
    CHECK ((*p)[2].choices == options);
    CHECK ((*p)[2].defaultValue == 1);

    CHECK ((*p)[3].type == ParamType::note && (*p)[3].defaultValue == 60);
    CHECK ((*p)[4].type == ParamType::toggle && (*p)[4].name == "Latch");
    CHECK ((*p)[5].type == ParamType::channel && (*p)[5].defaultValue == 0);
    CHECK ((*p)[6].type == ParamType::cc && (*p)[6].defaultValue == 11);
    CHECK ((*p)[7].type == ParamType::text && (*p)[7].defaultText == "hello");
    CHECK ((*p)[8].type == ParamType::textarea && (*p)[8].defaultText == "C7 | F7");
}

/** A TextArea is a Text with room in it: the same read-once string, and the same
    absence from everything numeric. What it is for is the thing a script wants a
    person to type several lines of -- a chord chart, a pattern, a list. */
void testTextAreaIsReadOnceAsAString()
{
    std::printf ("a TextArea reaches the script as its string, defaults included\n");

    const char* code = "params.chart = TextArea(\"Chords\").default(\"C7 | F7\")\n"
                       "params.note = Text(\"Note\").default(\"unset\")\n"
                       "function on.note(n) log(params.chart, params.note) end";

    TestGraph typed;
    CHECK (typed.build ({ { node ("in", "midi.in"),
                            node ("s", "script", {}, { { "code", code },
                                                       { "chart", "Dm7 G7 | CM7" } }),
                            node ("out", "midi.out") },
                          { cable ("in", "s"), cable ("s", "out") } }));

    typed.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    typed.run (512);

    const auto logs = typed.logsOf ("s");
    CHECK (logs.size() == 1);
    CHECK (! logs.empty() && logs[0] == "Dm7 G7 | CM7 unset");   // typed wins, untyped defaults

    // Not automatable: the slot it keeps in the numeric set is a placeholder, and a
    // number written into it changes nothing about what the script reads.
    Script s { code };
    CHECK (s.error().empty());

    const auto* declared = s.declared();
    CHECK (declared != nullptr && (*declared)[1].isTextual());

    s.setParam ("chart", 1.0);
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto after = s.logs();
    CHECK (after.size() == 1);
    CHECK (! after.empty() && after[0] == "C7 | F7 unset");
}

void testParametersReadBackAsTheRightThing()
{
    std::printf ("names go in, numbers come out -- except where a number means nothing\n");

    Script s { "params.semis = Knob(\"Transpose\").range(-24, 24).step(1)\n"
               "params.mode  = Choice().options(\"up\", \"down\")\n"
               "params.root  = Note().default(\"C3\")\n"
               "params.latch = Toggle()\n"
               "function on.note(n)\n"
               "  log(params.semis, params.mode, params.root, params.latch)\n"
               "  if params.latch then log('latched') end\n"
               "end" };

    s.setParam ("semis", 7);
    s.setParam ("mode", 1);
    s.setParam ("latch", 1);
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (! logs.empty() && logs[0] == "7.0 down 60.0 true");
    CHECK (logs.size() > 1 && logs[1] == "latched");
}

void testAParameterActuallyDoesSomething()
{
    std::printf ("a knob the script declared moves what the script does\n");

    Script s { "params.semis = Knob().range(-24, 24).step(1)\n"
               "function on.note(n) n.pitch = n.pitch + params.semis end" };

    s.setParam ("semis", 12);
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 72);
}

void testWritingToAParameterIsAnError()
{
    std::printf ("params is the user's to set, not the script's\n");

    Script s { "params.semis = Knob()\n"
               "function on.note(n) params.semis = 1 end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.error().find ("not the script") != std::string::npos);
}

void testABadControlIsAnError()
{
    std::printf ("a control that is not one says so\n");

    Script s { "params.semis = 3\nfunction on.note(n) end" };
    CHECK (s.error().find ("has to be a control") != std::string::npos);

    Script t { "params.mode = Choice()\nfunction on.note(n) end" };
    CHECK (t.error().find ("no .options()") != std::string::npos);

    Script u { "params.a = Knob()\nparams.a = Knob()\nfunction on.note(n) end" };
    CHECK (u.error().find ("declared twice") != std::string::npos);
}

void testOnParamFiresAfterCompileAndOnChange()
{
    std::printf ("on.param fires after compile and whenever a control moves\n");

    Script s { "params.grid = Choice().options(\"1/8\", \"1/16\")\n"
               "params.gain = Knob()\n"
               "function on.param(name) log('param', name) end\n"
               "function on.note(n) end" };

    s.run();
    CHECK (s.logs() == oneLog ("param nil"));

    s.run();
    CHECK (s.logs().empty());

    s.setParam ("gain", 0.5);
    s.run();
    CHECK (s.logs() == oneLog ("param gain"));
}

/** A script that declares nothing has nothing but its own body -- and says so, rather
    than saying nothing. An answer of "no list" would be read as "unchanged", and the
    controls of whatever the script used to declare would stay on screen. */
void testAScriptThatDeclaresNothingHasNoControls()
{
    std::printf ("a script that declares nothing has no controls, and says so\n");

    Script s { "function on.note(n) n.pitch = n.pitch + octave end" };

    const auto* declared = s.declared();
    CHECK (declared != nullptr);
    CHECK (declared != nullptr && declared->size() == 1);
    CHECK (declared != nullptr && (*declared)[0].id == "code");

    auto* node = s.test.graph->findNode ("s");
    CHECK (node->parameters.size() == 1);              // the script body, and that is all
    CHECK (node->parameters.getDescriptors()[0].id == "code");

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.size() == 1);
    CHECK (s.at (0).noteNumber() == 72);
}

void testTheDefaultScriptDemonstratesTheApi()
{
    std::printf ("the default script compiles, and the fifth follows the key\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"), node ("s", "script"), node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));
    CHECK (test.errorOf ("s").empty());

    auto* script = test.graph->findNode ("s");
    script->parameters.setById ("semis", 12);
    script->parameters.setById ("fifth", 1);

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 2);
    CHECK (test.output[0].noteNumber() == 79);   // the fifth, emitted first
    CHECK (test.output[1].noteNumber() == 72);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    // Both ends arrive: the transposed note-off, and the gate on the added fifth.
    CHECK (test.output.size() == 2);
    CHECK (test.output[0].isNoteOff() && test.output[1].isNoteOff());
}

//==============================================================================
/** A grid is locked to the host timeline: a step lands on a multiple of the division
    in ppq, so the same bar plays the same thing however the playhead got there. */
void testEveryFiresOnTheGrid()
{
    std::printf ("every() fires on the grid, and only while the transport runs\n");

    Script s { "every(quarter, function(x) log(x.index, x.bar, x.beat_in_bar) end)" };

    // Stopped: nothing, however many blocks go by.
    s.run (24000).run (24000);
    CHECK (s.logs().empty());

    s.test.context.transport.isPlaying = true;

    // One beat per block at 120bpm and 48k, so exactly one step per block.
    s.run (24000);
    CHECK (s.logs() == oneLog ("0 1 1"));

    s.run (24000);
    CHECK (s.logs() == oneLog ("1 1 2"));

    s.run (24000).run (24000);
    s.logs();

    s.run (24000);
    CHECK (s.logs() == oneLog ("4 2 1"));   // the downbeat of the second bar
}

void testEveryTakesItsDivisionWhereItIsWritten()
{
    std::printf ("the grid is every()'s argument, in the note values everything else uses\n");

    Script s { "count = 0\n"
               "function part.a()\n"
               "  for s in every(quarter / 3) do count = count + 1 end\n"
               "end\n"
               "function on.reset() log('steps', count) end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);   // one beat: three triplets
    s.logs();        // the node was just built, so it opened with a reset

    s.test.context.transport.isPlaying = false;
    s.run (512);

    CHECK (s.logs() == oneLog ("steps 3"));
}

/** Two grids at unrelated divisions in one script, which is the whole reason the
    division moved out of a global and into the loop that waits on it. */
void testTwoGridsInOneScript()
{
    std::printf ("two every() loops at different divisions are two voices\n");

    Script s { "function part.slow() for s in every(quarter) do log('slow', s.index) end end\n"
               "function part.fast() for s in every(quarter / 2) do log('fast', s.index) end end" };

    CHECK (s.error().empty());

    s.test.context.transport.isPlaying = true;
    s.run (24000);   // one beat: one slow step, two fast ones

    CHECK (s.logs() == (std::vector<std::string> { "slow 0", "fast 0", "fast 1" }));
}

/** Every grid point once, and none of them twice. The step clock this replaced fired
    three of the 512 points below a second time -- at beats 8, 24 and 32, where the
    block boundary lands exactly on a sixteenth and its epsilon rounded the same index
    into two consecutive blocks. A doubled note-on is also a doubled note-off owed. */
void testEveryGridPointFiresExactlyOnce()
{
    std::printf ("a grid point fires once: no duplicate at a block boundary, and none missed\n");

    Script s { "seen = {}\n"
               "count = 0\n"
               "every(sixteenth, function(x)\n"
               "  count = count + 1\n"
               "  if seen[x.index] then log('twice', x.index) end\n"
               "  seen[x.index] = true\n"
               "end)\n"
               "function on.cc(c) log('count', count) end" };

    s.test.context.transport.isPlaying = true;

    // 128 beats in 512-sample blocks at 120bpm and 48k: exactly 512 sixteenths, and
    // beats 8, 24 and 32 are among the ones that land on a block boundary.
    for (auto block = 0; block < 6000; ++block)
        s.run (512);

    CHECK (s.logs().empty());   // nothing fired twice

    s.send (MidiEvent::controlChange (1, 1, 1, 0)).run (512);
    CHECK (s.logs() == oneLog ("count 512"));
}

/** The one thing the old dedicated step clock did that a woken line had to learn:
    grid points and arriving events are one stream ordered by where they land, and an
    event that lands with a grid point comes first. An arpeggiator is unwritable
    otherwise -- the chord pressed at the top of the block is what the step plays. */
void testAGridPointSeesAnEventFromTheSameBlock()
{
    std::printf ("an event landing on a grid point is seen before the step that plays it\n");

    Script s { "local held = 0\n"
               "function on.note(n) held = n.pitch; return false end\n"
               "every(quarter, function(x) log(held) end)" };

    s.test.context.transport.isPlaying = true;

    // Both at sample 0 of the very first block: the note-on and the grid point at ppq 0.
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (24000);

    CHECK (s.logs() == oneLog ("60.0"));
}

void testEveryPositionIsAbsolute()
{
    std::printf ("starting from the middle gives the position, not a count from zero\n");

    Script s { "every(quarter, function(x) log(x.index, x.bar, x.beat_in_bar, x.phase) end)" };

    s.test.context.transport.isPlaying = true;
    s.test.context.transport.ppqPosition = 34.0;   // bar 9, beat 3
    s.run (24000);

    CHECK (s.logs() == oneLog ("34 9 3 0.5"));
}

/** s.grid is what the global `step` used to be read for: how long one step is, asked
    of the step rather than of the node, so two loops can disagree about it. */
void testTheStepKnowsItsOwnGrid()
{
    std::printf ("s.grid is the division the step belongs to\n");

    Script s { "function part.a() for s in every(quarter) do log('a', s.grid) end end\n"
               "function part.b() for s in every(eighth) do log('b', s.grid) end end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.logs() == (std::vector<std::string> { "a 1.0", "b 0.5", "b 0.5" }));
}

/** A division that is a function is asked again before every wait, which is what a
    rate on a knob needs -- there is no global left to write it to. How long to wait has
    to be settled before waiting, so a knob moved mid-wait lands on the wait after it:
    the step that arrives is still a step of the grid that was asked for. */
/** `ms()` needs a tempo and the top level has none -- it runs while the node is built,
    before the host has said anything. It used to answer against a placeholder, so
    `ms(223)` came back as five figures of beats: a length that looks like one and is not.
    That is also why a wall-clock division has to be a function. */
void testWallClockNeedsATempo()
{
    std::printf ("ms() at the top level says it has no tempo, instead of answering wrong\n");

    Script s { "local slap = ms(20)\n"
               "function on.note(n) emit.note { pitch = n.pitch, dur = eighth, at = slap } end" };

    CHECK (s.error().find ("no tempo") != std::string::npos);
    CHECK (Script { "function on.note(n) log(sec(1)) end" }.error().empty());

    // Inside a handler there is a tempo: one second is two beats at 120bpm.
    Script t { "function on.note(n) log(ms(500), sec(1)) end" };
    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (t.logs() == oneLog ("1.0 2.0"));

    // And a wall-clock grid works, because the division is asked once there is one.
    Script u { "every(function() return ms(250) end, function(x) log(x.grid) end)" };
    u.test.context.transport.isPlaying = true;
    u.run (24000);

    CHECK (u.error().empty());
    CHECK (u.logs() == (std::vector<std::string> { "0.5", "0.5" }));
}

void testAGridCanFollowAParameter()
{
    std::printf ("every() takes a function, for a grid that follows a knob\n");

    Script s { "params.rate = Choice(\"Rate\").options(\"1/4\", \"1/8\").default(\"1/4\")\n"
               "local function rate() return params.rate == \"1/4\" and quarter or eighth end\n"
               "function part.a() for s in every(rate) do log(s.grid) end end" };

    CHECK (s.error().empty());

    s.test.context.transport.isPlaying = true;
    s.run (24000);
    CHECK (s.logs() == oneLog ("1.0"));

    // Moved while the loop is waiting out the quarter it already asked for.
    s.setParam ("rate", 1.0);
    s.run (24000);

    CHECK (s.logs() == (std::vector<std::string> { "1.0", "0.5" }));

    // From here it is an eighth grid: two steps a beat.
    s.run (24000);
    CHECK (s.logs() == (std::vector<std::string> { "0.5", "0.5" }));
}

void testAGeneratorNeedsNoInput()
{
    std::printf ("a script that is only a grid plays without anything coming in\n");

    Script s { "params.key = Note(\"Key\").default(\"A1\")\n"
               "local tones\n"
               "function on.param() tones = scale(params.key, \"minor_pentatonic\") end\n"
               "every(quarter, function(x)\n"
               "  emit.note { pitch = tones[x.index % 5], dur = eighth,\n"
               "              vel = x.beat_in_bar == 1 and f or mp }\n"
               "end)" };

    CHECK (s.error().empty());

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.error().empty());

    // An eighth is half of this block, so both ends of the note land inside it: the
    // engine owns the note-off here as everywhere.
    CHECK (s.size() == 2);
    CHECK (s.at (0).isNoteOn());
    CHECK (s.at (0).noteNumber() == 45);   // A1, since middle C is C3 = 60
    CHECK (s.at (0).velocity() == 96);     // f, on the downbeat
    CHECK (s.at (1).isNoteOff() && s.at (1).noteNumber() == 45);
    CHECK (s.at (1).sampleOffset == 12000);
}

void testGateFromAStepIsAnError()
{
    std::printf ("dur = \"gate\" from a grid has nothing to tie to, and says so\n");

    Script s { "every(quarter, function(x) emit.note { pitch = 'C3', dur = 'gate' } end)" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.error().find ("gate") != std::string::npos);
}

void testEveryWantsANoteValue()
{
    std::printf ("every() with something that is not a division says so\n");

    Script s { "function part.a() for s in every(0) do end end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.error().find ("note value") != std::string::npos);
}

void testOnBlockFiresOncePerBlock()
{
    std::printf ("on.block fires once per block, with the transport\n");

    Script s { "function on.block(t) log('block', t.bpm, t.playing) end" };

    s.run();
    CHECK (s.logs() == oneLog ("block 120.0 false"));

    s.test.context.transport.isPlaying = true;
    s.run();
    CHECK (s.logs() == oneLog ("block 120.0 true"));
}

/** A grid loop plays one phrase at a time by construction: the body has to come back
    before the loop can wait again, so the points it outlasted have simply gone by. */
void testARestInAStepPausesThePart()
{
    std::printf ("a rest in a grid body pauses the part: steps inside it do not fire\n");

    Script s { "every(quarter, function(x)\n"
               "  emit.note { pitch = 60 + x.index, dur = eighth, vel = mf }\n"
               "  rest(quarter * 1.5)\n"
               "end)" };

    s.test.context.transport.isPlaying = true;

    // One beat per block at 120bpm and 48k: the step at beat 0 rests until 1.5, so
    // beat 1 passes silently and beat 2 plays -- every other step, as long as it runs.
    std::vector<int> pitches;

    for (auto beat = 0; beat < 6; ++beat)
    {
        s.run (24000);

        for (const auto& e : s.out())
            if (e.isNoteOn())
                pitches.push_back (e.noteNumber());
    }

    CHECK (pitches == (std::vector<int> { 60, 62, 64 }));

    // Intended, and still worth a line on the console the first time.
    const auto logs = s.logs();
    CHECK (! logs.empty() && logs[0].find ("grid point passed") != std::string::npos);
}

void testOnBlockWaitsForItsLastCall()
{
    std::printf ("on.block is a clock too: while its last call rests, it does not fire\n");

    Script s { "count = 0\n"
               "function on.block(t)\n"
               "  count = count + 1\n"
               "  emit.cc { number = 1, value = count }\n"
               "  rest(quarter)\n"
               "end" };

    auto fired = 0;

    for (auto block = 0; block < 100; ++block)
    {
        s.run (512);

        for (const auto& e : s.out())
            if (e.isCC())
                ++fired;
    }

    // A hair over two beats of blocks: once at the start, once a beat after that --
    // never once per block.
    CHECK (fired == 3);
}

void testAFullPoolPassesEventsThroughUnprocessed()
{
    std::printf ("a note arriving with every line busy passes through, not into silence\n");

    Script s { "function on.start()\n"
               "  for i = 1, 31 do line(function() rest(bar * 4) end) end\n"
               "end\n"
               "function on.note(n)\n"
               "  n.pitch = n.pitch + 12\n"
               "  rest(bar * 4)\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (512);   // on.start fills all but one slot

    // The last free line: handled as ever, transposed, resting from here on.
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (512);
    CHECK (s.contains (MidiType::noteOn, 72));

    // No line left: the handler cannot run, and a handler that never ran said
    // nothing -- the note goes out as it came in, audible rather than gone.
    s.send (MidiEvent::noteOn (1, 62, 100, 0)).run (512);
    CHECK (s.contains (MidiType::noteOn, 62));

    auto saidSo = false;

    for (const auto& entry : s.logs())
        saidSo = saidSo || entry.find ("unprocessed") != std::string::npos;

    CHECK (saidSo);

    // And its note-off follows it, unprocessed or not.
    s.send (MidiEvent::noteOff (1, 62, 0, 0)).run (512);
    CHECK (s.contains (MidiType::noteOff, 62));
}

//==============================================================================
/** A part is a voice of the piece: declared the way a callback is, started by the
    engine with the transport, one of each by construction. */
void testAPartPlaysWithTheTransport()
{
    std::printf ("a part is declared, and plays while the transport runs\n");

    Script s { "function part.bass()\n"
               "  while true do\n"
               "    emit.note { pitch = 'C2', dur = eighth, vel = mf }\n"
               "    rest(quarter)\n"
               "  end\n"
               "end" };

    CHECK (s.built);
    CHECK (s.error().empty());   // a script of nothing but parts is a script

    // Declared is not started: the transport is what starts a piece.
    s.run (24000);
    CHECK (s.size() == 0);

    s.test.context.transport.isPlaying = true;
    s.run (24000);

    CHECK (s.contains (MidiType::noteOn, 48));
    CHECK (s.contains (MidiType::noteOff, 48));   // the engine owns the off, as ever
}

void testAPartRestartsWithTheTransport()
{
    std::printf ("stop and start begins a part from its top\n");

    Script s { "function part.riff()\n"
               "  local degree = 0\n"
               "  while true do\n"
               "    emit.note { pitch = 60 + degree, dur = sixteenth }\n"
               "    degree = degree + 1\n"
               "    rest(quarter)\n"
               "  end\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);
    CHECK (s.contains (MidiType::noteOn, 60));
    s.run (24000);
    CHECK (s.contains (MidiType::noteOn, 61));

    s.test.context.transport.isPlaying = false;
    s.run (512);

    s.test.context.transport.isPlaying = true;
    s.run (24000);
    CHECK (s.contains (MidiType::noteOn, 60));    // from the top, not from 62
    CHECK (! s.contains (MidiType::noteOn, 62));
}

void testARelocateStartsThePartsFresh()
{
    std::printf ("a relocate kills every line, and the parts come back\n");

    Script s { "function part.riff()\n"
               "  local degree = 0\n"
               "  while true do\n"
               "    emit.note { pitch = 60 + degree, dur = sixteenth }\n"
               "    degree = degree + 1\n"
               "    rest(quarter)\n"
               "  end\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);
    s.run (24000);

    s.test.context.transport.ppqPosition += 16.0;   // the user drags the playhead
    s.run (24000);

    CHECK (s.contains (MidiType::noteOn, 60));      // from the top, at the new place
    CHECK (! s.contains (MidiType::noteOn, 62));
}

void testStopAndRunningSeeAPart()
{
    std::printf ("stop() ends a part by name, and running() answers for it\n");

    Script s { "function part.bass()\n"
               "  while true do\n"
               "    emit.note { pitch = 'C2', dur = sixteenth, vel = mf }\n"
               "    rest(quarter)\n"
               "  end\n"
               "end\n"
               "function on.cc(c)\n"
               "  log(running('bass'))\n"
               "  stop('bass')\n"
               "  log(running('bass'))\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (24000);
    CHECK (s.contains (MidiType::noteOn, 48));

    s.send (MidiEvent::controlChange (1, 1, 64, 0)).run (24000);
    CHECK (s.logs() == (std::vector<std::string> { "true", "false" }));

    // Stopped means stopped: it does not come back while the transport runs on.
    s.run (24000);
    CHECK (! s.contains (MidiType::noteOn, 48));
}

void testPartsStartInDeclarationOrder()
{
    std::printf ("parts start in declaration order, so a bounce repeats\n");

    const auto* code =
        "function part.low()  emit.note { pitch = 40 + random(0, 12), dur = sixteenth } end\n"
        "function part.high() emit.note { pitch = 80 + random(0, 12), dur = sixteenth } end\n";

    const auto play = [code]
    {
        Script s { code };
        s.test.context.transport.isPlaying = true;
        s.run (24000);

        std::vector<int> pitches;

        for (const auto& e : s.out())
            if (e.isNoteOn())
                pitches.push_back (e.noteNumber());

        return pitches;
    };

    const auto first = play();

    CHECK (first.size() == 2);
    CHECK (first.size() == 2 && first[0] < 80 && first[1] >= 80);   // low, then high
    CHECK (first == play());   // both drew from the node's rng, in the same order
}

void testPartMistakesAreLoud()
{
    std::printf ("part mistakes are compile errors, not voices that never sound\n");

    CHECK (Script { "part.bass = 3" }.error().find ("has to be a function")
           != std::string::npos);

    CHECK (Script { "function part.a() end\nfunction part.a() end" }
               .error().find ("declared twice") != std::string::npos);

    CHECK (Script { "function part.this_name_is_far_too_long_for_a_line() end" }
               .error().find ("too long") != std::string::npos);

    // Declared at the top level, not while running.
    Script s { "function on.note(n)\n"
               "  part.late = function() end\n"
               "end" };
    CHECK (s.error().empty());

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (512);
    CHECK (s.error().find ("top level") != std::string::npos);
}

//==============================================================================
/** A complete arpeggiator script exercising six API features together. */
void testArpeggiatorScript()
{
    std::printf ("an arpeggiator script compiles and plays\n");

    Script s {
        "params.rate    = Choice(\"Rate\").options(\"1/8\", \"1/16\", \"1/16T\", \"1/32\").default(\"1/16\")\n"
        "params.mode    = Choice(\"Mode\").options(\"up\", \"down\", \"updown\", \"random\")\n"
        "params.octaves = Knob(\"Octaves\").range(1, 4).step(1).default(1)\n"
        "params.gate    = Knob(\"Gate\").range(0.1, 1).default(0.5)\n"
        "\n"
        "local rate_of = { [\"1/8\"] = eighth, [\"1/16\"] = sixteenth,\n"
        "                  [\"1/16T\"] = eighth / 3, [\"1/32\"] = thirty_second }\n"
        "\n"
        "local held = {}\n"
        "local tick = 0\n"
        "\n"
        "local function rate() return rate_of[params.rate] end\n"
        "\n"
        "function on.note(n)\n"
        "  local i = 1\n"
        "  while i <= #held and held[i] < n.pitch do i = i + 1 end\n"
        "  if held[i] ~= n.pitch then table.insert(held, i, n.pitch) end\n"
        "  return false\n"
        "end\n"
        "\n"
        "function on.release(n)\n"
        "  for i, pitch in ipairs(held) do\n"
        "    if pitch == n.pitch then table.remove(held, i); break end\n"
        "  end\n"
        "  if #held == 0 then tick = 0 end\n"
        "end\n"
        "\n"
        "every(rate, function(x)\n"
        "  local count = #held\n"
        "  if count == 0 then return end\n"
        "\n"
        "  local span = count * params.octaves\n"
        "  local i\n"
        "\n"
        "  if params.mode == \"up\" then\n"
        "    i = tick % span\n"
        "  elseif params.mode == \"down\" then\n"
        "    i = span - 1 - (tick % span)\n"
        "  elseif params.mode == \"random\" then\n"
        "    i = random(0, span - 1)\n"
        "  else\n"
        "    local period = span > 1 and span * 2 - 2 or 1\n"
        "    local k = tick % period\n"
        "    i = k < span and k or period - k\n"
        "  end\n"
        "\n"
        "  emit.note {\n"
        "    pitch = held[i % count + 1] + (i // count) * octave,\n"
        "    dur   = x.grid * params.gate,\n"
        "    vel   = x.beat_in_bar == 1 and f or mf,\n"
        "  }\n"
        "\n"
        "  tick = tick + 1\n"
        "end)" };

    CHECK (s.error().empty());
    CHECK (s.declared() != nullptr);

    s.test.context.transport.isPlaying = true;

    // A C major triad goes down, and the raw chord must not come out.
    s.send (MidiEvent::noteOn (1, 60, 100, 0))
     .send (MidiEvent::noteOn (1, 67, 100, 0))
     .send (MidiEvent::noteOn (1, 64, 100, 0))
     .run (24000);

    CHECK (s.error().empty());

    // One beat at the default 1/16 grid is four steps: the arp walks the chord up.
    std::vector<int> played;

    for (const auto& e : s.out())
        if (e.isNoteOn())
            played.push_back (e.noteNumber());

    const std::vector<int> expected { 60, 64, 67, 60 };
    CHECK (played == expected);

    // Every note it played ends by itself.
    auto ons = 0, offs = 0;

    for (auto block = 0; block < 4; ++block)
    {
        for (const auto& e : s.out())
        {
            ons += e.isNoteOn() ? 1 : 0;
            offs += e.isNoteOff() ? 1 : 0;
        }

        s.run (24000);
    }

    CHECK (ons > 0);
    CHECK (ons == offs);

    // Letting go of the chord stops it, and nothing is left hanging.
    s.send (MidiEvent::noteOff (1, 60, 0, 0))
     .send (MidiEvent::noteOff (1, 64, 0, 0))
     .send (MidiEvent::noteOff (1, 67, 0, 0))
     .run (24000);
    s.run (24000);

    CHECK (s.size() == 0);
    CHECK (s.error().empty());
}

//==============================================================================
// Rests and lines. A rest is a note value: silence of a stated duration, written
// down as precisely as sound, and belonging to one voice while the others carry on.

/** A block of 24000 samples is exactly one beat at 120bpm and 48k, so every test
    below counts blocks and means beats. */
constexpr int oneBeat = 24000;

void testRestSplitsAHandlerAcrossBlocks()
{
    std::printf ("a handler can rest, and picks up where it left off\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = sixteenth }\n"
               "  rest(quarter)\n"
               "  emit.note { pitch = n.pitch + octave, dur = sixteenth, vel = mp }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    // The first rest commits the incoming event: it is out, in this block, with the
    // note emitted before it.
    CHECK (s.error().empty());
    CHECK (s.contains (MidiType::noteOn, 67));
    CHECK (s.contains (MidiType::noteOn, 60));
    CHECK (! s.contains (MidiType::noteOn, 72));

    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 72));   // a quarter later, as written
}

void testTheEventIsASnapshotAfterARest()
{
    std::printf ("after a rest the event is a private read-only copy\n");

    Script s { "function on.note(n)\n"
               "  rest(quarter)\n"
               "  n.pitch = n.pitch + 1\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.error().empty());

    s.run (oneBeat);
    CHECK (s.error().find ("committed") != std::string::npos);
}

void testReturningFalseAfterARestIsReported()
{
    std::printf ("return false after a rest cannot recall what has left\n");

    Script s { "function on.note(n)\n"
               "  rest(quarter)\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.size() == 1);   // committed at the rest

    s.run (oneBeat);

    const auto logs = s.logs();
    CHECK (! logs.empty());
    CHECK (! logs.empty() && logs[0].find ("committed") != std::string::npos);
}

/** A resting echo exercising the field that makes lines worth having: a decision that
    depends on what the player does next. */
void testDownStaysLiveInsideALine()
{
    std::printf ("n.down stays live, which is what lines are for\n");

    Script s { "function on.note(n)\n"
               "  local vel = n.vel\n"
               "  while n.down do\n"
               "    rest(quarter)\n"
               "    vel = vel * 0.7\n"
               "    if vel < ppp then break end\n"
               "    emit.note { pitch = n.pitch, dur = eighth, vel = vel }\n"
               "  end\n"
               "  log('the echo stopped')\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 60));   // still held, so it echoes
    CHECK (s.logs().empty());

    // Let go, and the loop condition answers differently on the next pass.
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run (oneBeat);
    s.run (oneBeat);

    CHECK (s.logs() == oneLog ("the echo stopped"));
}

void testRestToWaitsForABoundary()
{
    std::printf ("rest.to waits until the timeline is next at a multiple\n");

    Script s { "function on.cc(c)\n"
               "  line(function()\n"
               "    rest.to(bar)\n"
               "    emit.note { pitch = 'C3', dur = quarter }\n"
               "  end)\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.test.context.transport.ppqPosition = 2.5;   // half way through beat three

    s.send (MidiEvent::controlChange (1, 64, 127, 0)).run (oneBeat);
    CHECK (s.size() == 0);

    // The bar line is 1.5 beats away: half way into the next block, not at the top
    // of the one after it.
    s.run (oneBeat);
    CHECK (s.size() == 1);
    CHECK (s.at (0).isNoteOn() && s.at (0).noteNumber() == 60);
    CHECK (s.at (0).sampleOffset == oneBeat / 2);
}

void testALineIsAGesture()
{
    std::printf ("line(fn) starts a gesture that outlives the handler\n");

    Script s { "function on.note(n)\n"
               "  line(function()\n"
               "    rest(quarter)\n"
               "    emit.note { pitch = n.pitch + octave, dur = sixteenth }\n"
               "  end)\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.size() == 0);   // the note was dropped: nothing had committed it

    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 72));
}

void testANamedLineIsAPart()
{
    std::printf ("a named line is a part: there is one of it\n");

    Script s { "function on.start()\n"
               "  line(\"bass\", function()\n"
               "    while true do\n"
               "      emit.note { pitch = 'C1', dur = eighth }\n"
               "      rest(quarter)\n"
               "    end\n"
               "  end)\n"
               "end\n"
               "function on.cc(c)\n"
               "  log('running', running('bass'))\n"
               "  if c.value > 63 then stop('bass') end\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 36));   // C1, since middle C is C3 = 60

    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 36));   // and again, a quarter later

    s.send (MidiEvent::controlChange (1, 64, 127, 0)).run (oneBeat);
    CHECK (s.logs() == oneLog ("running true"));

    s.run (oneBeat);
    s.run (oneBeat);
    CHECK (! s.contains (MidiType::noteOn, 36));

    s.send (MidiEvent::controlChange (1, 64, 0, 0)).run (oneBeat);
    CHECK (s.logs() == oneLog ("running false"));
}

void testStartingANamedLineTwiceReplacesIt()
{
    std::printf ("starting a part while it runs replaces it rather than doubling it\n");

    Script s { "function on.note(n)\n"
               "  line(\"a\", function()\n"
               "    rest(quarter)\n"
               "    emit.note { pitch = n.pitch, dur = sixteenth }\n"
               "  end)\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (512);
    s.send (MidiEvent::noteOn (1, 64, 100, 0)).run (oneBeat);
    s.run (oneBeat);

    // One bass part, so only the second one plays.
    CHECK (! s.contains (MidiType::noteOn, 60));
    CHECK (s.contains (MidiType::noteOn, 64));
}

/** Polyrhythm is lines resting at unrelated periods. There is no polyrhythm feature,
    which is the result worth having. */
void testLinesRestAtUnrelatedPeriods()
{
    std::printf ("two parts at unrelated periods drift against each other\n");

    Script s { "function on.start()\n"
               "  line(\"three\", function()\n"
               "    while true do emit.note { pitch = 'C2', dur = thirty_second }; rest(bar / 3) end\n"
               "  end)\n"
               "  line(\"five\", function()\n"
               "    while true do emit.note { pitch = 'G2', dur = thirty_second }; rest(bar / 5) end\n"
               "  end)\n"
               "end" };

    s.test.context.transport.isPlaying = true;

    auto threes = 0, fives = 0;

    for (auto beat = 0; beat < 16; ++beat)
    {
        s.run (oneBeat);

        for (const auto& e : s.out())
        {
            threes += e.isNoteOn() && e.noteNumber() == 48 ? 1 : 0;   // C2
            fives += e.isNoteOn() && e.noteNumber() == 55 ? 1 : 0;   // G2
        }
    }

    // Sixteen beats is four bars: three per bar against five per bar.
    CHECK (threes == 12);
    CHECK (fives == 20);
    CHECK (s.error().empty());
}

void testResetKillsEveryLine()
{
    std::printf ("a transport stop kills every line, and strands nothing\n");

    Script s { "function on.start()\n"
               "  line(\"forever\", function()\n"
               "    while true do emit.note { pitch = 'C3', dur = half }; rest(quarter) end\n"
               "  end)\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 60));

    s.test.context.transport.isPlaying = false;
    s.run (oneBeat);

    // Everything it was holding is released, and it does not play again.
    CHECK (s.contains (MidiType::noteOff, 60));

    s.run (oneBeat);
    CHECK (s.size() == 0);
}

void testTheLinePoolIsBounded()
{
    std::printf ("asking for a 33rd line is refused and reported\n");

    Script s { "function on.note(n)\n"
               "  for i = 1, 40 do line(function() rest(bar) end) end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (512);

    const auto logs = s.logs();
    CHECK (! logs.empty());
    CHECK (! logs.empty() && logs[0].find ("32 lines") != std::string::npos);
}

void testALineThatNeverRestsIsStopped()
{
    std::printf ("a line that never rests is stopped and named\n");

    Script s { "function on.note(n) while true do end end" };

    for (auto block = 0; block < 8; ++block)
        s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (512);

    const auto logs = s.logs();
    CHECK (! logs.empty());
    CHECK (! logs.empty() && logs[0].find ("without ever resting") != std::string::npos);

    // The node is still alive: suspension is for slow lines, death is for stuck ones.
    CHECK (s.error().empty());
}

void testRestOutsideAHandlerIsAnError()
{
    std::printf ("rest at the top level has no line to be on\n");

    Script s { "rest(quarter)\nfunction on.note(n) end" };
    CHECK (s.error().find ("rest()") != std::string::npos);
}

/** A three-part generative patch at unrelated periods, no input at all, and a seed
    you can keep. */
void testGenerativeThreePartScript()
{
    std::printf ("a three-part generative script runs, and runs the same twice\n");

    const char* const code =
        "params.key     = Note(\"Key\").default(\"D1\")\n"
        "params.mode    = Choice(\"Scale\").options(\"dorian\", \"minor_pentatonic\", \"phrygian\")\n"
        "params.density = Knob(\"Density\").range(0, 1).default(0.5)\n"
        "params.seed    = Knob(\"Seed\").range(0, 999).step(1).default(1)\n"
        "\n"
        "local tones\n"
        "\n"
        "function on.param()\n"
        "  tones = scale(params.key, params.mode)\n"
        "  random.seed(params.seed)\n"
        "end\n"
        "\n"
        "function on.start()\n"
        "  line(\"bass\", function()\n"
        "    while true do\n"
        "      emit.note { pitch = tones[random(0, 4)], dur = quarter * 1.5, vel = mf }\n"
        "      rest(bar / 3)\n"
        "    end\n"
        "  end)\n"
        "\n"
        "  line(\"pulse\", function()\n"
        "    while true do\n"
        "      if random() < params.density then\n"
        "        emit.note { pitch = tones[random(7, 14)] + octave, dur = sixteenth, vel = mp }\n"
        "      end\n"
        "      rest(bar / 5)\n"
        "    end\n"
        "  end)\n"
        "\n"
        "  line(\"phrase\", function()\n"
        "    while true do\n"
        "      rest.to(bar * 4)\n"
        "      for i = 0, 3 do\n"
        "        emit.note { pitch = tones[random(0, 10)] + octave * 2,\n"
        "                    dur = sixteenth, vel = f, at = sixteenth * i }\n"
        "      end\n"
        "    end\n"
        "  end)\n"
        "end";

    const auto play = [code]
    {
        Script s { code };
        std::vector<int> heard;

        s.test.context.transport.isPlaying = true;

        for (auto beat = 0; beat < 20; ++beat)
        {
            s.run (oneBeat);

            for (const auto& e : s.out())
                if (e.isNoteOn())
                    heard.push_back (e.noteNumber());
        }

        return std::make_pair (s.error(), heard);
    };

    const auto [error, first] = play();

    CHECK (error.empty());
    // Five bars of three parts: fifteen from the bass, a dozen or so from the
    // pulse at half density, and one four-note phrase.
    CHECK (first.size() > 20);

    // Nothing structurally new was needed for the polyrhythm, and nothing about it is
    // an improvisation: a seed is a thing you choose and keep.
    const auto [secondError, second] = play();
    CHECK (secondError.empty());
    CHECK (first == second);
}

/** The failure the whole design exists to prevent, arriving by the back door: a note
    scheduled four beats out, and a transport stop in between. The engine released the
    note-off it owed, and then the note-on turned up with nothing left to end it. */
void testAStoppedTransportCannotStrandAScheduledNote()
{
    std::printf ("stopping the transport cannot leave a scheduled note hanging\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = eighth, at = bar }\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.run (oneBeat);   // the node opens with a reset

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.size() == 0);   // waiting four beats out

    s.test.context.transport.isPlaying = false;

    auto ons = 0;

    for (auto beat = 0; beat < 8; ++beat)
    {
        s.run (oneBeat);

        for (const auto& e : s.out())
            ons += e.isNoteOn() ? 1 : 0;
    }

    CHECK (ons == 0);
}

/** A rest is a note value, so it is measured in the music and not in samples: if the
    tempo moves while a line is waiting, the rest moves with it. */
void testARestFollowsTheTempo()
{
    std::printf ("a rest follows a tempo change while it is waiting\n");

    const char* const code = "function on.note(n)\n"
                             "  rest(quarter)\n"
                             "  emit.note { pitch = 'C4', dur = sixteenth }\n"
                             "end";

    // A quarter of a beat per block, so a quarter note lands at the top of the fifth.
    const auto blocksUntilTheEcho = [code] (bool doubleTheTempo)
    {
        Script s { code };
        s.test.context.transport.isPlaying = true;
        s.send (MidiEvent::noteOn (1, 60, 100, 0));

        for (auto block = 1; block <= 16; ++block)
        {
            if (doubleTheTempo && block == 3)
                s.test.context.transport.bpm = 240.0;

            s.run (6000);

            if (s.contains (MidiType::noteOn, 72))
                return block;
        }

        return -1;
    };

    CHECK (blocksUntilTheEcho (false) == 5);

    // Twice the tempo half way through: what is still owed takes half as long.
    CHECK (blocksUntilTheEcho (true) == 4);
}

/** A note whose end arrives before its beginning has not happened. Both halves go,
    rather than the note-off leaving first and the note-on turning up afterwards with
    nothing left to end it. */
void testANoteReleasedBeforeItSoundsNeverHappens()
{
    std::printf ("a note released before it was due never happens at all\n");

    Script s { "function on.note(n) n.at = n.at + bar end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.size() == 0);

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run (oneBeat);
    CHECK (s.size() == 0);

    for (auto beat = 0; beat < 8; ++beat)
    {
        s.run (oneBeat);
        CHECK (s.size() == 0);
    }
}

/** The same for a generated note: dur = "gate" and a delayed start, with the key
    coming up in between. */
void testAGatedNoteReleasedBeforeItSoundsNeverHappens()
{
    std::printf ("a gated note released before it was due never happens either\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = 'gate', at = bar }\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run (oneBeat);

    for (auto beat = 0; beat < 8; ++beat)
    {
        s.run (oneBeat);
        CHECK (s.size() == 0);
    }
}

//==============================================================================
// The ways a generated note could still be left sounding. Each of these was one.

/** A line started with line() runs on a pooled thread, and a pool slot has a past. A
    rest measured from where the *previous* occupant left off fires anywhere but where
    it was written -- and "anywhere" means "immediately", since that position is in the
    past by however long the node has been running. */
void testALineStartsWhereItIsStarted()
{
    std::printf ("a line rests from where it started, not from where its slot last was\n");

    // A quarter of a beat per block, so a quarter note is four of them and "too early"
    // and "on time" are not the same block.
    constexpr auto quarterBeat = 6000;

    Script s { "function on.note(n)\n"
               "  line(function()\n"
               "    rest(quarter)\n"
               "    emit.note { pitch = 'C4', dur = sixteenth }\n"
               "  end)\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;

    // Ten beats of playing first, so the node's clock is a long way from zero and a
    // line starting from a stale position would be that far overdue.
    for (auto block = 0; block < 40; ++block)
        s.run (quarterBeat);

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (quarterBeat);

    for (auto block = 0; block < 3; ++block)
    {
        s.run (quarterBeat);
        CHECK (! s.contains (MidiType::noteOn, 72));
    }

    s.run (quarterBeat);
    CHECK (s.contains (MidiType::noteOn, 72));
}

/** emit.note raises on a bad dur. If the note-on has already left by then, it is
    sounding and the engine no longer owes it anything. */
void testABadDurationLeavesNothingSounding()
{
    std::printf ("a note-on does not leave before the emitter knows it can end it\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'D4', dur = 'bogus' }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().find ("dur") != std::string::npos);
    CHECK (! s.contains (MidiType::noteOn, 74));

    for (auto beat = 0; beat < 4; ++beat)
    {
        s.run (oneBeat);
        CHECK (! s.contains (MidiType::noteOn, 74));
    }
}

/** `all` is 0, and it is the default of every Channel() control, so it is what a
    script will hand an emitter without thinking about it. */
void testEmittingOnChannelAllUsesTheEventsChannel()
{
    std::printf ("emitting with chan = all sends on the channel being handled\n");

    Script s { "params.chan = Channel().default(all)\n"
               "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = eighth, chan = params.chan }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (4, 60, 100, 0)).run (oneBeat);

    CHECK (s.size() == 2);
    CHECK (s.contains (MidiType::noteOn, 67, 4));
    CHECK (s.contains (MidiType::noteOff, 67, 4));   // an eighth is half this block
}

/** A node that has failed passes events through, which answers for what comes next
    and not at all for what the script was already holding down. */
void testAFailedScriptLetsGoOfWhatItWasHolding()
{
    std::printf ("a script that fails releases what it was holding\n");

    Script s { "held = false\n"
               "function on.note(n)\n"
               "  if held then error('the second note goes wrong') end\n"
               "  held = true\n"
               "  emit.note { pitch = 'C3', dur = whole * 4 }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 60));

    s.send (MidiEvent::noteOn (1, 62, 100, 0)).run (oneBeat);
    CHECK (! s.error().empty());

    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOff, 60));
}

/** stop() from inside the part being stopped. Its thread is running, so the slot
    cannot go back to the pool until it lets go -- handing it out while its coroutine
    is still suspended mid-body means the next line to get it resumes that body instead
    of running its own. */
void testALineCanStopItself()
{
    std::printf ("a line can stop itself without spoiling the slot it hands back\n");

    Script s { "started = 0\n"
               "function on.cc(c)\n"
               "  line(\"x\", function() stop(\"x\"); rest(bar) end)\n"
               "  return false\n"
               "end\n"
               "function on.note(n)\n"
               "  line(function() started = started + 1; rest(bar) end)\n"
               "  return false\n"
               "end\n"
               "function on.program(p) log('started', started); return false end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::controlChange (1, 64, 127, 0)).run (oneBeat);
    CHECK (s.error().empty());

    // The slot the stopped line handed back is the next one out of the pool.
    for (auto note = 0; note < 3; ++note)
        s.send (MidiEvent::noteOn (1, 60 + note, 100, 0)).run (oneBeat);

    s.send (MidiEvent::make (MidiType::programChange, 1, 0, 0, 0)).run (oneBeat);

    CHECK (s.logs() == oneLog ("started 3"));
    CHECK (s.error().empty());
}

void testANamedLineCanReplaceItself()
{
    std::printf ("a part can restart itself, and there is still only one of it\n");

    Script s { "generation = 0\n"
               "function start()\n"
               "  generation = generation + 1\n"
               "  local mine = generation\n"
               "  line(\"bass\", function()\n"
               "    while true do\n"
               "      emit.note { pitch = 36 + mine, dur = sixteenth }\n"
               "      rest(quarter)\n"
               "      if mine == 1 then start() end\n"
               "    end\n"
               "  end)\n"
               "end\n"
               "function on.start() start() end" };

    s.test.context.transport.isPlaying = true;
    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 37));

    // The second generation takes over; the first does not carry on beside it.
    s.run (oneBeat);
    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 38));
    CHECK (! s.contains (MidiType::noteOn, 37));
    CHECK (s.error().empty());
}

/** One warning must not silence the next: they report different things going wrong.
    And each has to be said once rather than every block. */
void testMistakesAreSaidOnceAndConditionsAreCounted()
{
    std::printf ("a mistake is said once; an ongoing condition repeats, counted\n");

    Script s { "function on.note(n)\n"
               "  for i = 1, 40 do line(function() rest(bar) end) end\n"
               "  rest(sixteenth)\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    const auto logs = s.logs();
    CHECK (logs.size() == 2);
    CHECK (logs.size() > 0 && logs[0].find ("32 lines") != std::string::npos);
    CHECK (logs.size() > 1 && logs[1].find ("return false after a rest") != std::string::npos);

    // Neither repeats per block: the mistake is said once for good, the condition
    // holds its tongue for a few beats.
    for (auto beat = 0; beat < 4; ++beat)
    {
        s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
        CHECK (s.logs().empty());
    }

    // Past the report interval the condition speaks again, with a count -- it is
    // still going on, and staying quiet for the life of the node would hide that.
    // The grid mistake stays said once.
    for (auto beat = 0; beat < 5; ++beat)
        s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    const auto later = s.logs();
    CHECK (later.size() == 1);
    CHECK (later.size() == 1 && later[0].find ("32 lines") != std::string::npos);
    CHECK (later.size() == 1 && later[0].find ("times since") != std::string::npos);
}

//==============================================================================
// Signals. A script in the patch has one inlet and one outlet, both fixed, so the
// tests here are about what the API says and refuses; what a cable does with it is
// EngineTests' question.

void testAScriptInThePatchNamesItsOwnPorts()
{
    std::printf ("a script in the patch names its own ports, like one in the library\n");

    Script s { "node.outlets = { \"echoed\" }\n"
               "node.inlets  = { \"cue\" }\n"
               "function on.note(n) end" };

    CHECK (s.error().empty());

    const auto* ports = s.test.graph->findNode ("s")->declaredNode();

    CHECK (ports != nullptr);
    CHECK (ports->outlets.size() == 1);
    CHECK (ports->outlets[0].name == "echoed");
    CHECK (ports->inlets.size() == 1);
    CHECK (ports->inlets[0].name == "cue");

    // The MIDI ports it said nothing about are still one of each.
    CHECK (ports->inputs.size() == 1);
    CHECK (ports->outputs.size() == 1);
}

void testAScriptWithNothingToAnnounceHasNoSignalPorts()
{
    std::printf ("saying nothing gives no signal ports, in the patch as in the library\n");

    Script s { "function on.note(n) end" };

    CHECK (s.error().empty());

    const auto* ports = s.test.graph->findNode ("s")->declaredNode();

    CHECK (ports != nullptr);
    CHECK (ports->inlets.empty());
    CHECK (ports->outlets.empty());
}

void testAScriptInThePatchNamesItself()
{
    std::printf ("a script in the patch says what the node is called\n");

    Script s { "node.name     = \"Signal Logger\"\n"
               "node.category = \"Utility\"\n"
               "node.about    = \"Writes down what arrives.\"\n"
               "function on.note(n) end" };

    CHECK (s.error().empty());

    const auto* declared = s.test.graph->findNode ("s")->declaredNode();

    CHECK (declared != nullptr);
    CHECK (declared->name == "Signal Logger");
    CHECK (declared->category == "Utility");
    CHECK (declared->description == "Writes down what arrives.");

    // Saying nothing leaves all three to the node type, which is what the canvas falls
    // back to -- an empty name is not a node called nothing.
    Script quiet { "function on.note(n) end" };

    CHECK (quiet.test.graph->findNode ("s")->declaredNode()->name.empty());
}

void testAScriptInThePatchCannotBeAnEndOfIt()
{
    std::printf ("a script in the patch cannot be a source or a sink\n");

    Script s { "node.role = \"sink\"\n"
               "function on.note(n) end" };

    CHECK (s.error().find ("two ends of a patch") != std::string::npos);
}

void testEmitSignalOnAnOutletThatIsNotThere()
{
    std::printf ("an outlet the node does not have is an error\n");

    Script s { "function on.note(n) emit.signal { outlet = 'echoed', value = 1 } end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("no outlet called 'echoed'") != std::string::npos);
    CHECK (s.size() == 1);   // and the node degrades to pass-through
}

void testUnknownEmitSignalKeyIsAnError()
{
    std::printf ("a typo in an emit.signal table is an error\n");

    Script s { "node.outlets = { 'out' }\n"
               "function on.note(n) emit.signal { outlet = 'out', amount = 1 } end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("amount") != std::string::npos);
}

void testEmitSignalOutsideAHandler()
{
    std::printf ("emit.signal at the top level is an error, like every other emitter\n");

    Script s { "node.outlets = { 'out' }\n"
               "emit.signal { outlet = 'out' }\n"
               "function on.note(n) end" };

    CHECK (s.error().find ("while the script is handling something") != std::string::npos);
}

void testSignalsBeyondTheBufferAreReported()
{
    std::printf ("more signals in a block than an outlet can carry is said once\n");

    Script s { "node.outlets = { 'out' }\n"
               "function on.note(n)\n"
               "  for i = 1, 70 do emit.signal { outlet = 'out', value = i } end\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().empty());   // a full outlet is a warning, not a failure
    CHECK (s.logs() == oneLog ("more signals were sent in one block than an outlet can carry"));
}

void testAScriptWithOnlyASignalHandlerStillNeedsNothingElse()
{
    std::printf ("on.signal on its own is a handler, so the script compiles\n");

    Script s { "function on.signal(sig) end" };

    CHECK (s.error().empty());
}

//==============================================================================
// on.note_end. The end of a generated note is an event in the patch: the engine owns it,
// so the script has nowhere to stand at the moment it happens.

void testATaggedNoteSaysWhenItEnds()
{
    std::printf ("a tagged note calls on.note_end when its dur runs out\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = sixteenth, tag = 'lead' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log(e.tag, e.pitch, e.chan, e.port, e.why) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("lead 67 1 0 dur"));

    // Once, and only once: the note is gone, not merely quiet.
    s.run (oneBeat);
    CHECK (s.logs().empty());
}

void testAnUntaggedNoteSaysNothing()
{
    std::printf ("a note with no tag calls nothing when it ends\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = sixteenth }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log('ended') end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.contains (MidiType::noteOff, 67));
    CHECK (s.logs().empty());
}

void testAGatedNoteSaysWhyItEnded()
{
    std::printf ("dur = \"gate\" ends with why = \"gate\", when the key does\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = 'gate', tag = 'harm' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log(e.tag, e.why) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.logs().empty());

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (s.logs() == oneLog ("harm gate"));
}

void testEndingANoteYourselfIsStillAnEnd()
{
    std::printf ("emit.note_off on a tagged note ends it, with why = \"off\"\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = bar, tag = 'held' }\n"
               "  return false\n"
               "end\n"
               "function on.cc(c)\n"
               "  emit.note_off { pitch = 'C3' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log(e.tag, e.why) end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.logs().empty());

    s.send (MidiEvent::controlChange (1, 11, 64, 0)).run();
    CHECK (s.logs() == oneLog ("held off"));
}

void testWhatANoteEndEmitsLandsAtTheNotesEnd()
{
    std::printf ("at = 0 in on.note_end is the note's end, not the top of the block\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, tag = 'x' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e)\n"
               "  emit.cc { number = modwheel, value = 0 }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().empty());
    CHECK (s.size() == 3);

    // A sixteenth at 120bpm is 6000 samples, and that is where both the note-off and what
    // the handler sent are stamped -- whatever order the buffer holds them in.
    for (const auto& e : s.out())
        CHECK (e.isNoteOn() ? e.sampleOffset == 0 : e.sampleOffset == 6000);

    CHECK (s.contains (MidiType::controlChange, 1));   // modwheel
}

/** A note the handler emits, short enough to end inside what is left of the same block,
    has to find its own end there -- otherwise its note-off is a block late. */
void testANoteEndCanEndAnotherNoteInTheSameBlock()
{
    std::printf ("a chain of note ends resolves inside one block\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, tag = 'first' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e)\n"
               "  log(e.tag)\n"
               "  if e.tag == 'first' then\n"
               "    emit.note { pitch = 'G3', dur = sixteenth, tag = 'second' }\n"
               "  end\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().empty());
    const std::vector<std::string> both { "first", "second" };
    CHECK (s.logs() == both);

    // Both notes and both endings, all inside the one block.
    CHECK (s.size() == 4);
    CHECK (s.contains (MidiType::noteOff, 60));
    CHECK (s.contains (MidiType::noteOff, 67));
}

void testARunawayChainOfNoteEndsIsReported()
{
    std::printf ("a note end that endlessly begets another is cut off and said once\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = thirty_second, tag = 'x' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e)\n"
               "  emit.note { pitch = 'C3', dur = thirty_second, tag = 'x' }\n"
               "end" };

    // A block long enough that the chain would outrun the queue rather than the block:
    // a thirty-second is 3000 samples, so there is room here for many more than 64 links.
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat * 16);

    CHECK (s.error().empty());   // a ceiling is a warning, not a failure
    CHECK (s.logs() == oneLog ("more tagged notes ended at once than on.note_end will be told about"));
}

void testANoteEndHandlerCanRest()
{
    std::printf ("on.note_end runs as a line, so it can rest like any other handler\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, tag = 'x' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e)\n"
               "  rest(quarter)\n"
               "  emit.note { pitch = 'C5', dur = sixteenth }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().empty());
    CHECK (! s.contains (MidiType::noteOn, 84));

    s.run (oneBeat);
    CHECK (s.contains (MidiType::noteOn, 84));
}

/** A reset is the node being let go of, not a note finishing. If on.note_end fired here
    it would be the one thing in the script that survives a transport stop. */
void testATransportStopDoesNotFireNoteEnd()
{
    std::printf ("a transport stop releases the note without calling on.note_end\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = bar * 4, tag = 'long' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log('ended', e.tag) end" };

    s.test.context.transport.isPlaying = true;
    s.run();                                   // consume the initial reset
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (s.contains (MidiType::noteOn, 60));

    s.test.context.transport.isPlaying = false;
    s.run();

    CHECK (s.contains (MidiType::noteOff, 60));   // let go of, as always
    CHECK (s.logs().empty());                     // but not announced
}

/** The engine cancels the note-on of a generated note that is released before it was due,
    so nothing comes out at all. There is no ending to announce either: what did not sound
    did not end. */
void testANoteThatNeverSoundedNeverEnds()
{
    std::printf ("a note cancelled before it sounded does not call on.note_end\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = n.pitch + fifth, dur = 'gate', at = bar, tag = 'late' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log('ended', e.tag) end" };

    s.test.context.transport.isPlaying = true;
    s.run();                                   // consume the initial reset
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run (oneBeat);

    for (auto beat = 0; beat < 8; ++beat)
    {
        s.run (oneBeat);
        CHECK (s.size() == 0);
    }

    CHECK (s.logs().empty());
}

/** The other half of "what did not sound did not end": emit.note_off is the script ending
    a note itself, and it may name one whose note-on is still parked. */
void testEndingANoteThatHasNotBegunAnnouncesNothing()
{
    std::printf ("emit.note_off on a note still on its way announces no ending\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = eighth, at = bar, tag = 'later' }\n"
               "  return false\n"
               "end\n"
               "function on.cc(c)\n"
               "  emit.note_off { pitch = 'C3' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log('ended', e.tag) end" };

    s.test.context.transport.isPlaying = true;
    s.run();                                   // consume the initial reset
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    CHECK (s.size() == 0);                     // the note-on is parked a bar out

    s.send (MidiEvent::controlChange (1, 11, 64, 0)).run (oneBeat);
    CHECK (s.logs().empty());

    // And the same script, once the note has actually started: now there is an ending.
    Script t { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = bar, tag = 'sounding' }\n"
               "  return false\n"
               "end\n"
               "function on.cc(c)\n"
               "  emit.note_off { pitch = 'C3' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) log('ended', e.tag) end" };

    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);
    t.send (MidiEvent::controlChange (1, 11, 64, 0)).run (oneBeat);

    CHECK (t.logs() == oneLog ("ended sounding"));
}

void testATagTooLongIsAnError()
{
    std::printf ("a tag longer than a name has room for is an error, not a truncation\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = eighth, tag = 'a_tag_far_longer_than_the_room_there_is' }\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("longer than") != std::string::npos);
}

void testGateInsideANoteEndIsAnError()
{
    std::printf ("dur = \"gate\" in on.note_end has nothing to tie to, and says so\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 'C3', dur = sixteenth, tag = 'x' }\n"
               "  return false\n"
               "end\n"
               "function on.note_end(e) emit.note { pitch = 'C4', dur = 'gate' } end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run (oneBeat);

    CHECK (s.error().find ("gate") != std::string::npos);
}

void testATagIsOnlyForTheEmitterThatOwnsAnEnd()
{
    std::printf ("tag on emit.note_on is an unknown key: it owns no ending\n");

    Script s { "function on.note(n) emit.note_on { pitch = 'C3', tag = 'x' } end" };
    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (s.error().find ("tag") != std::string::npos);

    Script t { "function on.note(n) emit.note { pitch = 'C3', dur = eighth, tag = 4 } end" };
    t.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    CHECK (t.error().find ("tag is a name") != std::string::npos);
}

//==============================================================================
// Ramps: a controller that moves over time.
//
// At 120bpm and 48kHz a beat is 24000 samples and a block is 512, so a ramp over a
// quarter plays out across some forty-seven blocks -- which is why everything here
// gathers what came out rather than reading one block's worth.

struct Sent
{
    std::vector<int> values;
    std::vector<int32_t> offsets;
    std::vector<int> channels;

    size_t count() const { return values.size(); }
    int last() const { return values.empty() ? -1 : values.back(); }
    int howMany (int value) const { return static_cast<int> (std::count (values.begin(), values.end(), value)); }
};

/** Runs `blocks` blocks and gathers every control change on one controller. */
Sent collectCC (Script& s, int blocks, int number = 1)
{
    Sent sent;

    for (auto block = 0; block < blocks; ++block)
    {
        s.run();

        for (const auto& event : s.out())
        {
            if (! event.isCC() || event.ccNumber() != number)
                continue;

            sent.values.push_back (event.ccValue());
            sent.offsets.push_back (event.sampleOffset);
            sent.channels.push_back (event.channel());
        }
    }

    return sent;
}

void testARampArrivesExactlyWhereItWasSent()
{
    std::printf ("a ramp reaches its destination exactly, and says so once\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 127, over = quarter }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto sent = collectCC (s, 60);

    CHECK (sent.last() == 127);
    CHECK (sent.howMany (127) == 1);
    CHECK (sent.count() > 40 && sent.count() <= 128);
    CHECK (std::is_sorted (sent.values.begin(), sent.values.end()));

    // Nothing was waiting for the transport: a sweep is started by an event, and it has
    // an answer with the host parked.
    CHECK (! s.test.context.transport.isPlaying);
}

void testARampSendsNothingTwice()
{
    std::printf ("a ramp sends a value once, however many steps it takes to get there\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 4, over = quarter }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto sent = collectCC (s, 60);

    // Five values exist between 0 and 4, so five messages do.
    const std::vector<int> everyValueBetween { 0, 1, 2, 3, 4 };

    CHECK (sent.count() == 5);
    CHECK (sent.values == everyValueBetween);
}

void testARampStepsInsideTheBlock()
{
    std::printf ("a ramp step lands at its own offset, not at the top of the block\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 127, over = quarter }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto sent = collectCC (s, 8);

    CHECK (sent.count() > 0);
    CHECK (std::any_of (sent.offsets.begin(), sent.offsets.end(), [] (auto o) { return o > 0; }));
    CHECK (std::all_of (sent.offsets.begin(), sent.offsets.end(), [] (auto o) { return o >= 0 && o < 512; }));
}

void testASecondRampReplacesTheFirst()
{
    std::printf ("one target, one ramp: the second carries on from where the first stood\n");

    Script s { "function on.note(n)\n"
               "  if n.pitch == 60 then\n"
               "    ramp.cc { number = modwheel, from = 0, to = 127, over = whole }\n"
               "  else\n"
               "    ramp.cc { number = modwheel, to = 0, over = quarter }\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto rising = collectCC (s, 20);

    CHECK (rising.count() > 0);
    const auto reached = rising.last();
    CHECK (reached > 5 && reached < 40);   // some way up a four-beat climb

    s.send (MidiEvent::noteOn (1, 62, 100, 0));
    const auto falling = collectCC (s, 60);

    // Down from where it was, rather than from the top or from nothing.
    CHECK (falling.count() > 0);
    CHECK (falling.values.front() <= reached && falling.values.front() > reached - 5);
    CHECK (falling.last() == 0);
    CHECK (std::is_sorted (falling.values.begin(), falling.values.end(), std::greater<int>()));
}

void testTheTargetIsTheName()
{
    std::printf ("two ramps on different channels are two targets, and both run\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 100, over = quarter, chan = 1 }\n"
               "  ramp.cc { number = modwheel, from = 100, to = 0, over = quarter, chan = 2 }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto sent = collectCC (s, 60);

    auto onChannel = [&sent] (int channel)
    {
        Sent out;

        for (size_t i = 0; i < sent.count(); ++i)
            if (sent.channels[i] == channel)
                out.values.push_back (sent.values[i]);

        return out;
    };

    CHECK (onChannel (1).last() == 100);
    CHECK (onChannel (2).last() == 0);
    CHECK (onChannel (1).count() > 10 && onChannel (2).count() > 10);
}

void testARampPicksUpWhereTheLastOneEnded()
{
    std::printf ("from, left out, is wherever this node last left that controller\n");

    Script s { "function on.note(n)\n"
               "  if n.pitch == 60 then\n"
               "    ramp.cc { number = modwheel, from = 0, to = 100, over = sixteenth }\n"
               "  else\n"
               "    ramp.cc { number = modwheel, to = 0, over = quarter }\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto up = collectCC (s, 30);
    CHECK (up.last() == 100);

    s.send (MidiEvent::noteOn (1, 62, 100, 0));
    const auto down = collectCC (s, 60);

    CHECK (down.count() > 0);
    CHECK (down.values.front() < 100 && down.values.front() > 90);
    CHECK (down.last() == 0);
}

void testRampStopTakesTheOnesItNames()
{
    std::printf ("ramp.stop stops what it names, and everything when it names nothing\n");

    Script s { "function on.note(n)\n"
               "  if n.pitch == 60 then\n"
               "    ramp.cc { number = 1, from = 0, to = 127, over = whole }\n"
               "    ramp.cc { number = 2, from = 0, to = 127, over = whole }\n"
               "  else\n"
               "    ramp.stop { number = 1 }\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    CHECK (collectCC (s, 10, 1).count() > 0);

    s.send (MidiEvent::noteOn (1, 62, 100, 0));
    s.run();

    const auto afterStop = collectCC (s, 20, 1);
    const auto other = collectCC (s, 4, 2);

    CHECK (afterStop.count() == 0);   // the one named stopped
    CHECK (other.count() > 0);        // the one beside it did not
}

void testRampStopWithNothingStopsEverything()
{
    std::printf ("ramp.stop() stops every ramp this node is running\n");

    Script s { "function on.note(n)\n"
               "  if n.pitch == 60 then\n"
               "    ramp.cc { number = 1, from = 0, to = 127, over = whole }\n"
               "    ramp.cc { number = 2, from = 0, to = 127, over = whole }\n"
               "  else\n"
               "    ramp.stop()\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    collectCC (s, 10);

    s.send (MidiEvent::noteOn (1, 62, 100, 0));
    s.run();

    CHECK (collectCC (s, 20, 1).count() == 0);
    CHECK (collectCC (s, 20, 2).count() == 0);
}

void testRampStopCanNameAnOutlet()
{
    std::printf ("ramp.stop names a signal ramp by its outlet, and leaves the others alone\n");

    Script s { "node.outlets = { 'amount' }\n"
               "function on.note(n)\n"
               "  if n.pitch == 60 then\n"
               "    ramp.signal { outlet = 'amount', from = 0, to = 1, over = whole }\n"
               "    ramp.cc { number = 1, from = 0, to = 127, over = whole }\n"
               "  else\n"
               "    ramp.stop { outlet = 'amount' }\n"
               "  end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    CHECK (collectCC (s, 10).count() > 0);

    s.send (MidiEvent::noteOn (1, 62, 100, 0)).run();

    // Naming an outlet is not a way to fail the node, and it stops that ramp only.
    CHECK (s.error().empty());
    CHECK (collectCC (s, 10).count() > 0);
}

void testACurveShapesTheJourney()
{
    std::printf ("a named curve bends the line, and a function is a curve too\n");

    auto sweep = [] (const char* curve)
    {
        return std::string ("function on.note(n)\n")
             + "  ramp.cc { number = modwheel, from = 0, to = 127, over = quarter, curve = " + curve + " }\n"
             + "  return false\n"
             + "end";
    };

    // Halfway along, an ease_in has not got as far as a straight line and an ease_out has
    // got further -- which is what the shapes mean, and it needs no magic number to say.
    Script straight { sweep ("'linear'").c_str() };
    Script easedIn { sweep ("'ease_in'").c_str() };
    Script easedOut { sweep ("'ease_out'").c_str() };

    straight.send (MidiEvent::noteOn (1, 60, 100, 0));
    easedIn.send (MidiEvent::noteOn (1, 60, 100, 0));
    easedOut.send (MidiEvent::noteOn (1, 60, 100, 0));

    const auto halfway = 23;   // a quarter is 24000 samples, and a block is 512
    const auto middleOf = [] (Script& s) { return collectCC (s, halfway).last(); };

    const auto line = middleOf (straight);
    const auto slowStart = middleOf (easedIn);
    const auto fastStart = middleOf (easedOut);

    CHECK (line > 55 && line < 70);
    CHECK (slowStart < line - 10);
    CHECK (fastStart > line + 10);

    // Whatever shape it went in, it arrives.
    CHECK (collectCC (straight, 40).last() == 127);
    CHECK (collectCC (easedIn, 40).last() == 127);
    CHECK (collectCC (easedOut, 40).last() == 127);

    Script shaped { "function on.note(n)\n"
                    "  ramp.cc { number = modwheel, from = 0, to = 127, over = quarter,\n"
                    "            curve = function(x) if x < 0.5 then return 0 else return 1 end end }\n"
                    "  return false\n"
                    "end" };

    shaped.send (MidiEvent::noteOn (1, 60, 100, 0));
    const auto stepped = collectCC (shaped, 60);

    const std::vector<int> bottomThenTop { 0, 127 };

    CHECK (stepped.values == bottomThenTop);
}

void testACurveThatFailsIsReportedLikeAHandler()
{
    std::printf ("a curve that errors fails the node; one that loops is stopped\n");

    Script broken { "function on.note(n)\n"
                    "  ramp.cc { number = modwheel, to = 127, over = quarter,\n"
                    "            curve = function(x) return nothing.at.all end }\n"
                    "  return false\n"
                    "end" };

    broken.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    broken.run();

    CHECK (! broken.error().empty());

    Script looping { "function on.note(n)\n"
                     "  ramp.cc { number = modwheel, to = 127, over = quarter,\n"
                     "            curve = function(x) while true do end end }\n"
                     "  return false\n"
                     "end" };

    looping.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    looping.run();

    CHECK (looping.error().find ("too long") != std::string::npos);
}

void testARampCannotStartOneFromInsideACurve()
{
    std::printf ("a curve is arithmetic, not a place to start a ramp\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, to = 127, over = quarter,\n"
               "            curve = function(x) ramp.cc { number = 2, to = 1, over = quarter } return x end }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    s.run();

    CHECK (s.error().find ("curve") != std::string::npos);
}

void testATransportStopTakesEveryRamp()
{
    std::printf ("stopping the transport kills every ramp, where it stood\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 127, over = whole }\n"
               "  return false\n"
               "end" };

    s.test.context.transport.isPlaying = true;
    s.send (MidiEvent::noteOn (1, 60, 100, 0));

    const auto before = collectCC (s, 10);
    CHECK (before.count() > 0);

    s.test.context.transport.isPlaying = false;
    s.run();

    CHECK (collectCC (s, 20).count() == 0);
}

void testTheRampSlotsAreBounded()
{
    std::printf ("a seventeenth ramp is refused, and says so\n");

    Script s { "function on.note(n)\n"
               "  for i = 1, 20 do ramp.cc { number = i, from = 0, to = 127, over = whole } end\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    const auto logs = s.logs();

    CHECK (std::any_of (logs.begin(), logs.end(), [] (const std::string& line)
    {
        return line.find ("16 ramps") != std::string::npos;
    }));

    CHECK (s.error().empty());   // refused, not fatal
}

void testAZeroSampleBlockStepsNothing()
{
    std::printf ("a block of no samples moves no ramp\n");

    Script s { "function on.note(n)\n"
               "  ramp.cc { number = modwheel, from = 0, to = 127, over = quarter }\n"
               "  return false\n"
               "end" };

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    s.run (0);
    CHECK (s.size() == 0);

    s.run();
    CHECK (s.size() > 0);
}

void testTheOtherRampsMirrorTheirEmitters()
{
    std::printf ("bend, touch and signal ramp the way they emit\n");

    Script s { "node.outlets = { 'amount' }\n"
               "function on.note(n)\n"
               "  ramp.bend { from = 0, to = 8191, over = sixteenth }\n"
               "  ramp.touch { from = 0, to = 100, over = sixteenth }\n"
               "  ramp.touch { from = 0, to = 100, over = sixteenth, pitch = 'C3' }\n"
               "  ramp.signal { outlet = 'amount', from = 0, to = 1, over = sixteenth }\n"
               "  return false\n"
               "end" };

    auto bends = 0, pressures = 0, poly = 0;
    auto lastBend = 0, lastPressure = 0;

    s.send (MidiEvent::noteOn (1, 60, 100, 0));

    for (auto block = 0; block < 20; ++block)
    {
        s.run();

        for (const auto& event : s.out())
        {
            if (event.isPitchBend()) { ++bends; lastBend = event.pitchBendValue() - 8192; }
            if (event.type() == MidiType::channelPressure) { ++pressures; lastPressure = event.data1; }
            if (event.type() == MidiType::polyPressure) ++poly;
        }
    }

    CHECK (bends > 10 && lastBend == 8191);
    CHECK (pressures > 10 && lastPressure == 100);
    CHECK (poly > 10);
    CHECK (s.error().empty());
}

void testARampSaysWhatItNeeds()
{
    std::printf ("a ramp with nowhere to go, no time to take, or a curve nobody has, says so\n");

    Script noDestination { "function on.note(n) ramp.cc { number = 1, over = quarter } end" };
    noDestination.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (noDestination.error().find ("needs a to") != std::string::npos);

    Script noTime { "function on.note(n) ramp.cc { number = 1, to = 100 } end" };
    noTime.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (noTime.error().find ("needs an over") != std::string::npos);

    Script noNumber { "function on.note(n) ramp.cc { to = 100, over = quarter } end" };
    noNumber.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (noNumber.error().find ("needs a number") != std::string::npos);

    Script badTime { "function on.note(n) ramp.cc { number = 1, to = 100, over = 0 } end" };
    badTime.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (badTime.error().find ("over is") != std::string::npos);

    Script badCurve { "function on.note(n) ramp.cc { number = 1, to = 100, over = quarter, curve = 'swoosh' } end" };
    badCurve.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (badCurve.error().find ("no curve called 'swoosh'") != std::string::npos);

    Script badKey { "function on.note(n) ramp.cc { number = 1, to = 100, over = quarter, value = 3 } end" };
    badKey.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (badKey.error().find ("value") != std::string::npos);
}

void testSandboxRemovesPrintWarnAndMathRandom()
{
    std::printf ("the sandbox omits warn and math.random, and print points to log\n");

    Script s (R"(
        function on.note(n)
            log(tostring(warn == nil),
                tostring(math.random == nil), tostring(math.randomseed == nil))
        end
    )");

    CHECK (s.built);
    s.send (MidiEvent::noteOn (1, 60, 100)).run();
    CHECK (s.error().empty());
    CHECK (s.logs() == oneLog ("true true true"));

    Script p (R"(
        function on.note(n)
            print("hello")
        end
    )");

    CHECK (p.built);
    p.send (MidiEvent::noteOn (1, 60, 100)).run();
    CHECK (p.error().find ("log()") != std::string::npos);
}

void testTopLevelNearMemoryLimitWithChoicesFailsCleanly()
{
    std::printf ("exhausting the heap during parameter harvesting fails cleanly\n");

    // Consume almost the whole 4 MB script budget at top level, then declare Choices so
    // parameter-table population hits the ceiling inside pcall instead of aborting.
    Script s (R"(
        local hog = {}
        local chunk = string.rep("a", 16384)
        for i = 1, 240 do
            local ok = pcall(function() hog[#hog + 1] = chunk .. tostring(i) end)
            if not ok then break end
        end
        for k = 1, 40 do
            local ok = pcall(function()
                params["c" .. k] = Choice("C" .. k).options(
                    string.rep("x", 2048), string.rep("y", 2048), string.rep("z", 2048))
            end)
            if not ok then break end
        end
        on.other = pass
    )");

    // Either it compiled cleanly within budget or failed with a clean error -- never abort().
    CHECK (s.built || ! s.error().empty());
}

void testOutOfMemoryInHandlerDegradesWithoutCrashing()
{
    std::printf ("exhausting the script heap degrades cleanly instead of aborting\n");

    Script s (R"(
        params.mode = Choice("Mode").options("a", "b").default("a")
        local hog = {}
        function on.note(n)
            local chunk = string.rep("x", 65536)
            for i = 1, 200 do
                hog[#hog + 1] = chunk .. tostring(i)
            end
        end
    )");

    CHECK (s.built);
    s.send (MidiEvent::noteOn (1, 60, 100)).run();
    CHECK (! s.error().empty());

    // Subsequent blocks with Choice parameters continue to pass MIDI through safely.
    s.setParam ("mode", 1.0);
    s.send (MidiEvent::noteOn (1, 64, 90)).run();
    CHECK (s.contains (MidiType::noteOn, 64, 1));
}

void testVariableBlockSizeDoesNotTriggerFalseRelocation()
{
    std::printf ("changing block size does not trigger a false relocation reset\n");

    Script s (R"(
        local resets = 0
        function on.reset()
            resets = resets + 1
        end
        function on.note(n)
            n.pitch = 60 + resets
        end
    )");

    CHECK (s.built);

    // 48000 Hz, 120 bpm -> 24000 samples/beat.
    // First block: 12000 samples = 0.5 beat, ppq = 0.0 -> ends at 0.5.
    s.test.context.sampleRate = 48000.0;
    s.test.context.transport.isPlaying = true;
    s.test.context.transport.bpm = 120.0;
    s.test.context.transport.ppqPosition = 0.0;
    s.run (12000);

    // Second block: 256 samples (much smaller!), ppq = 0.5 -> continuous, NOT relocated.
    s.test.context.transport.ppqPosition = 0.5;
    s.send (MidiEvent::noteOn (1, 60, 100)).run (256);

    // Only the initial reset on start should have fired (resets == 1), not a second false relocation.
    CHECK (s.contains (MidiType::noteOn, 61, 1));
}

} // anonymous namespace


//==============================================================================
int main()
{
    testEmptyHandlerPassesEventsThrough();
    testUnhandledEventsDoNotComeOut();
    testMutationChangesTheEvent();
    testReturningFalseDropsTheEvent();

    testTheNoteOffFollowsTheNoteOn();
    testDroppingANoteOnDropsItsNoteOff();
    testHeldNotesKeepTheirRouting();
    testReleaseIsKeyedByTheIncomingNote();
    testReleaseFiresEvenForADroppedNote();

    testEmitNoteEndsItself();
    testGatedNoteEndsWithItsTrigger();
    testEmittedEventsComeOutBeforeTheEventTheyShape();
    testEmitAtDelaysInBeats();
    testAnEchoAtAPitchAlreadySoundingIsNotCancelled();
    testUnknownEmitKeyIsAnError();
    testEmitNoteNeedsADuration();
    testADurThatIsNotALengthSaysWhatItIs();
    testEmitCcBendTouchAndProgram();

    testEventFieldsPerType();
    testOnOtherSeesTheRawForm();
    testAtRetimesAnEvent();

    testTheVocabularyIsNumbers();
    testPitchNamesAreAcceptedWhereverAPitchIs();
    testABadPitchNameIsAnError();
    testScalesAreIndexedByDegree();
    testLogNamesAScale();
    testAProgressionReadsAChart();
    testAProgressionSharesTheBeatsOfABar();
    testAChordCarriesItsTensions();
    testAnAlteredTensionReplacesTheNaturalOne();
    testLogNamesAChordAndAProgression();
    testAProgressionIsLoudAboutWhatItCannotRead();
    testLogSaysWhatAnEventIs();
    testLogSaysWhereAStepIs();
    testLogShowsWhatATableHolds();
    testALongLogLineIsCutRatherThanDropped();
    testAnUnknownScaleOrChordIsAnError();
    testTransportIsReadable();
    testRandomIsSeededPerNodeAndReseedable();
    testBiasedRandomLeansWhereItIsAsked();
    testBiasedRandomReadsARangeTheWayRandomDoes();
    testAnUnknownBiasStrengthIsAnError();
    testABiasedDrawWithNoArgumentsReadsNoStrength();
    testChanceIsTrueAsOftenAsItIsAsked();
    testChanceDrawsFromTheNodesOwnSequence();
    testOddsOutsideZeroToOneAreAnError();

    testAWanderTakesTheRangesRandomTakes();
    testTwoWandersAreTwoWalks();
    testAWanderStepsAsFarAsItIsTold();
    testAWanderTurnsBackAtItsEnds();
    testAWanderAsksItsRangeEveryStep();
    testAWanderDrawsFromTheNodesOwnSequence();
    testAWanderSaysWhereItStands();
    testAWanderRefusesWhatIsNotARange();

    testMisspelledCallbackIsAnError();
    testACallbackDeclaredTwiceIsAnError();
    testAParameterMayNotShadowTheVocabulary();
    testALineAtTheTopLevelIsAnError();
    testASyntaxErrorIsReportedWithoutRunningTheScript();
    testATopLevelThatNeverFinishesIsStopped();
    testAScriptHasToClaimSomething();
    testTransportStartAndReset();
    testRelocatingTheTransportEndsGeneratedNotes();
    testTooManyHeldNotesIsReported();

    testParametersBuildTheDescriptor();
    testTextAreaIsReadOnceAsAString();
    testParametersReadBackAsTheRightThing();
    testAParameterActuallyDoesSomething();
    testWritingToAParameterIsAnError();
    testABadControlIsAnError();
    testOnParamFiresAfterCompileAndOnChange();
    testAScriptThatDeclaresNothingHasNoControls();
    testTheDefaultScriptDemonstratesTheApi();

    testEveryFiresOnTheGrid();
    testEveryTakesItsDivisionWhereItIsWritten();
    testTwoGridsInOneScript();
    testEveryGridPointFiresExactlyOnce();
    testAGridPointSeesAnEventFromTheSameBlock();
    testEveryPositionIsAbsolute();
    testTheStepKnowsItsOwnGrid();
    testAGridCanFollowAParameter();
    testWallClockNeedsATempo();
    testAZeroTimeSignatureDoesNotPoisonTheArithmetic();
    testAGridStartingJustPastAPointStillRuns();
    testEveryWantsANoteValue();
    testAGeneratorNeedsNoInput();
    testGateFromAStepIsAnError();
    testOnBlockFiresOncePerBlock();
    testARestInAStepPausesThePart();
    testOnBlockWaitsForItsLastCall();
    testAFullPoolPassesEventsThroughUnprocessed();

    testAPartPlaysWithTheTransport();
    testAPartRestartsWithTheTransport();
    testARelocateStartsThePartsFresh();
    testStopAndRunningSeeAPart();
    testPartsStartInDeclarationOrder();
    testPartMistakesAreLoud();

    testRestSplitsAHandlerAcrossBlocks();
    testTheEventIsASnapshotAfterARest();
    testReturningFalseAfterARestIsReported();
    testDownStaysLiveInsideALine();
    testARestFollowsTheTempo();
    testRestToWaitsForABoundary();
    testALineIsAGesture();
    testANamedLineIsAPart();
    testStartingANamedLineTwiceReplacesIt();
    testLinesRestAtUnrelatedPeriods();
    testResetKillsEveryLine();
    testAStoppedTransportCannotStrandAScheduledNote();
    testANoteReleasedBeforeItSoundsNeverHappens();
    testAGatedNoteReleasedBeforeItSoundsNeverHappens();
    testTheLinePoolIsBounded();

    testARampArrivesExactlyWhereItWasSent();
    testARampSendsNothingTwice();
    testARampStepsInsideTheBlock();
    testASecondRampReplacesTheFirst();
    testTheTargetIsTheName();
    testARampPicksUpWhereTheLastOneEnded();
    testRampStopTakesTheOnesItNames();
    testRampStopWithNothingStopsEverything();
    testRampStopCanNameAnOutlet();
    testACurveShapesTheJourney();
    testACurveThatFailsIsReportedLikeAHandler();
    testARampCannotStartOneFromInsideACurve();
    testATransportStopTakesEveryRamp();
    testTheRampSlotsAreBounded();
    testAZeroSampleBlockStepsNothing();
    testTheOtherRampsMirrorTheirEmitters();
    testARampSaysWhatItNeeds();
    testALineThatNeverRestsIsStopped();
    testRestOutsideAHandlerIsAnError();

    testALineStartsWhereItIsStarted();
    testABadDurationLeavesNothingSounding();
    testEmittingOnChannelAllUsesTheEventsChannel();
    testAFailedScriptLetsGoOfWhatItWasHolding();
    testALineCanStopItself();
    testANamedLineCanReplaceItself();
    testMistakesAreSaidOnceAndConditionsAreCounted();

    testArpeggiatorScript();
    testGenerativeThreePartScript();

    testAScriptInThePatchNamesItsOwnPorts();
    testAScriptWithNothingToAnnounceHasNoSignalPorts();
    testAScriptInThePatchNamesItself();
    testAScriptInThePatchCannotBeAnEndOfIt();
    testEmitSignalOnAnOutletThatIsNotThere();
    testUnknownEmitSignalKeyIsAnError();
    testEmitSignalOutsideAHandler();
    testSignalsBeyondTheBufferAreReported();
    testAScriptWithOnlyASignalHandlerStillNeedsNothingElse();

    testATaggedNoteSaysWhenItEnds();
    testAnUntaggedNoteSaysNothing();
    testAGatedNoteSaysWhyItEnded();
    testEndingANoteYourselfIsStillAnEnd();
    testWhatANoteEndEmitsLandsAtTheNotesEnd();
    testANoteEndCanEndAnotherNoteInTheSameBlock();
    testARunawayChainOfNoteEndsIsReported();
    testANoteEndHandlerCanRest();
    testATransportStopDoesNotFireNoteEnd();
    testANoteThatNeverSoundedNeverEnds();
    testEndingANoteThatHasNotBegunAnnouncesNothing();
    testATagTooLongIsAnError();
    testGateInsideANoteEndIsAnError();
    testATagIsOnlyForTheEmitterThatOwnsAnEnd();

    testSandboxRemovesPrintWarnAndMathRandom();
    testTopLevelNearMemoryLimitWithChoicesFailsCleanly();
    testOutOfMemoryInHandlerDegradesWithoutCrashing();
    testVariableBlockSizeDoesNotTriggerFalseRelocation();

    return mops::test::report();
}
