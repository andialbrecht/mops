// The example scripts, run against the real engine. Two jobs: every script in
// examples/ has to keep compiling as a library node type, and the handful of
// API truths the examples were built on stay written down as executable fact.
//
// Needs no JUCE. Without a full configure it builds by hand the same way the
// engine does: generate BundledScripts.cpp with cmake -P, compile the Lua
// subset from cmake/Lua.cmake plus src/engine/*.cpp plus this file, link, run
// with -DMOPS_REPO_ROOT=\"/path/to/repo\".

#include "TestSupport.h"

#include <fstream>
#include <sstream>
#include <string>

#ifndef MOPS_REPO_ROOT
#error "ExampleTests needs MOPS_REPO_ROOT to find the example scripts"
#endif

using namespace mops;
using namespace mops::test;

namespace
{

std::string slurp (const std::string& relative)
{
    const auto path = std::string (MOPS_REPO_ROOT) + "/" + relative;
    std::ifstream in (path);

    check (in.good(), "can read " + path, __FILE__, __LINE__);

    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/** One script node between MIDI in and MIDI out -- the same fixture the script
    API tests use, rebuilt here to keep the two files independent. */
struct Script
{
    TestGraph test;
    bool built = false;

    explicit Script (const std::string& code)
    {
        built = test.build ({ { node ("in", "midi.in"),
                                node ("s", "script", {}, { { "code", code } }),
                                node ("out", "midi.out") },
                              { cable ("in", "s"), cable ("s", "out") } });
    }

    std::string error() { return test.errorOf ("s"); }
    Script& send (const MidiEvent& e) { test.input.add (e); return *this; }
    Script& run (int n = 512) { test.run (n); test.input.clear(); return *this; }
    const EventBuffer& out() const { return test.output; }
};

/** An example script as a node type, wired between MIDI in and MIDI out. */
struct Example
{
    TestGraph test;
    bool built = false;

    explicit Example (const std::string& relative, std::map<std::string, double> params = {},
                      std::map<std::string, std::string> text = {})
    {
        test.addType ("user.example", slurp (relative));
        built = test.build ({ { node ("in", "midi.in"),
                                node ("x", "user.example", std::move (params), std::move (text)),
                                node ("out", "midi.out") },
                              { cable ("in", "x"), cable ("x", "out") } });
    }

    Example& send (const MidiEvent& e) { test.input.add (e); return *this; }
    Example& run (int n = 512) { test.run (n); test.input.clear(); return *this; }
    const EventBuffer& out() const { return test.output; }

    int countOns (int note = -1)
    {
        int n = 0;
        for (const auto& e : test.output)
            if (e.isNoteOn() && (note < 0 || e.noteNumber() == note)) ++n;
        return n;
    }

    int countOffs (int note = -1)
    {
        int n = 0;
        for (const auto& e : test.output)
            if (e.isNoteOff() && (note < 0 || e.noteNumber() == note)) ++n;
        return n;
    }
};

//==============================================================================
void everyExampleCompiles()
{
    std::printf ("every example compiles as a library node type\n");

    const char* files[] = {
        "examples/drift.lua", "examples/tape_loop.lua", "examples/arp.lua",
        "examples/quantize.lua", "examples/euclid.lua", "examples/strum.lua",
        "examples/pocket.lua", "examples/call.lua", "examples/answer.lua",
        "examples/life.lua",
        "examples/bells.lua", "examples/bounce.lua", "examples/ghost.lua",
        "examples/weather.lua", "examples/walk.lua", "examples/ride.lua",
        "examples/haze.lua", "examples/funk.lua",
        "examples/chord.lua", "examples/harmonize.lua",
        "examples/lfo.lua", "examples/ccmap.lua",
        "examples/gate.lua", "examples/swing.lua",
        "examples/ratchet.lua", "examples/mono.lua",
        "examples/sustain.lua", "examples/repeat.lua",
    };

    for (const auto* f : files)
    {
        std::string error;
        describeScript (f, f, slurp (f), &error);

        if (! error.empty())
            std::printf ("  %s: %s\n", f, error.c_str());

        check (error.empty(), std::string (f) + " compiles", __FILE__, __LINE__);
    }
}

//==============================================================================
// The API truths the examples stand on, pinned here against the real engine
// so a change in them names the examples it breaks.

/** n.down is live only inside the handler's own rests. A gesture's `n` is a
    frozen copy: it reads without error and never changes -- which is why
    repeat.lua keeps a ledger instead of asking a gesture to watch n.down. */
void gestureNDownIsFrozen()
{
    std::printf ("a gesture's n is a frozen copy: n.down never changes there\n");

    Script s { "function on.note(n)\n"
               "  line(function()\n"
               "    while n.down do\n"
               "      emit.note { pitch = 100, vel = 100, dur = 0.1 }\n"
               "      rest(0.5)\n"
               "    end\n"
               "  end)\n"
               "  return false\n"
               "end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0));
    for (int b = 0; b < 50; ++b) s.run();
    s.send (MidiEvent::noteOff (1, 60, 0, 0));

    int after = 0;
    for (int b = 0; b < 50; ++b)
    {
        s.run();
        for (const auto& e : s.out())
            if (e.isNoteOn() && e.noteNumber() == 100) ++after;
    }

    CHECK (s.error().empty());     // reading it is safe -- it just never flips
    CHECK (after > 0);             // the gesture is still going: frozen, not live
}

/** ...while the handler's own rest loop sees the release, as documented. */
void handlerNDownIsLive()
{
    std::printf ("n.down inside the handler's own rests is live\n");

    Script s { "function on.note(n)\n"
               "  rest(0.5)\n"
               "  while n.down do\n"
               "    emit.note { pitch = 100, vel = 100, dur = 0.1 }\n"
               "    rest(0.5)\n"
               "  end\n"
               "end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0));

    int held = 0;
    for (int b = 0; b < 100; ++b)
    {
        s.run();
        for (const auto& e : s.out())
            if (e.isNoteOn() && e.noteNumber() == 100) ++held;
    }

    s.send (MidiEvent::noteOff (1, 60, 0, 0));

    int after = 0;
    for (int b = 0; b < 100; ++b)
    {
        s.run();
        for (const auto& e : s.out())
            if (e.isNoteOn() && e.noteNumber() == 100) ++after;
    }

    CHECK (held >= 3);
    CHECK (after == 0);
}

/** `return false` in on.release is overridden: the paired note-off passes
    anyway, silently. Scripts that need to hold an ending back own the pairing
    instead (sustain.lua). */
void releaseCannotBeDropped()
{
    std::printf ("return false in on.release cannot drop a paired note-off\n");

    Script s { "function on.note(n) end\n"
               "function on.release(r) return false end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();

    bool offPassed = false;
    for (const auto& e : s.out())
        if (e.isNoteOff() && e.noteNumber() == 60) offPassed = true;

    CHECK (offPassed);
}

/** dur = "gate" works inside a gesture started from a note handler: the
    gesture inherits the note it was born from. */
void gateTiesInsideGesture()
{
    std::printf ("dur = 'gate' inside a gesture ties to the note being handled\n");

    Script s { "function on.note(n) line(function() emit.note { pitch = 72, dur = 'gate' } end) end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();

    bool sounded = false;
    for (const auto& e : s.out())
        if (e.isNoteOn() && e.noteNumber() == 72) sounded = true;

    s.send (MidiEvent::noteOff (1, 60, 0, 0)).run();

    bool released = false;
    for (const auto& e : s.out())
        if (e.isNoteOff() && e.noteNumber() == 72) released = true;

    CHECK (s.error().empty());
    CHECK (sounded);
    CHECK (released);
}

/** A release retimed far beyond the block is parked and delivered -- what
    gate.lua's stretch mode stands on. 8 beats at 120 bpm and 512 samples of
    48k is ~375 blocks. */
void releaseSurvivesALongPush()
{
    std::printf ("a release pushed 8 beats arrives 8 beats later\n");

    Script s { "function on.note(n) end\n"
               "function on.release(r) r.at = r.at + 8 end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    s.send (MidiEvent::noteOff (1, 60, 0, 0));

    int block = -1;
    for (int b = 1; b <= 500 && block < 0; ++b)
    {
        s.run();
        for (const auto& e : s.out())
            if (e.isNoteOff() && e.noteNumber() == 60) block = b;
    }

    CHECK (block > 350 && block < 400);
}

//==============================================================================
void chordMakesATriadAndEndsIt()
{
    std::printf ("chord.lua: a note in, a minor triad out, endings paired\n");

    Example x ("examples/chord.lua");
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (x.countOns() == 3);
    CHECK (x.countOns (60) == 1 && x.countOns (63) == 1 && x.countOns (67) == 1);

    x.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (x.countOffs() == 3);
}

void sustainHoldsForThePedal()
{
    std::printf ("sustain.lua: releases wait while the pedal is down\n");

    Example x ("examples/sustain.lua");
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    CHECK (x.countOns (60) == 1);

    x.send (MidiEvent::controlChange (1, 64, 127, 0)).run();

    bool pedalPassed = false;
    for (const auto& e : x.out())
        if (e.isCC()) pedalPassed = true;
    CHECK (! pedalPassed);                       // the node *is* the pedal

    x.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (x.countOffs (60) == 0);               // the pedal carries it

    x.send (MidiEvent::controlChange (1, 64, 0, 0)).run();
    CHECK (x.countOffs (60) == 1);               // and lets go
}

void monoStealsAndFallsBack()
{
    std::printf ("mono.lua: last note wins, and releasing it falls back\n");

    Example x ("examples/mono.lua");
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 100, 0)).run();
    x.send (MidiEvent::noteOn (1, 64, 100, 0)).run();

    CHECK (x.countOffs (60) == 1);               // stolen
    CHECK (x.countOns (64) == 1);

    // Releasing the *sounding* note with another still held: the off for 64
    // must come out, then 60 returns. A first draft lost that off -- this is
    // its regression test.
    x.send (MidiEvent::noteOff (1, 64, 0, 0)).run();
    CHECK (x.countOffs (64) == 1);
    CHECK (x.countOns (60) == 1);

    x.send (MidiEvent::noteOff (1, 60, 0, 0)).run();
    CHECK (x.countOffs (60) == 1);
}

void repeatStopsWithTheKey()
{
    std::printf ("repeat.lua: the held key retriggers, the lifted key stops\n");

    Example x ("examples/repeat.lua");
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 100, 0));

    int held = 0;
    for (int b = 0; b < 100; ++b)                // ~2.1 beats at 1/16
    {
        x.run();
        held += x.countOns (60);
    }

    x.send (MidiEvent::noteOff (1, 60, 0, 0));

    int after = 0;
    for (int b = 0; b < 100; ++b)
    {
        x.run();
        after += x.countOns (60);
    }

    CHECK (held >= 6);
    CHECK (after == 0);
    CHECK (x.test.errorOf ("x").empty());
}

/** This was a limitation: several future notes of the SAME pitch scheduled with
    `emit.note { at = ... }` from one handler call used to collide in the engine's
    note-off bookkeeping. When the first note's owed off fell due,
    cancelParkedNoteOn matched the *next* note's still-parked note-on by pitch and
    cancelled it, and the cascade ate every note after the first.

    An owed note and its note-on now carry a serial that pairs them, so a figure
    repeating one pitch comes out whole -- which is what ratchet.lua went back to
    spelling with `at`. bounce.lua and walk.lua still spell their figures the long
    way round, each for a reason of its own now rather than for this one. */
void samePitchScheduledAheadAllArrive()
{
    std::printf ("same-pitch notes scheduled ahead from one call all arrive\n");

    Script s { "function on.note(n)\n"
               "  emit.note { pitch = 72, vel = 90, dur = 0.2, at = 0.5 }\n"
               "  emit.note { pitch = 72, vel = 90, dur = 0.2, at = 1.0 }\n"
               "  emit.note { pitch = 72, vel = 90, dur = 0.2, at = 1.5 }\n"
               "end" };
    CHECK (s.built);

    s.send (MidiEvent::noteOn (1, 60, 100, 0));

    int ons = 0, offs = 0;
    for (int b = 0; b < 150; ++b)
    {
        s.run();
        for (const auto& e : s.out())
            if (e.noteNumber() == 72)
            {
                if (e.isNoteOn()) ++ons;
                if (e.isNoteOff()) ++offs;
            }
    }

    CHECK (s.error().empty());
    CHECK (ons == 3);      // three were asked for
    CHECK (offs == 3);     // and none of them hangs
}

//==============================================================================
void bellsRingPlainHunt()
{
    std::printf ("bells.lua: the first two rows are rounds, then the cross\n");

    Example x ("examples/bells.lua");
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    std::vector<int> rung;
    for (int b = 0; b < 400 && rung.size() < 12; ++b)
    {
        x.run();
        for (const auto& e : x.out())
            if (e.isNoteOn()) rung.push_back (e.noteNumber());
    }

    // Six bells on a C3 major scale: rounds is the scale falling from A3 to
    // C3, and the first change crosses every adjacent pair.
    const std::vector<int> expected = { 69, 67, 65, 64, 62, 60,      // 1 2 3 4 5 6
                                        67, 69, 64, 65, 60, 62 };    // 2 1 4 3 6 5

    CHECK (rung.size() >= 12);
    bool match = rung.size() >= 12;
    for (size_t i = 0; i < 12 && match; ++i)
        match = rung[i] == expected[i];

    if (! match)
    {
        std::printf ("   heard:");
        for (size_t i = 0; i < rung.size() && i < 12; ++i) std::printf (" %d", rung[i]);
        std::printf ("\n");
    }

    CHECK (match);
}

void bounceComesToRest()
{
    std::printf ("bounce.lua: a struck note bounces to rest and stays there\n");

    Example x ("examples/bounce.lua");
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 110, 0));

    int ons = 0;
    for (int b = 0; b < 150; ++b)      // ~3.2 beats: the whole bounce tail
    {
        x.run();
        ons += x.countOns (60);
    }

    // The played note plus four bounces: gaps 0.5, 0.35, 0.245, 0.17, then
    // 0.12 is under a thirty-second and the ball is at rest.
    CHECK (ons == 5);

    int later = 0;
    for (int b = 0; b < 100; ++b)
    {
        x.run();
        later += x.countOns (60);
    }

    CHECK (later == 0);
}

void ratchetBurstsInFull()
{
    std::printf ("ratchet.lua: a certain ratchet is the note plus every repeat\n");

    Example x ("examples/ratchet.lua", { { "chance", 1.0 } });
    CHECK (x.built);

    x.send (MidiEvent::noteOn (1, 60, 100, 0));

    int ons = 0;
    for (int b = 0; b < 60; ++b)       // the whole burst: three 1/32 repeats
    {
        x.run();
        ons += x.countOns (60);
    }

    CHECK (ons == 4);                  // the note and all three repeats

    int later = 0;
    for (int b = 0; b < 60; ++b)
    {
        x.run();
        later += x.countOns (60);
    }

    CHECK (later == 0);
}

void ghostPlaysWhenYouStop()
{
    std::printf ("ghost.lua: it learns, takes over the silence, and yields\n");

    Example x ("examples/ghost.lua");
    CHECK (x.built);

    // Teach it a little tune, one note roughly every half beat -- ten notes,
    // nine transitions, past its threshold of eight.
    const int tune[] = { 60, 62, 64, 62, 60, 62, 64, 65, 64, 62 };

    for (int note : tune)
    {
        x.send (MidiEvent::noteOn (1, note, 90, 0));
        for (int b = 0; b < 12; ++b) x.run();
        x.send (MidiEvent::noteOff (1, note, 0, 0));
        for (int b = 0; b < 12; ++b) x.run();
    }

    // Fall silent. Patience is two beats; give it six. Any note-on in this
    // stretch is the ghost's -- nothing was sent.
    int ghosted = 0;
    for (int b = 0; b < 300; ++b)
    {
        x.run();
        ghosted += x.countOns();
    }

    CHECK (ghosted >= 3);

    // Interrupt it. The ghost may finish at most the one note it had already
    // scheduled; within its two-beat patience it must not start another.
    x.send (MidiEvent::noteOn (1, 64, 90, 0)).run();
    x.send (MidiEvent::noteOff (1, 64, 0, 0));

    int after = 0;
    for (int b = 0; b < 60; ++b)       // ~1.3 beats, inside its patience
    {
        x.run();
        after += x.countOns();
    }

    CHECK (after <= 1);
    CHECK (x.test.errorOf ("x").empty());
}

/** walk.lua claims its line is a function of the timeline and of nothing else:
    no state survives a step, so the playhead landing on a bar for the second
    time has to walk it the same way. This is that claim, and the range and the
    four-to-the-bar promise of Busyness at zero with it. */
void walkIsAFunctionOfTheTimeline()
{
    std::printf ("walk.lua: the same bars walk the same line after a relocate\n");

    Example x ("examples/walk.lua", { { "busy", 0.0 } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    auto play = [&x] (int blocks)
    {
        std::vector<int> heard;

        for (int b = 0; b < blocks; ++b)
        {
            x.run();

            for (const auto& e : x.out())
                if (e.isNoteOn()) heard.push_back (e.noteNumber());
        }

        return heard;
    };

    const auto first = play (360);              // two bars, and a little short of the third

    x.test.context.transport.ppqPosition = 0.0; // back to the top
    const auto again = play (360);

    CHECK (first.size() >= 8);
    CHECK (first == again);

    // Busyness at zero is four to the bar: no ornaments, no holes, one note a
    // beat. 360 blocks of 512 at 48k and 120 bpm is 7.68 beats, so the eight
    // downbeats from 0 to 7 have sounded and the ninth is a third of a beat off.
    CHECK (first.size() == 8);

    // Every note inside the range the node was given -- E0 to G2, the low four
    // strings and the thumb position above them.
    bool inRange = true;

    for (const auto note : first)
        inRange = inRange && note >= 28 && note <= 55;

    CHECK (inRange);
    CHECK (x.test.errorOf ("x").empty());
}

/** The chart is the score: a bar of the text is a bar of the music, a slash chord
    puts the bass where the sheet says, and NC is a bar nobody plays. This is also
    the one test that drives a TextArea through the engine end to end. */
void walkFollowsTheChart()
{
    std::printf ("walk.lua: bars, a slash chord's bass, and NC as silence\n");

    Example x ("examples/walk.lua", { { "busy", 0.0 } },
               { { "chords", "C7 | F7/A | NC | G7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    std::vector<int> heard;

    // 585 blocks of 512 at 48k and 120 bpm is 12.5 beats: the first three bars and
    // the downbeat of the fourth, with the next beat half a beat away.
    for (int b = 0; b < 585; ++b)
    {
        x.run();

        for (const auto& e : x.out())
            if (e.isNoteOn()) heard.push_back (e.noteNumber());
    }

    // Four beats of C7, four of F7/A, four of nothing, then the G7 downbeat.
    CHECK (heard.size() == 9);

    if (heard.size() != 9)
        return;

    CHECK (heard[0] % 12 == 0);     // C7 walks from its root
    CHECK (heard[4] % 12 == 9);     // F7/A from the note under the slash, not from F
    CHECK (heard[8] % 12 == 7);     // and the silent bar is silent, so this is G7's

    bool inRange = true;

    for (const auto note : heard)
        inRange = inRange && note >= 28 && note <= 55;

    CHECK (inRange);
    CHECK (x.test.errorOf ("x").empty());
}

/** Every note-on with the beat it landed on. 48k at 120 bpm is 24000 samples to the
    beat, and the event's own offset inside its block is what says which side of a beat
    line it fell -- the block is 512 samples wide and a beat line lands anywhere in it,
    so counting blocks alone puts a note played a hundredth of a beat late on the beat
    before. Which is a thing this file got wrong before it got it right. */
std::vector<std::pair<int, int>> playAndTime (Example& x, int blocks)
{
    std::vector<std::pair<int, int>> heard;

    for (int b = 0; b < blocks; ++b)
    {
        x.run();

        for (const auto& e : x.out())
            if (e.isNoteOn())
            {
                const auto at = (static_cast<double> (b) * 512.0 + e.sampleOffset) / 24000.0;
                heard.emplace_back (static_cast<int> (at), e.noteNumber());
            }
    }

    return heard;
}

int countAt (const std::vector<std::pair<int, int>>& heard, int beat)
{
    int n = 0;

    for (const auto& [at, note] : heard)
        if (at == beat) ++n;

    return n;
}

int noteAt (const std::vector<std::pair<int, int>>& heard, int beat)
{
    for (const auto& [at, note] : heard)
        if (at == beat) return note;

    return -1;
}

/** A two-feel is not a walk with holes in it: the bar lines are roots, the half bars
    are chord tones, and the beats between them are silent whatever else is going on. */
void walkPlaysInTwo()
{
    std::printf ("walk.lua: in two, bar lines are roots and the beats between are silent\n");

    Example x ("examples/walk.lua", { { "busy", 0.0 }, { "push", 0.0 }, { "feel", 1 } },
               { { "chords", "C7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playAndTime (x, 360);     // eight beats, two bars

    CHECK (noteAt (heard, 0) % 12 == 0);         // C7 starts on C
    CHECK (noteAt (heard, 4) % 12 == 5);         // F7 on F

    // The half bars are the chord, whichever tone of it the dice picked.
    const auto second = noteAt (heard, 2) % 12;
    const auto sixth = noteAt (heard, 6) % 12;

    CHECK (second == 0 || second == 4 || second == 7 || second == 10);
    CHECK (sixth == 5 || sixth == 9 || sixth == 0 || sixth == 3);

    // Two and four never sound in two. Beats three and seven may: that is the walk-up
    // into the change, which is part of the feel rather than an exception to it.
    CHECK (countAt (heard, 1) == 0);
    CHECK (countAt (heard, 5) == 0);
    CHECK (x.test.errorOf ("x").empty());
}

/** A pushed change is played an eighth early and the downbeat it belongs to keeps
    quiet -- two beats agreeing about something neither of them remembers. */
void walkPushesTheChange()
{
    std::printf ("walk.lua: a pushed change arrives early and its downbeat stays silent\n");

    Example x ("examples/walk.lua", { { "busy", 0.0 }, { "push", 1.0 } },
               { { "chords", "C7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playAndTime (x, 360);

    // Beat three carries two notes: its own, and F7's first note half a beat later.
    CHECK (countAt (heard, 3) == 2);
    CHECK (countAt (heard, 4) == 0);

    bool early = false;

    for (const auto& [at, note] : heard)
        if (at == 3 && note % 12 == 5) early = true;

    CHECK (early);
    CHECK (x.test.errorOf ("x").empty());
}

//==============================================================================
// funk.lua. A bass that repeats rather than composes, so what these check is the
// two halves of that: the one, which is never in doubt, and the figure around it,
// which comes back exactly as often as Variation says it may. Like the ride tests
// below they keep the fraction of a beat rather than rounding it away -- half of
// what this node is about is where inside a sixteenth a note actually lands.

/** A beat line lands wherever it lands inside a block, and an event can only be
    placed on a whole sample -- so a note aimed at the beat arrives on the sample at
    or just before it, and every window here opens one sample early. */
constexpr double sample = 1.0 / 24000.0;

struct Struck
{
    double at;
    int pitch;
    int vel;
};

std::vector<Struck> playFunk (Example& x, int blocks)
{
    std::vector<Struck> heard;

    for (int b = 0; b < blocks; ++b)
    {
        x.run();

        for (const auto& e : x.out())
            if (e.isNoteOn())
                heard.push_back ({ (static_cast<double> (b) * 512.0 + e.sampleOffset) / 24000.0,
                                   e.noteNumber(), e.velocity() });
    }

    return heard;
}

/** The promise Busyness at zero makes: the one, and nothing else. Every bar line and
    every chord that arrives, on the chord's lowest root, harder than anything the node
    can otherwise play -- and no second note anywhere in the bar. */
void funkKeepsTheOne()
{
    std::printf ("funk.lua: at rest it plays the one and nothing else\n");

    Example x ("examples/funk.lua",
               { { "busy", 0.0 }, { "ghosts", 0.0 }, { "push", 0.0 } },
               { { "chords", "Cm7 | Fm7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playFunk (x, 360);        // 7.68 beats: both bars, and neither twice

    CHECK (heard.size() == 2);

    if (heard.size() != 2)
        return;

    // On the beat, near enough: the one wears a quarter of the Laid back knob, which
    // at 14 ms and 120 bpm is seven thousandths of a beat.
    CHECK (heard[0].at < 0.05);
    CHECK (heard[1].at >= 4.0 - sample && heard[1].at < 4.05);

    CHECK (heard[0].pitch % 12 == 0);            // Cm7 from its own lowest C
    CHECK (heard[1].pitch % 12 == 5);            // Fm7 from its own lowest F

    // Both inside the range the node was given -- E0 to E2, the four strings of a bass
    // and the octave above the lowest of them.
    CHECK (heard[0].pitch >= 28 && heard[0].pitch <= 52);
    CHECK (heard[1].pitch >= 28 && heard[1].pitch <= 52);

    // A one is a one: louder than the mezzo-forte the beats of the bar get.
    CHECK (heard[0].vel > 88);
    CHECK (heard[1].vel > 88);
    CHECK (x.test.errorOf ("x").empty());
}

/** Every note of a bar written down as where in the bar it fell and what it was, with
    the touch left out -- which is exactly what Variation at zero promises to repeat. */
std::vector<std::pair<int, int>> figureOf (const std::vector<Struck>& heard, int bar)
{
    std::vector<std::pair<int, int>> figure;

    for (const auto& h : heard)
    {
        const auto into = h.at - bar * 4.0;

        // A sixteenth is a quarter of a beat; the drag and the hammer-on's delay are
        // both well inside one, so rounding down names the step it was aimed at.
        if (into >= -sample && into < 4.0)
            figure.emplace_back (static_cast<int> ((into + sample) * 4.0), h.pitch);
    }

    return figure;
}

/** The design in one test. A figure is drawn from its chord's own number, so it comes
    back every time that chord does and nothing has to remember it; Variation is how
    often a beat draws from the bar instead, and at the top of the knob no two bars
    are alike. One chord, four bars, and the difference between the two knob ends is
    the whole file. */
void funkRepeatsItsFigure()
{
    std::printf ("funk.lua: the figure belongs to the chord, the variation to the bar\n");

    Example same ("examples/funk.lua", { { "vary", 0.0 } }, { { "chords", "Cm7 |" } });
    CHECK (same.built);

    same.test.context.transport.isPlaying = true;

    const auto heard = playFunk (same, 760);     // a shade over four bars
    const auto first = figureOf (heard, 0);

    CHECK (first.size() >= 3);                   // there is a figure to repeat at all
    CHECK (first == figureOf (heard, 1));
    CHECK (first == figureOf (heard, 2));
    CHECK (first == figureOf (heard, 3));
    CHECK (same.test.errorOf ("x").empty());

    // The touch is the one thing that never repeats: same notes, never quite the same
    // hand. (Two bars of the same figure with every velocity equal would mean the
    // humanising had been seeded from the figure by mistake.)
    bool touched = false;

    for (size_t i = 0; i < heard.size(); ++i)
        for (size_t j = i + 1; j < heard.size(); ++j)
            if (heard[i].pitch == heard[j].pitch && heard[i].vel != heard[j].vel)
                touched = true;

    CHECK (touched);

    Example fresh ("examples/funk.lua", { { "vary", 1.0 } }, { { "chords", "Cm7 |" } });
    CHECK (fresh.built);

    fresh.test.context.transport.isPlaying = true;

    const auto improvised = playFunk (fresh, 760);
    const auto opening = figureOf (improvised, 0);
    bool differed = false;

    for (int b = 1; b < 4; ++b)
        differed = differed || figureOf (improvised, b) != opening;

    CHECK (differed);
    CHECK (fresh.test.errorOf ("x").empty());
}

/** A pushed one arrives on the bar before it and the downbeat it belongs to keeps
    quiet -- two bars agreeing about a note neither of them remembers. It is walk.lua's
    trick at bar length, and the note it plays early is a one and sounds like one. */
void funkAnticipatesTheOne()
{
    std::printf ("funk.lua: a pushed one arrives early and its downbeat stays silent\n");

    Example x ("examples/funk.lua",
               { { "busy", 0.0 }, { "ghosts", 0.0 }, { "push", 1.0 } },
               { { "chords", "Cm7 | Fm7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playFunk (x, 360);

    // The first bar's one has nothing before it to be played on, so it is where it is.
    CHECK (! heard.empty());

    if (heard.empty())
        return;

    CHECK (heard[0].at < 0.05);
    CHECK (heard[0].pitch % 12 == 0);

    // The second bar's is somewhere in the last beat of the first, and it is F.
    int early = 0, onTheBeat = 0;

    for (const auto& h : heard)
    {
        if (h.at >= 3.4 && h.at < 4.0 - sample && h.pitch % 12 == 5 && h.vel > 88) ++early;
        if (h.at >= 4.0 - sample && h.at < 4.5) ++onTheBeat;
    }

    CHECK (early == 1);
    CHECK (onTheBeat == 0);
    CHECK (x.test.errorOf ("x").empty());
}

/** Nothing survives a step but the chart, so the playhead landing on a bar for the
    second time has to play it the same way -- ghosts, hammer-ons and all. */
void funkIsAFunctionOfTheTimeline()
{
    std::printf ("funk.lua: the same bars play the same figure after a relocate\n");

    Example x ("examples/funk.lua");
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    auto play = [&x] (int blocks)
    {
        std::vector<int> heard;

        for (const auto& h : playFunk (x, blocks))
            heard.push_back (h.pitch);

        return heard;
    };

    const auto first = play (380);               // two bars and a little

    x.test.context.transport.ppqPosition = 0.0;  // back to the top
    const auto again = play (380);

    CHECK (first.size() >= 8);
    CHECK (first == again);
    CHECK (x.test.errorOf ("x").empty());
}

//==============================================================================
// ride.lua. Where the walk tests round a note onto the beat it belongs to, these
// keep the fraction: a drummer *is* his placement, and the difference between a
// figure caught with the band and one comped a moment behind it is two
// hundredths of a beat.

struct Heard
{
    double at;
    int note;
};

/** A chord the player puts down at a beat, as hard as they put it down. */
struct Stab
{
    double at;
    int vel;
};

/** Plays the node for a while with the player stabbing chords at the given beats,
    and answers with every note-on and where in the timeline it landed. */
std::vector<Heard> playRide (Example& x, int blocks, const std::vector<Stab>& stabs = {})
{
    const int chord[] = { 60, 64, 67, 71 };
    std::vector<Heard> heard;

    for (int b = 0; b < blocks; ++b)
    {
        const auto from = static_cast<double> (b) * 512.0 / 24000.0;

        for (const auto& stab : stabs)
            if (stab.at >= from && stab.at < from + 512.0 / 24000.0)
                for (const auto note : chord)
                    x.send (MidiEvent::noteOn (1, note, static_cast<uint8_t> (stab.vel),
                                               static_cast<int> ((stab.at - from) * 24000.0)));

        x.run();

        for (const auto& e : x.out())
            if (e.isNoteOn())
                heard.push_back ({ (static_cast<double> (b) * 512.0 + e.sampleOffset) / 24000.0,
                                   e.noteNumber() });
    }

    return heard;
}

/** Anything of this note inside a window that starts on the beat. */
bool soundedAt (const std::vector<Heard>& heard, int note, double beat, double window)
{
    for (const auto& h : heard)
        if (h.note == note && h.at >= beat - sample && h.at < beat + window) return true;

    return false;
}

/** The ride cymbal on every beat and the hi-hat on two and four -- the pattern
    everything else in the node is played around. */
void rideKeepsTheTime()
{
    std::printf ("ride.lua: the ride is on every beat and the hi-hat on two and four\n");

    Example x ("examples/ride.lua", { { "energy", 0.0 } },
               { { "chart", "F7 | F7 | F7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    // 570 blocks of 512 at 48k and 120 bpm is 12.16 beats: three bars, and the
    // fourth -- where a fill may live -- left out of it.
    const auto heard = playRide (x, 570);
    bool everyBeat = true;

    for (int beat = 0; beat < 12; ++beat)
        everyBeat = everyBeat && soundedAt (heard, 51, beat, 0.05);

    CHECK (everyBeat);

    // The foot: six of them in twelve beats, and every one on a two or a four.
    int hats = 0;
    bool strayed = false;

    for (const auto& h : heard)
        if (h.note == 44)
        {
            ++hats;
            strayed = strayed || static_cast<int> (h.at + 0.05) % 2 == 0;
        }

    CHECK (hats == 6);
    CHECK (! strayed);
    CHECK (x.test.errorOf ("x").empty());
}

/** A bar of NC is a break, and what a drummer plays in a break is his foot. */
void rideLaysOutInABreak()
{
    std::printf ("ride.lua: an NC bar is a break, and only the hi-hat keeps it\n");

    Example x ("examples/ride.lua", {}, { { "chart", "F7 | NC | F7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playRide (x, 400);           // 8.5 beats: through the second bar
    int hats = 0, rest = 0;

    for (const auto& h : heard)
        if (h.at >= 4.0 - sample && h.at < 8.0 - sample)
        {
            if (h.note == 44) ++hats; else ++rest;
        }

    CHECK (hats == 2);
    CHECK (rest == 0);
    CHECK (x.test.errorOf ("x").empty());
}

/** The claim the whole node is built around: a figure played in the same place in
    the form three choruses running is one he is waiting for on the fourth, with
    nothing played to cue him. Two runs of the same twelve bars, one with a player
    in the room and one without, and the difference is the memory.

    The window is what tells a caught figure from a comped one: comping wears the
    Laid back knob -- a full 25 ms here -- and a hit caught *with* the band leans on
    the beat, so anything inside two hundredths of a beat was aimed there. */
void rideRemembersWhereYouPlayed()
{
    std::printf ("ride.lua: a figure played three choruses running is caught on the fourth\n");

    auto play = [] (const std::vector<Stab>& stabs)
    {
        Example x ("examples/ride.lua",
                   { { "response", 1.0 }, { "feather", 0.0 }, { "energy", 0.2 },
                     { "arc", 0.0 }, { "behind", 25.0 } },
                   { { "chart", "F7 | F7 |" } });

        check (x.built, "ride.lua builds over a two-bar chart", __FILE__, __LINE__);
        x.test.context.transport.isPlaying = true;

        // 1690 blocks is 36 beats: four and a half choruses of a two-bar form.
        return playRide (x, 1690, stabs);
    };

    // A snare within a hundredth of a beat was aimed at the beat: comping wears
    // the full 25 ms, and even a fill's first stroke is 10 ms behind it.
    auto caught = [] (const std::vector<Heard>& heard, double beat)
    {
        return soundedAt (heard, 38, beat, 0.01);
    };

    // Beat two of the form: not a bar line, so no cymbal of its own falls there.
    const auto listened = play ({ { 2.0, 110 }, { 10.0, 110 }, { 18.0, 110 } });
    const auto alone = play ({});

    CHECK (caught (listened, 26.0));
    CHECK (caught (listened, 34.0));
    CHECK (! caught (alone, 26.0));
    CHECK (! caught (alone, 34.0));
}

/** The bug a steady player found, and the reason an accent has to be a comparison.
    The file accumulates, so an absolute threshold on it is cleared by *everything*
    eventually: play a chord on every beat for a few choruses and the drummer ends
    up catching a figure on every one of them -- kick, snare and ride together, four
    to the bar, which is the opposite of comping. Nothing you play evenly is an
    accent, so after a few choruses of it he should be back to playing time. */
void rideDoesNotCatchEverything()
{
    std::printf ("ride.lua: a player who leans on every beat has named no figure at all\n");

    Example x ("examples/ride.lua",
               { { "response", 1.0 }, { "feather", 0.0 }, { "energy", 0.2 },
                 { "arc", 0.0 }, { "behind", 25.0 } },
               { { "chart", "F7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    std::vector<Stab> everyBeat;

    for (int beat = 0; beat < 52; ++beat)
        everyBeat.push_back ({ static_cast<double> (beat), 110 });

    const auto heard = playRide (x, 2400, everyBeat);   // 51 beats: six choruses of two bars
    int caught = 0;

    // The last two choruses, by which time he has heard enough to know that all of
    // this is just how loudly you play.
    for (int beat = 32; beat < 48; ++beat)
        if (soundedAt (heard, 38, beat, 0.01)) ++caught;

    CHECK (caught <= 2);
    CHECK (x.test.errorOf ("x").empty());
}

/** And the other side of that coin, because the cheap fix for the bug above is to
    switch the memory off and the expensive one is to make it mean something. A
    player who is busy on every beat *and* leans on one of them has named a figure,
    and it is the leaning that names it -- so that beat is caught, chorus after
    chorus, while the twenty-one around it are left to the ride cymbal. */
void rideCatchesAFigureInsideBusyPlaying()
{
    std::printf ("ride.lua: an accent inside busy playing is still a figure\n");

    Example x ("examples/ride.lua",
               { { "response", 1.0 }, { "feather", 0.0 }, { "energy", 0.2 },
                 { "arc", 0.0 }, { "behind", 25.0 } },
               { { "chart", "F7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    // A chord on every beat, and on the third beat of every chorus a hard one.
    std::vector<Stab> busy;

    for (int beat = 0; beat < 52; ++beat)
        busy.push_back ({ static_cast<double> (beat), beat % 8 == 2 ? 127 : 70 });

    const auto heard = playRide (x, 2400, busy);
    int accent = 0, elsewhere = 0;

    for (int beat = 24; beat < 48; ++beat)
        if (soundedAt (heard, 38, beat, 0.01))
        {
            if (beat % 8 == 2) ++accent; else ++elsewhere;
        }

    CHECK (accent >= 2);            // three chances, and he takes them
    CHECK (elsewhere <= 2);
    CHECK (x.test.errorOf ("x").empty());
}

/** The kit map is what makes him portable between drum libraries: a voice a line,
    a name or a number on the right of it, and anything not named stays where
    General MIDI put it. */
void rideTakesItsKitFromTheMap()
{
    std::printf ("ride.lua: the kit map moves a voice, by number and by name\n");

    Example x ("examples/ride.lua", { { "energy", 0.0 } },
               { { "chart", "F7 | F7 |" },
                 { "kit", "ride = 60\nhat = Eb3\n" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playRide (x, 400);           // 8.5 beats: two bars and a little
    bool everyBeat = true;

    for (int beat = 0; beat < 8; ++beat)
        everyBeat = everyBeat && soundedAt (heard, 60, beat, 0.05);

    CHECK (everyBeat);                              // the ride, where the number put it

    int hats = 0, gm = 0, feathered = 0;

    for (const auto& h : heard)
    {
        if (h.note == 63) ++hats;                   // Eb3, where the name put it
        if (h.note == 51 || h.note == 44) ++gm;     // and nothing left behind
        if (h.note == 36) ++feathered;              // a voice not in the map is still GM
    }

    CHECK (hats == 4);
    CHECK (gm == 0);
    CHECK (feathered > 0);
    CHECK (x.test.errorOf ("x").empty());
}

/** Solo hands him the time: no ride, no two and four, no form -- and still playing. */
void rideSoloDropsTheTime()
{
    std::printf ("ride.lua: soloing, he keeps no time at all\n");

    Example x ("examples/ride.lua", { { "solo", 1.0 } }, { { "chart", "F7 | F7 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playRide (x, 900);           // 19 beats
    int cymbals = 0;

    for (const auto& h : heard)
        if (h.note == 51 || h.note == 53) ++cymbals;

    CHECK (cymbals == 0);
    CHECK (heard.size() > 10);
    CHECK (x.test.errorOf ("x").empty());
}



/** haze.lua's claim, and the only one worth a test: a note two chords have in common
    is struck once and held through both, rather than struck twice. The chords either
    side of it work that out from the same function and never speak, which is what
    makes the pad one thing changing shape instead of four chords in a row. */
void hazeHoldsWhatTwoChordsShare()
{
    std::printf ("haze.lua: a note two chords share is struck once and held\n");

    // Two chords a whole note apart that share four notes -- everything but the bass
    // moves nowhere, so almost nothing should be struck on the second bar.
    Example x ("examples/haze.lua", { { "drift", 0.0 }, { "motion", 0.0 } },
               { { "chords", "Dm9 | Dm11 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    // 370 blocks of 512 at 48k and 120 bpm is 7.9 beats: both bars, and stopping
    // short of the form coming round, which is where a pad re-articulates.
    const auto heard = playAndTime (x, 370);

    // Six voices on the downbeat: an open bass and four above it.
    CHECK (countAt (heard, 0) == 6);

    // The second chord moves the voices it has to and no others, so its bar is
    // struck but not fully struck.
    CHECK (countAt (heard, 4) > 0);
    CHECK (countAt (heard, 4) < 6);

    // Nothing sounds anywhere but on the two chord changes.
    CHECK (heard.size() == static_cast<size_t> (countAt (heard, 0) + countAt (heard, 4)));

    // And the claim itself: no pitch is struck twice. A note the two chords share is
    // one note held across both, not the same note played again underneath itself.
    for (size_t i = 0; i < heard.size(); ++i)
        for (size_t j = i + 1; j < heard.size(); ++j)
            CHECK (heard[i].second != heard[j].second);

    CHECK (x.test.errorOf ("x").empty());
}

/** The chart is the score here too: the bass takes the note under a slash, the upper
    voices sit around the register they were given, and a bar of NC is a bar nobody
    plays. */
void hazeVoicesWhereItIsTold()
{
    std::printf ("haze.lua: an open bass under the register, a slash bass, and NC\n");

    Example x ("examples/haze.lua", { { "drift", 0.0 }, { "motion", 0.0 }, { "voices", 3 } },
               { { "chords", "Dm9 | F6/9/A | NC | Csus2 |" } });
    CHECK (x.built);

    x.test.context.transport.isPlaying = true;

    const auto heard = playAndTime (x, 620);          // thirteen beats: all four bars

    CHECK (! heard.empty());

    // Register is E3 = 64 by default and the bass sits two octaves under it, so the
    // whole thing lives between the two -- and no voice strays far above the knot.
    for (const auto& [at, note] : heard)
        CHECK (note >= 64 - 2 * 12 - 12 && note <= 64 + 24);

    // The second bar's bass is the note under the slash, not the chord's own root.
    int lowest = 127;

    for (const auto& [at, note] : heard)
        if (at == 4 && note < lowest) lowest = note;

    CHECK (lowest % 12 == 9);                         // A, from F6/9/A

    // The third bar says NC, so nothing is struck in it.
    CHECK (countAt (heard, 8) == 0);
    CHECK (countAt (heard, 9) == 0);
    CHECK (countAt (heard, 12) > 0);                  // and the fourth bar comes back
    CHECK (x.test.errorOf ("x").empty());
}


} // namespace

//==============================================================================
int main()
{
    everyExampleCompiles();

    gestureNDownIsFrozen();
    handlerNDownIsLive();
    releaseCannotBeDropped();
    gateTiesInsideGesture();
    releaseSurvivesALongPush();

    chordMakesATriadAndEndsIt();
    sustainHoldsForThePedal();
    monoStealsAndFallsBack();
    repeatStopsWithTheKey();

    samePitchScheduledAheadAllArrive();

    bellsRingPlainHunt();
    bounceComesToRest();
    ratchetBurstsInFull();
    ghostPlaysWhenYouStop();
    walkIsAFunctionOfTheTimeline();
    walkFollowsTheChart();
    hazeHoldsWhatTwoChordsShare();
    hazeVoicesWhereItIsTold();
    walkPlaysInTwo();
    walkPushesTheChange();

    funkKeepsTheOne();
    funkRepeatsItsFigure();
    funkAnticipatesTheOne();
    funkIsAFunctionOfTheTimeline();

    rideKeepsTheTime();
    rideLaysOutInABreak();
    rideRemembersWhereYouPlayed();
    rideDoesNotCatchEverything();
    rideCatchesAFigureInsideBusyPlaying();
    rideTakesItsKitFromTheMap();
    rideSoloDropsTheTime();

    return report();
}
