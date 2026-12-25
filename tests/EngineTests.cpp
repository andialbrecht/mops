// Engine tests. The graph runner, the built-in nodes, and the script node's older
// process(ev) shape. The callback API has its own target -- see ScriptTests.cpp.

#include "TestSupport.h"

#include "engine/Macros.h"

#include <cmath>

using namespace mops;
using namespace mops::test;

namespace
{

//==============================================================================
void testPassThrough()
{
    std::printf ("pass-through\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"), node ("out", "midi.out") },
                         { cable ("in", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 60);
    CHECK (test.output[0].velocity() == 100);
}

void testTranspose()
{
    std::printf ("transpose\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose", { { "semitones", 12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);
}

/** The classic MIDI plugin bug: change the transposition while a note is held and the
    note-off must still match the note-on that was actually sent. */
void testTransposeReleasesHeldNotes()
{
    std::printf ("transpose keeps held notes consistent\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose", { { "semitones", 12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();
    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);

    // Knob moves while the key is still down.
    test.graph->findNode ("t")->parameters.setById ("semitones", -5);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isNoteOff());
    CHECK (test.output[0].noteNumber() == 72);
}

void testNoteFilterDropsMatchingNoteOff()
{
    std::printf ("note filter drops the whole note\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("f", "noteFilter", { { "low", 60 }, { "high", 127 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "f"), cable ("f", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 48, 100, 0));
    test.input.add (MidiEvent::noteOff (1, 48, 0, 10));
    test.input.add (MidiEvent::noteOn (1, 72, 100, 20));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);
}

/** Events scheduled past the end of a block have to come back in a later one. */
void testDelayCrossesBlockBoundary()
{
    std::printf ("delay crosses block boundaries\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0 },     // milliseconds
                                                 { "timeMs", 20 },      // 960 samples at 48k
                                                 { "repeats", 1 },
                                                 { "feedback", 1.0 },
                                                 { "dry", 1 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run (512);

    CHECK (test.output.size() == 1);  // only the dry note so far
    CHECK (test.output[0].sampleOffset == 0);

    // The echo sits at sample 960, which falls into the second block.
    test.input.clear();
    test.run (512);

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].sampleOffset == 960 - 512);

    test.run (512);
    CHECK (test.output.size() == 0);
}

/** Some hosts call a MIDI effect with an empty audio buffer. Nothing may get stuck in
    the deferral queue just because the block reports no samples. */
/** One hop is not enough to find the interesting failure: an event parked for several
    blocks has to survive every shift on the way, including the one that moves it below
    the threshold it is tested against. */
void testDelayAcrossSeveralBlocks()
{
    std::printf ("an event parked for several blocks still arrives\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0 },     // milliseconds
                                                 { "timeMs", 100 },     // 4800 samples at 48k
                                                 { "repeats", 1 },
                                                 { "feedback", 1.0 },
                                                 { "dry", 0 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run (512);
    test.input.clear();

    auto arrived = 0;

    for (auto block = 2; block <= 20; ++block)
    {
        test.run (512);

        for (const auto& e : test.output)
        {
            ++arrived;
            CHECK (block == 10);
            CHECK (e.sampleOffset == 4800 - 9 * 512);
        }
    }

    CHECK (arrived == 1);
}

void testZeroLengthBlockStillPassesEvents()
{
    std::printf ("a zero-length block still passes events\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose", { { "semitones", 12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run (0);

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);
}

void testSplitRoutesNoteOffToTheSameOutput()
{
    std::printf ("split keeps note pairs together\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "split", { { "point", 60 } }),
                           node ("low", "transpose", { { "semitones", -12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "low", 0, 0), cable ("low", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 48, 100, 0));
    test.input.add (MidiEvent::noteOn (1, 72, 100, 1));  // high output is not connected
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 36);
}

void testImplicitMerge()
{
    std::printf ("two cables into one port merge\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "transpose", { { "semitones", 12 } }),
                           node ("b", "transpose", { { "semitones", 7 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("in", "b"), cable ("a", "out"), cable ("b", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 2);
}

/** The patch you build first: the dry note straight to the output, plus a transposed
    copy alongside it. Both notes have to leave the graph. */
void testDryPlusTransposedCopy()
{
    std::printf ("dry path alongside a transposed path\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose", { { "semitones", 7 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out"), cable ("in", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 2);

    bool sawOriginal = false;
    bool sawTransposed = false;

    for (const auto& event : test.output)
    {
        sawOriginal |= event.noteNumber() == 60;
        sawTransposed |= event.noteNumber() == 67;
    }

    CHECK (sawOriginal);
    CHECK (sawTransposed);

    // ...and both note-offs come back out, or the notes hang.
    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 2);
}

void testFeedbackLoopIsRejected()
{
    std::printf ("feedback loops are rejected\n");

    GraphSpec spec { { node ("in", "midi.in"),
                       node ("a", "through"),
                       node ("b", "through"),
                       node ("out", "midi.out") },
                     { cable ("in", "a"), cable ("a", "b"), cable ("b", "a"), cable ("b", "out") } };

    auto registry = createDefaultRegistry();
    auto result = compileGraph (spec, registry);

    CHECK (! result.ok());
    CHECK (! result.errors.empty());
}

void testUnknownNodeTypeIsReported()
{
    std::printf ("unknown node types are reported\n");

    auto registry = createDefaultRegistry();
    auto result = compileGraph ({ { node ("x", "no.such.node") }, {} }, registry);

    CHECK (! result.ok());
    CHECK (result.errors.size() == 1);
    CHECK (result.errors[0].nodeId == "x");
}

//==============================================================================
/** The script node as a node in a graph: what the graph runner needs from it. The
    API it runs is exercised in ScriptTests.cpp. */
void testScriptNodeInAGraph()
{
    std::printf ("a script node takes its place in the graph\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {},
                                 { { "code", "function on.note(n) n.pitch = n.pitch + 7 end" } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.errorOf ("s").empty());
    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 67);
}

/** The script a fresh node starts out with. Nothing else compiles it, so a typo in it
    would ship as "every new script node is broken". */
void testDefaultScriptWorks()
{
    std::printf ("the default script compiles and runs\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script"),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.errorOf ("s").empty());
    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 60);
}

/** A broken script must not take the graph with it: the node falls back to passing
    events through and reports the problem. */
void testBrokenScriptFallsBackToPassThrough()
{
    std::printf ("a broken script degrades to pass-through\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {}, { { "code", "this is not lua" } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 60);
    CHECK (! test.errorOf ("s").empty());
}

//==============================================================================
// Macros. What the DAW automates is a macro; what a macro drives is resolved against
// whatever graph happens to be installed. These test the resolving and the arithmetic;
// that a host parameter reaches them is ProcessorTests.

/** A graph with something worth automating in it: two transposes and a split. */
TestGraph macroGraph()
{
    TestGraph test;

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose"),
                           node ("u", "transpose"),
                           node ("s", "split"),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "u"), cable ("u", "s"),
                           cable ("s", "out") } }));

    return test;
}

double parameterOf (TestGraph& test, const std::string& nodeId, const std::string& paramId)
{
    auto* target = test.graph->findNode (nodeId);
    return target->parameters.get (static_cast<size_t> (target->parameters.indexOf (paramId)));
}

std::vector<MacroDefinition> oneMacro (MacroTarget target)
{
    std::vector<MacroDefinition> macros (numMacros);
    macros[0].targets.push_back (std::move (target));
    return macros;
}

void setMacro (double* values, size_t index, double value)
{
    for (size_t i = 0; i < numMacros; ++i)
        values[i] = 0.0;

    values[index] = value;
}

void testMacroSweepsItsRange()
{
    std::printf ("a macro sweeps the range it was given\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    const auto kept = routing.resolve (oneMacro ({ "t", "semitones", -12, 12 }), *test.graph);

    CHECK (routing.size() == 1);
    CHECK (kept[0].targets.size() == 1);

    setMacro (values, 0, 0.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == -12);

    setMacro (values, 0, 0.5);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == 0);

    setMacro (values, 0, 1.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == 12);
}

/** No invert flag: a range written backwards is a range that runs backwards. */
void testInvertedRangeRunsBackwards()
{
    std::printf ("an inverted range runs backwards\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    routing.resolve (oneMacro ({ "t", "semitones", 12, -12 }), *test.graph);

    setMacro (values, 0, 0.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == 12);

    setMacro (values, 0, 1.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == -12);
}

/** A macro is continuous and a split point is not. Sweeping one across the other has to
    land on note numbers, or the range shown in the editor is not the range heard. */
void testSteppedTargetLandsOnLegalValues()
{
    std::printf ("a stepped target only lands on legal values\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    routing.resolve (oneMacro ({ "s", "point", 48, 60 }), *test.graph);

    bool allIntegral = true;
    bool reachedBothEnds = false;

    for (int i = 0; i <= 200; ++i)
    {
        setMacro (values, 0, i / 200.0);
        routing.apply (values);

        const auto value = parameterOf (test, "s", "point");
        allIntegral = allIntegral && value == std::floor (value);
        reachedBothEnds = reachedBothEnds || value == 60;

        CHECK (value >= 48 && value <= 60);
    }

    CHECK (allIntegral);
    CHECK (reachedBothEnds);
}

/** The point of a macro: one knob, several parameters. */
void testOneMacroDrivesSeveralParameters()
{
    std::printf ("one macro drives several parameters\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    std::vector<MacroDefinition> macros (numMacros);
    macros[0].targets.push_back ({ "t", "semitones", 0, 12 });
    macros[0].targets.push_back ({ "u", "semitones", 0, -24 });
    macros[3].targets.push_back ({ "s", "point", 24, 36 });

    routing.resolve (macros, *test.graph);
    CHECK (routing.size() == 3);

    setMacro (values, 0, 1.0);
    routing.apply (values);

    CHECK (parameterOf (test, "t", "semitones") == 12);
    CHECK (parameterOf (test, "u", "semitones") == -24);
    CHECK (parameterOf (test, "s", "point") == 24);   // macro 3 is still at zero
}

/** An unset range is the whole control, which is what "map this to a macro" means before
    anything more specific has been said. */
void testUnsetRangeIsTheWholeControl()
{
    std::printf ("an unset range sweeps the whole control\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    const auto kept = routing.resolve (oneMacro ({ "t", "semitones" }), *test.graph);

    CHECK (kept[0].targets[0].min == -48);
    CHECK (kept[0].targets[0].max == 48);

    setMacro (values, 0, 1.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == 48);
}

/** Resolving drops what a node can testify about: a parameter it does not have. */
void testRenamedTargetsAreDropped()
{
    std::printf ("a parameter a node does not have is dropped\n");

    auto test = macroGraph();
    MacroRouting routing;

    std::vector<MacroDefinition> macros (numMacros);
    macros[0].targets.push_back ({ "t", "renamed", 0, 1 });     // no such parameter
    macros[0].targets.push_back ({ "t", "semitones", 0, 1 });   // this one is real

    const auto kept = routing.resolve (macros, *test.graph);

    CHECK (routing.size() == 1);
    CHECK (kept[0].targets.size() == 1);
    CHECK (kept[0].targets[0].paramId == "semitones");
}

/**
    Absent from the graph is not absent from the patch.

    The graph is only ever the last patch that compiled: it lags the editor by a rebuild,
    and lags indefinitely while a patch does not compile. Dropping a mapping because the
    node is not in it would delete mappings onto nodes that have just been drawn, so
    whether a node still exists is asked of the patch instead.
*/
void testATargetOutsideTheGraphIsKept()
{
    std::printf ("a target the graph has not caught up with is kept\n");

    auto test = macroGraph();
    MacroRouting routing;

    std::vector<MacroDefinition> macros (numMacros);
    macros[0].targets.push_back ({ "not_yet", "semitones", 0, 1 });

    auto kept = routing.resolve (macros, *test.graph);

    CHECK (routing.size() == 0);            // nothing to drive
    CHECK (kept[0].targets.size() == 1);    // but the mapping stands

    // The patch is what settles it. Once the node is not in that either, it is gone.
    CHECK (pruneMacrosToNodes (kept, { "in", "t", "u", "s", "out", "not_yet" })[0].targets.size() == 1);

    kept = pruneMacrosToNodes (kept, { "in", "t", "u", "s", "out" });
    CHECK (kept[0].targets.empty());
}

/** A script body is not a thing a macro can sweep. */
void testTextualTargetsAreDropped()
{
    std::printf ("a textual parameter is not mappable\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {}, { { "code", "on.other = pass" } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    MacroRouting routing;
    const auto kept = routing.resolve (oneMacro ({ "s", "code", 0, 1 }), *test.graph);

    CHECK (routing.size() == 0);
    CHECK (kept[0].targets.empty());
}

/**
    The edge the whole rule turns on.

    A script being edited spends most of its keystrokes uncompilable, and a script that
    did not compile never ran the lines declaring its controls -- so it reports the
    parameters of its *type* instead of its own. Reading that as "you renamed it" would
    delete the mapping halfway through typing the new name.
*/
void testMappingSurvivesABrokenScript()
{
    std::printf ("a mapping survives a script that does not compile\n");

    const char* const working = "params.depth = Knob(\"Depth\").range(0, 12).step(1)\n"
                                "function on.note(n) n.pitch = n.pitch + params.depth end\n";

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {}, { { "code", working } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    MacroRouting routing;
    auto kept = routing.resolve (oneMacro ({ "s", "depth", 0, 12 }), *test.graph);

    CHECK (routing.size() == 1);
    CHECK (kept[0].targets.size() == 1);

    // Halfway through renaming `depth`, the script does not compile.
    TestGraph broken;
    CHECK (broken.build ({ { node ("in", "midi.in"),
                             node ("s", "script", {}, { { "code", "params.dep" } }),
                             node ("out", "midi.out") },
                           { cable ("in", "s"), cable ("s", "out") } }));

    CHECK (! broken.errorOf ("s").empty());

    MacroRouting brokenRouting;
    kept = brokenRouting.resolve (kept, *broken.graph);

    CHECK (brokenRouting.size() == 0);          // nothing to drive while it is broken
    CHECK (kept[0].targets.size() == 1);        // but the mapping is still there

    // The rename lands, and now the script is in a position to say the parameter is gone.
    TestGraph renamed;
    CHECK (renamed.build ({ { node ("in", "midi.in"),
                              node ("s", "script", {},
                                    { { "code", "params.amount = Knob(\"Amount\").range(0, 12)\n"
                                                "function on.note(n) n.pitch = n.pitch + params.amount end\n" } }),
                              node ("out", "midi.out") },
                            { cable ("in", "s"), cable ("s", "out") } }));

    CHECK (renamed.errorOf ("s").empty());

    MacroRouting renamedRouting;
    kept = renamedRouting.resolve (kept, *renamed.graph);

    CHECK (renamedRouting.size() == 0);
    CHECK (kept[0].targets.empty());
}

/** Two authorities on one value would make the patch depend on which moved last. */
void testAParameterHasOneMacro()
{
    std::printf ("a parameter is driven by one macro only\n");

    auto test = macroGraph();
    MacroRouting routing;
    double values[numMacros] {};

    std::vector<MacroDefinition> macros (numMacros);
    macros[0].targets.push_back ({ "t", "semitones", 0, 12 });
    macros[1].targets.push_back ({ "t", "semitones", 0, -12 });

    const auto kept = routing.resolve (macros, *test.graph);

    CHECK (routing.size() == 1);
    CHECK (kept[0].targets.size() == 1);
    CHECK (kept[1].targets.empty());

    setMacro (values, 1, 1.0);
    routing.apply (values);
    CHECK (parameterOf (test, "t", "semitones") == 0);   // macro 1 was the one dropped
}

/** Automation moves a parameter far faster and far oftener than a hand does, so the
    note-off guarantee is worth checking under it rather than assuming. */
void testMacroDoesNotStrandHeldNotes()
{
    std::printf ("a macro moving under a held note does not strand it\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("t", "transpose"),
                           node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out") } }));

    MacroRouting routing;
    double values[numMacros] {};

    routing.resolve (oneMacro ({ "t", "semitones", -24, 24 }), *test.graph);

    setMacro (values, 0, 0.75);            // +12
    routing.apply (values);

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);

    // The lane sweeps while the key is down.
    for (int i = 0; i < 8; ++i)
    {
        setMacro (values, 0, i / 8.0);
        routing.apply (values);
        test.input.clear();
        test.run();
    }

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);   // the pitch it started on
}


//==============================================================================
// Signals: what one node tells another, on its own cables.

const char* const decidingNode = R"(
node.outlets = { "echoed" }

function on.note(n)
  emit.signal { outlet = "echoed", value = n.pitch }
end
)";

const char* const listeningNode = R"(
node.inlets = { "cue" }

local heard = 0

function on.signal(s)
  heard = s.value
end

function on.note(n)
  n.pitch = heard + 12
end
)";

void testSignalArrivesBeforeTheNoteItIsAbout()
{
    std::printf ("a signal reaches the node it is cabled to, ahead of the event\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);
    test.addType ("listening", listeningNode);

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "deciding"),
                           node ("b", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    // 72 is 60 + an octave: the listener heard the pitch before the note carrying it
    // arrived. Without the signal it would still be holding its starting 0.
    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);
}

void testSignalCablesAreCounted()
{
    std::printf ("a signal cable is a cable, and the graph counts it\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);
    test.addType ("listening", listeningNode);

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "deciding"),
                           node ("b", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    CHECK (test.graph->getNumConnections() == 4);
}

void testSignalCableCannotCloseALoop()
{
    std::printf ("a signal cable is an edge, so it cannot close a loop\n");

    TestGraph test;
    test.addType ("deciding", R"(
node.inlets = { "back" }
node.outlets = { "echoed" }

function on.note(n) emit.signal { outlet = "echoed" } end
function on.signal(s) end
)");

    // Two nodes of the same type, cabled to each other's inlet: MIDI never flows in a
    // circle here, and the signals still do, which is exactly what is refused.
    GraphSpec spec { { node ("in", "midi.in"),
                       node ("a", "deciding"),
                       node ("b", "deciding"),
                       node ("out", "midi.out") },
                     { cable ("in", "a"), cable ("a", "out"),
                       signalCable ("a", "b"), signalCable ("b", "a") } };

    auto result = compileGraph (spec, test.registry);

    CHECK (! result.ok());
    CHECK (! result.errors.empty());
}

void testSignalPastTheBlockArrivesInALaterOne()
{
    std::printf ("a signal scheduled past the block is parked and arrives later\n");

    TestGraph test;
    test.addType ("late", R"(
node.outlets = { "tick" }

function on.note(n)
  emit.signal { outlet = "tick", value = 1, at = ms(20) }
end
)");

    test.addType ("answering", R"(
node.inlets = { "cue" }

function on.note(n) end
function on.signal(s) emit.cc { number = 20, value = 64 } end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "late"),
                           node ("b", "answering"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    // 20 ms is 960 samples, which is past the end of a 512-sample block.
    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isNoteOn());

    test.input.clear();
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isCC());
    CHECK (test.output[0].sampleOffset == 960 - 512);
}

void testTheInletSaysWhatTheSignalIsAbout()
{
    std::printf ("which inlet a signal arrived on is what it means\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);
    test.addType ("two", R"(
node.inlets = { "quiet", "loud" }

function on.note(n) end

function on.signal(s)
  if s.inlet == "loud" then emit.cc { number = 20, value = 64 } end
end
)");

    const auto patch = [] (int inlet)
    {
        return GraphSpec { { node ("in", "midi.in"),
                             node ("a", "deciding"),
                             node ("b", "two"),
                             node ("out", "midi.out") },
                           { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                             signalCable ("a", "b", 0, inlet) } };
    };

    CHECK (test.build (patch (1)));
    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.output.size() == 2);   // the note, and the CC the "loud" inlet asked for

    TestGraph other;
    other.addType ("deciding", decidingNode);
    other.addType ("two", R"(
node.inlets = { "quiet", "loud" }

function on.note(n) end

function on.signal(s)
  if s.inlet == "loud" then emit.cc { number = 20, value = 64 } end
end
)");

    CHECK (other.build (patch (0)));
    other.input.add (MidiEvent::noteOn (1, 60, 100));
    other.run();

    CHECK (other.output.size() == 1);   // the same signal, on the inlet that ignores it
}

void testACableToAnInletThatIsNotThereIsReported()
{
    std::printf ("a signal cable to a node with no inlets is a compile error\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);

    GraphSpec spec { { node ("in", "midi.in"),
                       node ("a", "deciding"),
                       node ("out", "midi.out") },
                     { cable ("in", "a"), cable ("a", "out"), signalCable ("a", "out") } };

    auto result = compileGraph (spec, test.registry);

    CHECK (! result.ok());
    CHECK (! result.errors.empty());
    CHECK (result.errors.front().message.find ("inlet") != std::string::npos);
}

void testSeveralSendersReachOneInlet()
{
    std::printf ("two outlets into one inlet merge, the way two cables into one input do\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);
    test.addType ("counting", R"(
node.inlets = { "cue" }

local heard = 0

function on.signal(s) heard = heard + 1 end
function on.note(n) n.pitch = 60 + heard end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "deciding"),
                           node ("b", "deciding"),
                           node ("c", "counting"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "c"), cable ("c", "out"),
                           signalCable ("a", "c"), signalCable ("b", "c") } }));

    test.input.add (MidiEvent::noteOn (1, 48, 100));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 62);   // both senders were heard
}


/** The signal a handler was given is its own, even after it rests: a line resumes in a
    later block, by which time a shared object would be holding somebody else's. */
void testARestingSignalHandlerKeepsItsOwnSignal()
{
    std::printf ("a signal handler that rests still reads the signal it was given\n");

    TestGraph test;
    test.addType ("twice", R"(
node.outlets = { "a" }

function on.note(n)
  emit.signal { outlet = "a", value = 11 }
  emit.signal { outlet = "a", value = 22 }
end
)");

    test.addType ("slow", R"(
node.inlets = { "cue" }

function on.note(n) end

function on.signal(s)
  rest(ms(20))
  emit.cc { number = 20, value = s.value }
end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "twice"),
                           node ("b", "slow"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.output.size() == 1);   // the note; both handlers are resting

    test.input.clear();
    test.run();

    CHECK (test.errorOf ("b").empty());
    CHECK (test.output.size() == 2);

    auto values = 0;

    for (const auto& e : test.output)
        if (e.isCC())
            values += e.ccValue();

    CHECK (values == 33);   // 11 and 22, not 22 twice
}


/** Two senders on one inlet: the inlet says what the signal is about, `from` says who
    said it. Without that, merging is possible and useless. */
void testASignalSaysWhoSentIt()
{
    std::printf ("a signal carries the name of the node that sent it\n");

    TestGraph test;
    test.addType ("chords", R"(
node.name    = "Chord Detector"
node.outlets = { "out" }

function on.note(n) emit.signal { outlet = "out", value = 1 } end
)");

    test.addType ("keys", R"(
node.name    = "Key Detector"
node.outlets = { "out" }

function on.note(n) emit.signal { outlet = "out", value = 2 } end
)");

    // One inlet, two cables into it, and a receiver that answers each sender differently.
    test.addType ("listening", R"(
node.inlets = { "cue" }

function on.note(n) end

function on.signal(s)
  if s.from == "Chord Detector" then emit.cc { number = 20, value = 64 } end
  if s.from == "Key Detector"   then emit.cc { number = 21, value = 64 } end
end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "chords"),
                           node ("b", "keys"),
                           node ("c", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "c"), cable ("c", "out"),
                           signalCable ("a", "c"), signalCable ("b", "c") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.errorOf ("c").empty());

    auto fromChords = 0;
    auto fromKeys = 0;

    for (const auto& e : test.output)
    {
        fromChords += e.isCC() && e.ccNumber() == 20 ? 1 : 0;
        fromKeys   += e.isCC() && e.ccNumber() == 21 ? 1 : 0;
    }

    CHECK (fromChords == 1);
    CHECK (fromKeys == 1);
}

/** A node that never said what it is called is called what its type is called, which is
    the name on the palette entry and on the box. */
void testASenderWithNoNameOfItsOwnIsItsType()
{
    std::printf ("a sender that named nothing is named by its type\n");

    TestGraph test;
    test.addType ("deciding", decidingNode);
    test.addType ("naming", R"(
node.inlets = { "cue" }

function on.note(n) end
function on.signal(s) log(s.from .. "." .. s.outlet) end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "deciding"),
                           node ("b", "naming"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    const auto logs = test.logsOf ("b");

    CHECK (logs.size() == 1);
    CHECK (logs.front() == "deciding.echoed");
}


/** The case the sender's name cannot answer: one node saying two different things into
    one inlet. `from` is the same for both; the outlet is what tells them apart. */
void testTwoOutletsOfOneNodeAreToldApart()
{
    std::printf ("a signal carries the outlet it left by, in the sender's own words\n");

    TestGraph test;
    test.addType ("chords", R"(
node.name    = "Chord Detector"
node.outlets = { "root", "quality" }

function on.note(n)
  emit.signal { outlet = "root",    value = n.pitch }
  emit.signal { outlet = "quality", value = 1 }
end
)");

    test.addType ("listening", R"(
node.inlets = { "cue" }

local root = 0

function on.signal(s)
  if s.from == "Chord Detector" and s.outlet == "root" then root = s.value end
end

function on.note(n) n.pitch = root + 12 end
)");

    // Both outlets of one node into the same inlet.
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "chords"),
                           node ("b", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b", 0, 0), signalCable ("a", "b", 1, 0) } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.errorOf ("b").empty());
    CHECK (test.output.size() == 1);

    // 72 is the root heard on the right outlet. The quality signal, which arrives on the
    // same inlet from the same node, would make it 13.
    CHECK (test.output[0].noteNumber() == 72);
}

/** The node holds its own schedule for the same reason it holds its own MIDI one: what the
    graph runner parks, it parks where a reset cannot reach, and a signal firing four beats
    after the transport stopped lands in whatever the patch does next. */
void testAStoppedTransportCannotStrandAScheduledSignal()
{
    std::printf ("a transport stop takes the signals the script scheduled with it\n");

    TestGraph test;
    test.addType ("late", R"(
node.outlets = { "a" }

function on.note(n)
  emit.signal { outlet = "a", value = 7, at = bar * 2 }
end
)");

    test.addType ("listening", R"(
node.inlets = { "cue" }

function on.note(n) end
function on.signal(s) emit.cc { number = 20, value = s.value } end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "late"),
                           node ("b", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("a", "b"), cable ("b", "out"),
                           signalCable ("a", "b") } }));

    test.context.transport.isPlaying = true;
    test.run();                                    // consume the initial reset
    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();
    test.input.clear();

    test.context.transport.isPlaying = false;
    test.run();

    // Two bars is 16 blocks of a beat; the signal was due somewhere in the middle of them.
    for (auto block = 0; block < 24; ++block)
    {
        test.run (24000);

        for (const auto& e : test.output)
            CHECK (! e.isCC());
    }
}

/** Saying nothing about a side means one port there; saying `{}` means none. Before this
    the two were the same, because the buffer vectors never go below one and the cable was
    checked against those -- so a node the canvas drew with no handles still took one. */
void testANodeThatDeclaredNoOutputsTakesNoCable()
{
    std::printf ("a node that declared no outputs is not wired to as though it had one\n");

    TestGraph test;
    test.addType ("terminal", R"(
node.outputs = {}

function on.note(n) end
)");

    test.addType ("emitting", R"(
node.outputs = {}

function on.note(n) emit.note { pitch = "C3", dur = eighth } end
)");

    GraphSpec spec { { node ("in", "midi.in"),
                       node ("a", "terminal"),
                       node ("out", "midi.out") },
                     { cable ("in", "a"), cable ("a", "out") } };

    auto result = compileGraph (spec, test.registry);

    CHECK (! result.ok());
    CHECK (! result.errors.empty());

    if (! result.errors.empty())
        CHECK (result.errors[0].message.find ("no output 0") != std::string::npos);

    // The other side of the same question: an input it does have still takes one, and the
    // node runs -- it just has nowhere to emit, which is what saying `{}` asked for.
    CHECK (test.build ({ { node ("in", "midi.in"), node ("a", "emitting") },
                         { cable ("in", "a") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run();

    CHECK (test.errorOf ("a").find ("this node has 0 outputs") != std::string::npos);
}

void testHiddenHostPortsAndNegativePortsAreRejected()
{
    std::printf ("hidden host ports and negative ports are rejected\n");

    TestGraph test;

    // Wiring into midi.in's hidden host input must be rejected.
    {
        GraphSpec spec { { node ("in", "midi.in"),
                           node ("t", "through"),
                           node ("out", "midi.out") },
                         { cable ("t", "in"), cable ("in", "out") } };
        const auto result = compileGraph (spec, test.registry);
        CHECK (! result.ok());
    }

    // Wiring out of midi.out's hidden host output must be rejected.
    {
        GraphSpec spec { { node ("in", "midi.in"),
                           node ("t", "through"),
                           node ("out", "midi.out") },
                         { cable ("in", "out"), cable ("out", "t") } };
        const auto result = compileGraph (spec, test.registry);
        CHECK (! result.ok());
    }

    // Negative port indices must be rejected rather than clamped to 0.
    {
        GraphSpec spec { { node ("in", "midi.in"), node ("out", "midi.out") },
                         { { "in", -1, "out", 0 } } };
        const auto result = compileGraph (spec, test.registry);
        CHECK (! result.ok());
    }
}

} // anonymous namespace


//==============================================================================
int main()
{
    testPassThrough();
    testTranspose();
    testTransposeReleasesHeldNotes();
    testNoteFilterDropsMatchingNoteOff();
    testDelayCrossesBlockBoundary();
    testDelayAcrossSeveralBlocks();
    testZeroLengthBlockStillPassesEvents();
    testSplitRoutesNoteOffToTheSameOutput();
    testImplicitMerge();
    testDryPlusTransposedCopy();
    testFeedbackLoopIsRejected();
    testUnknownNodeTypeIsReported();
    testScriptNodeInAGraph();
    testDefaultScriptWorks();
    testBrokenScriptFallsBackToPassThrough();

    testMacroSweepsItsRange();
    testInvertedRangeRunsBackwards();
    testSteppedTargetLandsOnLegalValues();
    testOneMacroDrivesSeveralParameters();
    testUnsetRangeIsTheWholeControl();
    testRenamedTargetsAreDropped();
    testATargetOutsideTheGraphIsKept();
    testTextualTargetsAreDropped();
    testMappingSurvivesABrokenScript();
    testAParameterHasOneMacro();
    testMacroDoesNotStrandHeldNotes();

    testSignalArrivesBeforeTheNoteItIsAbout();
    testSignalCablesAreCounted();
    testSignalCableCannotCloseALoop();
    testSignalPastTheBlockArrivesInALaterOne();
    testTheInletSaysWhatTheSignalIsAbout();
    testACableToAnInletThatIsNotThereIsReported();
    testSeveralSendersReachOneInlet();
    testARestingSignalHandlerKeepsItsOwnSignal();
    testASignalSaysWhoSentIt();
    testASenderWithNoNameOfItsOwnIsItsType();
    testTwoOutletsOfOneNodeAreToldApart();

    testAStoppedTransportCannotStrandAScheduledSignal();
    testANodeThatDeclaredNoOutputsTakesNoCable();
    testHiddenHostPortsAndNegativePortsAreRejected();

    return mops::test::report();
}
