// The script library: where node types come from, and what the ones mops ships with
// do. Every node type is a Lua script, so this is the file that says the built-ins
// still behave like built-ins.

#include "TestSupport.h"

#include "engine/ScriptRegistry.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

using namespace mops;
using namespace mops::test;

namespace
{

//==============================================================================
/** A directory of scripts, the way a user's would look, cleaned up afterwards. */
struct TempScriptDirectory
{
    explicit TempScriptDirectory (const std::string& name)
        : path (std::filesystem::temp_directory_path() / ("mops-" + name))
    {
        std::filesystem::remove_all (path);
        std::filesystem::create_directories (path);
    }

    ~TempScriptDirectory()
    {
        std::error_code code;
        std::filesystem::remove_all (path, code);
    }

    void write (const std::string& fileName, const std::string& source) const
    {
        std::ofstream stream (path / fileName);
        stream << source;
    }

    std::string name() const { return path.string(); }

    std::filesystem::path path;
};

const ScriptEntry* entryFor (const ScriptRegistry& registry, const std::string& type)
{
    return registry.find (type);
}

//==============================================================================
void testEveryBundledScriptCompiles()
{
    std::printf ("every bundled script compiles\n");

    const auto library = createDefaultScriptRegistry();

    for (const auto& problem : library.problems())
        std::printf ("  problem: %s\n", problem.c_str());

    CHECK (library.problems().empty());
    CHECK (library.all().size() == 16);

    for (const auto& entry : library.all())
    {
        CHECK (entry.ok());
        CHECK (entry.location == "builtin");
        CHECK (! entry.editable);
        CHECK (! entry.node.name.empty());
        CHECK (! entry.node.category.empty());
        CHECK (! entry.node.description.empty());
    }

    // The two ends of a patch are the two node types that are not ordinary links.
    CHECK (entryFor (library, "midi.in")->node.role == NodeRole::source);
    CHECK (entryFor (library, "midi.out")->node.role == NodeRole::sink);

    // Ports a script declares are the ports its node type has.
    CHECK (entryFor (library, "split")->node.outputs.size() == 2);
    CHECK (entryFor (library, "merge")->node.inputs.size() == 4);
}

/** The catalogue is the library plus the one node type whose script the patch itself
    carries. Nothing in it is written in C++ any more. */
void testTheCatalogueIsTheLibrary()
{
    std::printf ("the catalogue is the script library\n");

    const auto registry = createDefaultRegistry();
    const auto* transpose = registry.find ("transpose");

    CHECK (transpose != nullptr);
    CHECK (transpose->name == "Transpose");
    CHECK (transpose->category == "Pitch");
    CHECK (transpose->scriptLocation == "builtin");
    CHECK (! transpose->editable);
    CHECK (transpose->parameters.size() == 2);
    CHECK (transpose->parameters[0].id == "semitones");

    const auto* script = registry.find ("script");

    CHECK (script != nullptr);
    CHECK (script->scriptLocation.empty());
    CHECK (script->parameters.size() == 1);
    CHECK (script->parameters[0].type == ParamType::code);
}

//==============================================================================
void testUserScriptsBecomeNodeTypes()
{
    std::printf ("a script in the user's directory is a node type\n");

    const TempScriptDirectory directory { "user-scripts" };
    directory.write ("octaver.lua", R"(
node.name     = "Octaver"
node.category = "Testing"
node.about    = "Adds an octave."

function on.note(n)
  emit.note { pitch = n.pitch + octave, dur = "gate" }
end
)");

    const auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.problems().empty());

    const auto* entry = entryFor (library, "user.octaver");

    CHECK (entry != nullptr);
    CHECK (entry->location == "user");
    CHECK (entry->editable);
    CHECK (entry->node.name == "Octaver");
    CHECK (! entry->path.empty());

    TestGraph test;
    registerScripts (test.registry, library);

    CHECK (test.build ({ { node ("in", "midi.in"), node ("o", "user.octaver"), node ("out", "midi.out") },
                         { cable ("in", "o"), cable ("o", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.errorOf ("o").empty());
    CHECK (test.output.size() == 2);
}

//==============================================================================
// Writing to the library. The user asked for a script kept in mops; the file in the
// folder is how that is stored, and every one of these is about the difference.

bool fileExists (const TempScriptDirectory& directory, const std::string& fileName)
{
    return std::filesystem::exists (directory.path / fileName);
}

std::string fileContents (const TempScriptDirectory& directory, const std::string& fileName)
{
    std::ifstream stream (directory.path / fileName, std::ios::binary);
    return std::string { std::istreambuf_iterator<char> (stream), std::istreambuf_iterator<char>() };
}

void testSavingAScriptMakesItANodeType()
{
    std::printf ("a script saved into the library is a node type\n");

    const TempScriptDirectory directory { "saving" };
    auto library = createDefaultScriptRegistry (directory.name());

    const auto saved = library.save ("user", "octaver", R"(
node.name = "Octaver"

function on.note(n)
  emit.note { pitch = n.pitch + octave, dur = "gate" }
end
)");

    CHECK (saved.ok);
    CHECK (saved.error.empty());
    CHECK (saved.type == "user.octaver");
    CHECK (saved.name == "octaver");
    CHECK (fileExists (directory, "octaver.lua"));

    // The registry read the location again, so it is a node type without anybody
    // asking for a rescan.
    const auto* entry = entryFor (library, "user.octaver");

    CHECK (entry != nullptr);
    CHECK (entry->node.name == "Octaver");
    CHECK (entry->editable);
    CHECK (library.problems().empty());

    NodeRegistry types;
    registerScripts (types, library);

    CHECK (types.find ("user.octaver") != nullptr);
}

/** Saving over a script is a thing to mean, not a thing to discover afterwards. */
void testSavingDoesNotLandOnTopOfAScriptWithoutBeingAsked()
{
    std::printf ("saving over a script is refused until it is asked for\n");

    const TempScriptDirectory directory { "overwrite" };
    auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.save ("user", "arp", "function on.note(n) end\n").ok);

    const auto refused = library.save ("user", "arp", "-- the other one\n");

    CHECK (! refused.ok);
    CHECK (refused.error.find ("already") != std::string::npos);
    CHECK (fileContents (directory, "arp.lua") == "function on.note(n) end\n");

    const auto replaced = library.save ("user", "arp", "-- the other one\n", true);

    CHECK (replaced.ok);
    CHECK (fileContents (directory, "arp.lua") == "-- the other one\n");
}

/** The name becomes a file name and a node type. Anything that could be a path instead
    is refused where it is typed rather than resolved somewhere surprising. */
void testANameHasToBeAName()
{
    std::printf ("a script name is a name, not a path\n");

    CHECK (isScriptName ("arp"));
    CHECK (isScriptName ("my-arp_2.old"));
    CHECK (! isScriptName (""));
    CHECK (! isScriptName ("../escape"));
    CHECK (! isScriptName ("folder/arp"));
    CHECK (! isScriptName (".hidden"));
    CHECK (! isScriptName ("trailing."));
    CHECK (! isScriptName ("with space"));

    const TempScriptDirectory directory { "names" };
    auto library = createDefaultScriptRegistry (directory.name());

    const auto refused = library.save ("user", "../escape", "function on.note(n) end\n");

    CHECK (! refused.ok);
    CHECK (refused.error.find ("cannot be the name") != std::string::npos);
    CHECK (std::filesystem::is_empty (directory.path));
}

/** What mops ships with is not the user's to write to, and saying so is the whole of
    the protection: the built-in location has no directory to write into anyway. */
void testTheBuiltInLibraryIsNotWrittenTo()
{
    std::printf ("the built-in library is not the user's to change\n");

    const TempScriptDirectory directory { "builtin" };
    auto library = createDefaultScriptRegistry (directory.name());

    const auto saved = library.save ("builtin", "transpose", "function on.note(n) end\n");

    CHECK (! saved.ok);
    CHECK (saved.error.find ("write to") != std::string::npos);

    const auto renamed = library.rename ("transpose", "moved");

    CHECK (! renamed.ok);
    CHECK (renamed.error.find ("part of mops") != std::string::npos);

    const auto deleted = library.remove ("transpose");

    CHECK (! deleted.ok);
    CHECK (entryFor (library, "transpose") != nullptr);
}

void testRenamingAScriptRenamesItsNodeType()
{
    std::printf ("renaming a script renames the node type it is\n");

    const TempScriptDirectory directory { "renaming" };
    auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.save ("user", "arp", "node.name = \"Arp\"\nfunction on.note(n) end\n").ok);

    const auto renamed = library.rename ("user.arp", "arpeggio");

    CHECK (renamed.ok);
    CHECK (renamed.type == "user.arpeggio");
    CHECK (entryFor (library, "user.arp") == nullptr);
    CHECK (entryFor (library, "user.arpeggio") != nullptr);
    CHECK (entryFor (library, "user.arpeggio")->node.name == "Arp");
    CHECK (! fileExists (directory, "arp.lua"));
    CHECK (fileExists (directory, "arpeggio.lua"));

    // Onto one that is already there is a refusal, not a script quietly gone.
    CHECK (library.save ("user", "other", "function on.note(n) end\n").ok);

    const auto clash = library.rename ("user.arpeggio", "other");

    CHECK (! clash.ok);
    CHECK (clash.error.find ("already") != std::string::npos);
    CHECK (fileExists (directory, "arpeggio.lua"));

    // Its own name is not a clash: nothing to do, and nothing to complain about.
    CHECK (library.rename ("user.arpeggio", "arpeggio").ok);
}

void testDeletingAScriptTakesItOutOfTheLibrary()
{
    std::printf ("deleting a script takes it out of the library\n");

    const TempScriptDirectory directory { "deleting" };
    auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.save ("user", "gone", "function on.note(n) end\n").ok);
    CHECK (library.save ("user", "kept", "function on.note(n) end\n").ok);

    const auto deleted = library.remove ("user.gone");

    CHECK (deleted.ok);
    CHECK (deleted.name == "gone");
    CHECK (! fileExists (directory, "gone.lua"));
    CHECK (entryFor (library, "user.gone") == nullptr);
    CHECK (entryFor (library, "user.kept") != nullptr);

    // Twice is a refusal rather than a second success, because the second one did not
    // do anything.
    CHECK (! library.remove ("user.gone").ok);
}

/** Code that does not compile is still the user's work, and losing it because Lua has
    an opinion about it would be worse than a node type missing from the palette. */
void testABrokenScriptIsStillSaved()
{
    std::printf ("a script that does not compile is saved, and reported\n");

    const TempScriptDirectory directory { "broken-save" };
    auto library = createDefaultScriptRegistry (directory.name());

    const auto saved = library.save ("user", "wip", "function on.note(n) -- unfinished\n");

    CHECK (saved.ok);
    CHECK (fileExists (directory, "wip.lua"));
    CHECK (library.problems().size() == 1);
    CHECK (library.problems()[0].find ("wip") != std::string::npos);
    CHECK (! entryFor (library, "user.wip")->ok());
}

//==============================================================================
/** A user's script cannot take a built-in's place by being called the same thing:
    every location but the built-in one carries a prefix. */
void testUserScriptsDoNotShadowBuiltIns()
{
    std::printf ("a user script does not shadow a built-in\n");

    const TempScriptDirectory directory { "shadowing" };
    directory.write ("transpose.lua", "function on.note(n) n.pitch = 0 end\n");

    const auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.problems().empty());
    CHECK (entryFor (library, "user.transpose") != nullptr);
    CHECK (entryFor (library, "transpose")->location == "builtin");
}

void testABrokenScriptIsReportedAndNotRegistered()
{
    std::printf ("a broken script is reported, and is not a node type\n");

    const TempScriptDirectory directory { "broken" };
    directory.write ("wrong.lua", "this is not lua\n");
    directory.write ("fine.lua", "function on.note(n) end\n");

    const auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.problems().size() == 1);
    CHECK (library.problems()[0].find ("wrong") != std::string::npos);
    CHECK (! entryFor (library, "user.wrong")->ok());

    NodeRegistry registry;
    registerScripts (registry, library);

    CHECK (registry.find ("user.wrong") == nullptr);
    CHECK (registry.find ("user.fine") != nullptr);

    // The rest of the library is unharmed by one bad script.
    CHECK (registry.find ("transpose") != nullptr);
}

/** The ports of a node type come from the script. A patch cannot change them, which is
    why the node type whose script the patch carries is not allowed to describe any. */
void testPortsComeFromTheScript()
{
    std::printf ("a script declares the ports of its node type\n");

    const TempScriptDirectory directory { "ports" };
    directory.write ("fork.lua", R"(
node.name    = "Fork"
node.outputs = { "even", "odd" }

function on.note(n)
  n.port = n.pitch % 2
end
)");

    const auto library = createDefaultScriptRegistry (directory.name());

    TestGraph test;
    registerScripts (test.registry, library);

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("f", "user.fork"),
                           node ("t", "transpose", { { "semitones", 12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "f"), cable ("f", "t", 1, 0), cable ("t", "out") } }));

    // Only the odd note leaves by the second output, and its note-off follows it.
    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.input.add (MidiEvent::noteOn (1, 61, 100, 1));
    test.run();

    CHECK (test.errorOf ("f").empty());
    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 73);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.input.add (MidiEvent::noteOff (1, 61, 0, 1));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isNoteOff());
    CHECK (test.output[0].noteNumber() == 73);
}

/** A script in the patch describes its ports the way a script in the library does. What
    it cannot be is one of the two ends of the patch: which node that is belongs to the
    palette, not to an instance. */
void testAPatchScriptDescribesItsOwnPorts()
{
    std::printf ("a script in the patch describes its own ports\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {}, { { "code", "node.outputs = { \"even\", \"odd\" }\n"
                                                                "function on.note(n) n.port = n.pitch % 2 end" } }),
                           node ("t", "transpose", { { "semitones", 12 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "t", 1, 0), cable ("t", "out") } }));

    CHECK (test.errorOf ("s").empty());

    // Only the odd note leaves by the second output, which the patch's own script named.
    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.input.add (MidiEvent::noteOn (1, 61, 100, 1));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 73);
}

void testAPatchScriptCannotBeAnEndOfThePatch()
{
    std::printf ("a script in the patch cannot be a source or a sink\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "script", {}, { { "code", "node.role = \"source\"\n"
                                                                "function on.note(n) end" } }),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "out") } }));

    CHECK (test.errorOf ("s").find ("two ends of a patch") != std::string::npos);
}

/** The cable is drawn against the ports the script named, so losing one is a compile
    error -- and when the script is what broke, the error says so rather than blaming a
    cable nobody touched. */
void testABrokenPatchScriptReportsItselfRatherThanItsCables()
{
    std::printf ("a broken script is what the error names, not the cable that lost its port\n");

    TestGraph working;
    CHECK (working.build ({ { node ("in", "midi.in"),
                              node ("s", "script", {}, { { "code", "node.outlets = { \"out\" }\n"
                                                                   "function on.note(n) emit.signal { outlet = \"out\" } end" } }),
                              node ("v", "value"),
                              node ("out", "midi.out") },
                            { cable ("in", "s"), cable ("s", "out") } }));

    GraphSpec broken { { node ("in", "midi.in"),
                         node ("s", "script", {}, { { "code", "node.outlets = { \"out\" }\n"
                                                              "this is not lua" } }),
                         node ("b", "through"),
                         node ("out", "midi.out") },
                       { cable ("in", "s"), cable ("s", "out"), signalCable ("s", "b") } };

    auto result = compileGraph (broken, working.registry);

    CHECK (! result.ok());
    CHECK (! result.errors.empty());
    CHECK (result.errors.front().nodeId == "s");
    CHECK (result.errors.front().message.find ("outlet") == std::string::npos);
}

//==============================================================================
// What the built-in nodes do. EngineTests covers transpose, the note filter, the
// delay and the split; these are the rest.

void testMidiInFiltersByChannel()
{
    std::printf ("MIDI In filters by channel, note-offs included\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in", { { "channel", 2 } }), node ("out", "midi.out") },
                         { cable ("in", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.input.add (MidiEvent::noteOn (2, 64, 100, 1));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 2);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.input.add (MidiEvent::noteOff (2, 64, 0, 1));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 2);
}

void testVelocityModes()
{
    std::printf ("velocity scales, fixes and curves\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("v", "velocity", { { "mode", 0 }, { "amount", 0.5 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "v"), cable ("v", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].velocity() == 50);

    // Fixed: every note leaves at the same velocity, whatever it came in at.
    test.graph->findNode ("v")->parameters.setById ("mode", 1);
    test.graph->findNode ("v")->parameters.setById ("amount", 1.0);

    test.input.clear();
    test.input.add (MidiEvent::noteOn (1, 62, 20, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].velocity() == 127);

    // ...and the floor is never zero, because a note-on with velocity 0 is a note-off.
    test.graph->findNode ("v")->parameters.setById ("amount", 0.0);

    test.input.clear();
    test.input.add (MidiEvent::noteOn (1, 64, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isNoteOn());
}

void testVelocityToCC()
{
    std::printf ("velocity to CC arrives before its note\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("v", "velocityToCC", { { "cc", 11 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "v"), cable ("v", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 77, 0));
    test.run();

    CHECK (test.output.size() == 2);
    CHECK (test.output[0].isCC());
    CHECK (test.output[0].ccNumber() == 11);
    CHECK (test.output[0].ccValue() == 77);
    CHECK (test.output[1].isNoteOn());
}

void testChannelSetFollowsHeldNotes()
{
    std::printf ("the channel node moves a note and its note-off together\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("c", "channel", { { "mode", 1 }, { "channel", 5 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "c"), cable ("c", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 5);

    // The knob moves under the held note; its note-off still follows the note-on.
    test.graph->findNode ("c")->parameters.setById ("channel", 9);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 5);
}

void testMergeInterleavesItsInputs()
{
    std::printf ("merge puts its inputs back in time order\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("early", "transpose", { { "semitones", 1 } }),
                           node ("late", "transpose", { { "semitones", 2 } }),
                           node ("m", "merge"),
                           node ("out", "midi.out") },
                         { cable ("in", "early"), cable ("in", "late"),
                           cable ("early", "m", 0, 0), cable ("late", "m", 0, 1),
                           cable ("m", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 100));
    test.input.add (MidiEvent::noteOn (1, 62, 100, 0));
    test.run();

    CHECK (test.output.size() == 4);
    CHECK (test.output[0].sampleOffset == 0);
    CHECK (test.output[3].sampleOffset == 100);
}

/** Two paths carrying the same note into one node used to leave one of them sounding:
    the second note-on overwrote the first, and the second note-off found nothing. */
void testIdenticalNotesFromTwoPathsBothEnd()
{
    std::printf ("the same note down twice ends twice\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("a", "through"),
                           node ("b", "through"),
                           node ("out", "midi.out") },
                         { cable ("in", "a"), cable ("in", "b"),
                           cable ("a", "out"), cable ("b", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 2);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 2);
    CHECK (test.output[0].isNoteOff());
    CHECK (test.output[1].isNoteOff());
}

void testProbabilityIsRepeatable()
{
    std::printf ("the same seed plays the same performance\n");

    const auto play = [] (int seed)
    {
        TestGraph test;
        CHECK (test.build ({ { node ("in", "midi.in"),
                               node ("p", "probability", { { "chance", 0.5 }, { "seed", (double) seed } }),
                               node ("out", "midi.out") },
                             { cable ("in", "p"), cable ("p", "out") } }));

        std::string played;

        for (int note = 0; note < 32; ++note)
        {
            test.input.clear();
            test.input.add (MidiEvent::noteOn (1, 60 + note % 12, 100, 0));
            test.run();
            played += test.output.isEmpty() ? '.' : 'x';
        }

        return played;
    };

    const auto first = play (7);

    CHECK (first == play (7));
    CHECK (first != play (8));

    // A coin toss with a chance of a half does not come up the same way 32 times.
    CHECK (first.find ('x') != std::string::npos);
    CHECK (first.find ('.') != std::string::npos);
}

void testSplitCopiesOtherEventsToBothOutputs()
{
    std::printf ("split sends what has no pitch wherever it is told\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("s", "split", { { "point", 60 }, { "others", 0 } }),
                           node ("low", "through"),
                           node ("high", "through"),
                           node ("out", "midi.out") },
                         { cable ("in", "s"), cable ("s", "low", 0, 0), cable ("s", "high", 1, 0),
                           cable ("low", "out"), cable ("high", "out") } }));

    test.input.add (MidiEvent::controlChange (1, 11, 64, 0));
    test.run();

    CHECK (test.output.size() == 2);

    // "High only": one copy, and it leaves by the second output.
    test.graph->findNode ("s")->parameters.setById ("others", 2);

    test.input.clear();
    test.input.add (MidiEvent::controlChange (1, 11, 65, 0));
    test.run();

    CHECK (test.output.size() == 1);
}

/** An echo is another note-on at the same pitch, waiting its turn. The engine drops a
    parked note-on whose note-off arrives first -- and used to find the echo when it went
    looking, which swallowed the dry note-off and left the note sounding for good. */
void testDelayEchoesDoNotSwallowTheNoteOff()
{
    std::printf ("a delayed echo leaves the dry note's ending alone\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0 },   // milliseconds
                                                 { "timeMs", 20 },    // 960 samples at 48k
                                                 { "repeats", 2 },
                                                 { "feedback", 1.0 },
                                                 { "dry", 1 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.input.add (MidiEvent::noteOff (1, 60, 0, 100));

    auto starts = 0;
    auto ends = 0;

    for (auto block = 0; block < 12; ++block)
    {
        test.run();
        test.input.clear();

        for (const auto& event : test.output)
            (event.isNoteOn() ? starts : ends) += 1;
    }

    CHECK (starts == 3);
    CHECK (ends == starts);
}

void testHumanizeKeepsNoteLengths()
{
    std::printf ("humanize pushes a note late and its release with it\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("h", "humanize", { { "velocity", 0.0 }, { "timing", 5.0 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "h"), cable ("h", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    const auto pushed = test.output[0].sampleOffset;
    CHECK (pushed >= 0);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 100));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].sampleOffset == 100 + pushed);
}

/** A note-off nobody has a note-on for -- an all-notes-off sweep, or a key that was
    already down when the graph was built -- has to reach the host. Every node is a
    script now, and a script that swallowed those would strand notes in the instrument
    downstream. */
void testUnknownNoteOffsPassThrough()
{
    std::printf ("a note-off for a note nobody saw still gets out\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"), node ("t", "through"), node ("out", "midi.out") },
                         { cable ("in", "t"), cable ("t", "out") } }));

    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].isNoteOff());
    CHECK (test.output[0].noteNumber() == 60);

    // A note the node dropped on the way in is the other case, and still swallowed.
    TestGraph filtered;
    CHECK (filtered.build ({ { node ("in", "midi.in", { { "channel", 2 } }), node ("out", "midi.out") },
                             { cable ("in", "out") } }));

    filtered.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    filtered.run();
    CHECK (filtered.output.size() == 0);

    filtered.input.clear();
    filtered.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    filtered.run();
    CHECK (filtered.output.size() == 0);
}

/** Pushing a note-on into the future and its release with it is what Humanize does.
    The engine drops a parked note-on whose note-off would beat it out of the node --
    it has to compare the two times, or every note shorter than the spread vanishes. */
void testHumanizeKeepsShortNotes()
{
    std::printf ("a note shorter than the timing spread survives it\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("h", "humanize", { { "velocity", 0.0 }, { "timing", 100.0 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "h"), cable ("h", "out") } }));

    auto starts = 0;
    auto ends = 0;

    for (auto note = 0; note < 8; ++note)
    {
        // Down and up inside the same block: a staccato note, ten samples long.
        test.input.clear();
        test.input.add (MidiEvent::noteOn (1, 60 + note, 100, 0));
        test.input.add (MidiEvent::noteOff (1, 60 + note, 0, 10));
        test.run();

        for (const auto& event : test.output)
            (event.isNoteOn() ? starts : ends) += 1;
    }

    for (auto block = 0; block < 24; ++block)
    {
        test.input.clear();
        test.run();

        for (const auto& event : test.output)
            (event.isNoteOn() ? starts : ends) += 1;
    }

    CHECK (starts == 8);
    CHECK (ends == 8);
}

void testDelayHandlesTheSameNoteTwice()
{
    std::printf ("the same note delayed twice ends as often as it starts\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0 }, { "timeMs", 20 },
                                                 { "repeats", 2 }, { "feedback", 1.0 },
                                                 { "dry", 1 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    // Two identical note-ons -- what two paths of a patch feeding one node look like.
    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.input.add (MidiEvent::noteOn (1, 60, 100, 1));
    test.input.add (MidiEvent::noteOff (1, 60, 0, 200));
    test.input.add (MidiEvent::noteOff (1, 60, 0, 201));

    auto starts = 0;
    auto ends = 0;

    for (auto block = 0; block < 16; ++block)
    {
        test.run();
        test.input.clear();

        for (const auto& event : test.output)
            (event.isNoteOn() ? starts : ends) += 1;
    }

    CHECK (starts == 6);
    CHECK (ends == starts);
}

/** The knobs may move while a note is held. The endings have to follow the spacing the
    repeats were sent with, or they arrive before their own beginnings. */
void testDelayEndsFollowTheSpacingTheyWereSentWith()
{
    std::printf ("shortening the delay under a held note ends every repeat\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0 }, { "timeMs", 200 },
                                                 { "repeats", 2 }, { "feedback", 1.0 },
                                                 { "dry", 1 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    auto starts = 0;
    auto ends = 0;
    auto endedBeforeItStarted = false;

    const auto collect = [&]
    {
        for (const auto& event : test.output)
        {
            if (event.isNoteOn())
            {
                ++starts;
            }
            else
            {
                ++ends;

                // One pitch, one channel: more endings than beginnings, at any point,
                // means one of them arrived before the note it belongs to.
                endedBeforeItStarted = endedBeforeItStarted || ends > starts;
            }
        }
    };

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();
    collect();

    // The knob moves a long way down while the note is held and its repeats are parked.
    test.graph->findNode ("d")->parameters.setById ("timeMs", 20);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));

    for (auto block = 0; block < 80; ++block)
    {
        test.run();
        test.input.clear();
        collect();
    }

    CHECK (starts == 3);
    CHECK (ends == starts);
    CHECK (! endedBeforeItStarted);
}

/** Counting note-ons keeps the note-offs balanced; remembering where each of them went
    is what puts them in the right place. Two identical notes routed differently is the
    case that tells the two apart. */
void testIdenticalNotesKeepTheirOwnRoutes()
{
    std::printf ("two identical notes routed apart are released apart\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("c", "channel", { { "mode", 1 }, { "channel", 5 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "c"), cable ("c", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 5);

    // The knob moves between the two note-ons, so the second one goes elsewhere.
    test.graph->findNode ("c")->parameters.setById ("channel", 9);

    test.input.clear();
    test.input.add (MidiEvent::noteOn (1, 60, 100, 0));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].channel() == 9);

    test.input.clear();
    test.input.add (MidiEvent::noteOff (1, 60, 0, 0));
    test.input.add (MidiEvent::noteOff (1, 60, 0, 1));
    test.run();

    CHECK (test.output.size() == 2);

    auto endedOn5 = false;
    auto endedOn9 = false;

    for (const auto& event : test.output)
    {
        endedOn5 = endedOn5 || (event.isNoteOff() && event.channel() == 5);
        endedOn9 = endedOn9 || (event.isNoteOff() && event.channel() == 9);
    }

    CHECK (endedOn5);
    CHECK (endedOn9);
}

//==============================================================================
void testTheHostEndOfAPatchHasNoPortsOfItsOwn()
{
    std::printf ("a source or a sink cannot declare ports on the host's side\n");

    const TempScriptDirectory directory { "roles" };
    directory.write ("silent.lua", "node.role = \"sink\"\nfunction on.note(n) end\n");
    directory.write ("shouting.lua", "node.role = \"source\"\nnode.inputs = { \"in\" }\n"
                                     "function on.note(n) end\n");
    directory.write ("quiet.lua", "node.role = \"sink\"\nnode.outputs = { \"out\" }\n"
                                  "function on.note(n) end\n");

    const auto library = createDefaultScriptRegistry (directory.name());

    // A sink that says nothing about its ports has none, rather than one nobody hears.
    const auto* sink = entryFor (library, "user.silent");
    CHECK (sink->ok());
    CHECK (sink->node.outputs.empty());
    CHECK (sink->node.inputs.size() == 1);

    CHECK (! entryFor (library, "user.shouting")->ok());
    CHECK (! entryFor (library, "user.quiet")->ok());
    CHECK (entryFor (library, "user.quiet")->node.error.find ("sink") != std::string::npos);
}

void testPortNamesHaveToBeNames()
{
    std::printf ("a port is named, not whatever a script happened to put in the list\n");

    const TempScriptDirectory directory { "port-names" };
    directory.write ("odd.lua", "node.outputs = { \"a\", {} }\nfunction on.note(n) end\n");

    const auto library = createDefaultScriptRegistry (directory.name());
    const auto* entry = entryFor (library, "user.odd");

    CHECK (! entry->ok());
    CHECK (entry->node.error.find ("port names") != std::string::npos);
}

void testAnEmptyScriptIsAComplaintAboutTheScript()
{
    std::printf ("an empty script is empty, not unreadable\n");

    const TempScriptDirectory directory { "empty" };
    directory.write ("nothing.lua", "");

    const auto library = createDefaultScriptRegistry (directory.name());

    CHECK (library.problems().size() == 1);
    CHECK (library.problems()[0].find ("could not be read") == std::string::npos);
    CHECK (! entryFor (library, "user.nothing")->ok());
}

/** A seed knob goes 1, 2, 3, and every one of those has to be its own performance --
    which is a question about how the seed reaches the generator, not about the
    generator. */
void testNeighbouringSeedsSoundDifferent()
{
    std::printf ("neighbouring seeds are different performances\n");

    const auto play = [] (int seed)
    {
        TestGraph test;
        CHECK (test.build ({ { node ("in", "midi.in"),
                               node ("p", "probability", { { "chance", 0.5 }, { "seed", (double) seed } }),
                               node ("out", "midi.out") },
                             { cable ("in", "p"), cable ("p", "out") } }));

        std::string played;

        for (int note = 0; note < 16; ++note)
        {
            test.input.clear();
            test.input.add (MidiEvent::noteOn (1, 60 + note % 12, 100, 0));
            test.run();
            played += test.output.isEmpty() ? '.' : 'x';
        }

        return played;
    };

    CHECK (play (2) != play (3));
    CHECK (play (4) != play (5));

    // The first note of every seed used to be the same one, because the first draw of
    // an unmixed small seed is zero.
    CHECK (play (2)[0] != play (7)[0] || play (2)[0] != play (11)[0]);
}


/** The Value node is what patch-wide numbers are made of: a knob, an outlet, and a
    cable to everyone who needs it. A macro drives the knob like any other. */
void testTheValueNodeSendsItsKnobToWhoeverIsCabledToIt()
{
    std::printf ("the Value node announces its knob, and again when it moves\n");

    TestGraph test;
    test.addType ("listening", R"(
node.inlets = { "cue" }

local heard = 0

function on.signal(s) heard = s.value end
function on.note(n) n.pitch = 60 + heard end
)");

    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("v", "value"),
                           node ("b", "listening"),
                           node ("out", "midi.out") },
                         { cable ("in", "b"), cable ("b", "out"), signalCable ("v", "b") } }));

    // The knob is 0…1, like the macro that would be driving it; what the ends mean is
    // the node's own, so this one says an octave at the top and none at the bottom.
    auto* value = test.graph->findNode ("v");
    value->parameters.setById ("to", 24);
    value->parameters.setById ("value", 0.5);

    // Fires once after compile, so a listener knows where the knob stands without
    // waiting for somebody to move it.
    test.input.add (MidiEvent::noteOn (1, 48, 100));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 72);

    // And again when it moves: a knob nobody touches says nothing more.
    value->parameters.setById ("value", 0.25);

    test.input.clear();
    test.input.add (MidiEvent::noteOn (1, 48, 100));
    test.run();

    CHECK (test.output.size() == 1);
    CHECK (test.output[0].noteNumber() == 66);
}

//==============================================================================
/** A performance laid out in beats, and a node at the far end of Listen's outlets that
    writes down what it was told. The blocks are small and divide a beat exactly, so a
    note placed on an eighth lands on it. */
struct Performance
{
    static constexpr int blockSize = 480;
    static constexpr double samplesPerBeat = 24000.0;     // 120 bpm at 48 kHz

    struct Timed
    {
        double beat;
        MidiEvent event;
    };

    explicit Performance (TestGraph& graph) : test (graph)
    {
        test.addType ("probe", R"(
node.inputs  = {}
node.outputs = {}
node.inlets  = { "held", "pace", "density", "level", "playing" }

function on.signal(s) log(s.inlet, string.format("%.3f", s.value)) end
)");
    }

    bool build()
    {
        return test.build ({ { node ("in", "midi.in"),
                               node ("listen", "listen"),
                               node ("probe", "probe"),
                               node ("out", "midi.out") },
                             { cable ("in", "listen"), cable ("listen", "out"),
                               signalCable ("listen", "probe", 0, 0),
                               signalCable ("listen", "probe", 1, 1),
                               signalCable ("listen", "probe", 2, 2),
                               signalCable ("listen", "probe", 3, 3),
                               signalCable ("listen", "probe", 4, 4) } });
    }

    /** Runs the patch up to a position, each event landing in the block it falls in. */
    void playUntil (double beat, std::vector<Timed> events = {})
    {
        const auto end = static_cast<int64_t> (beat * samplesPerBeat);

        while (sample < end)
        {
            test.input.clear();

            for (const auto& timed : events)
            {
                const auto at = static_cast<int64_t> (timed.beat * samplesPerBeat);

                if (at >= sample && at < sample + blockSize)
                {
                    auto event = timed.event;
                    event.sampleOffset = static_cast<int32_t> (at - sample);
                    test.input.add (event);
                }
            }

            test.run (blockSize);
            sample += blockSize;

            for (const auto& line : test.logsOf ("probe"))
            {
                const auto space = line.find (' ');
                const auto outlet = line.substr (0, space);

                heard[outlet] = std::stod (line.substr (space + 1));
                ++said[outlet];
            }
        }
    }

    TestGraph& test;
    int64_t sample = 0;
    std::map<std::string, double> heard;
    std::map<std::string, int> said;
};

bool near (double a, double b, double within = 0.06)
{
    return std::abs (a - b) <= within;
}

/** Held means what the keyboard and the pedal are holding, not what was pressed last. */
void testListenCountsWhatIsHeld()
{
    std::printf ("Listen counts the notes held, the pedal's included\n");

    TestGraph test;
    Performance play (test);
    CHECK (play.build());

    play.playUntil (1.0, { { 0.0, MidiEvent::noteOn (1, 60, 100) },
                           { 0.0, MidiEvent::noteOn (1, 64, 100) },
                           { 0.0, MidiEvent::noteOn (2, 67, 100) } });
    CHECK (play.heard["held"] == 3);

    play.playUntil (2.0, { { 1.0, MidiEvent::noteOff (1, 60) } });
    CHECK (play.heard["held"] == 2);

    // Under the pedal a released key is still sounding, and only on its own channel.
    play.playUntil (3.0, { { 2.0, MidiEvent::controlChange (1, 64, 127) },
                           { 2.5, MidiEvent::noteOff (1, 64) },
                           { 2.5, MidiEvent::noteOff (2, 67) } });
    CHECK (play.heard["held"] == 1);

    play.playUntil (4.0, { { 3.5, MidiEvent::controlChange (1, 64, 0) } });
    CHECK (play.heard["held"] == 0);

    // A second note-on for a key that is down is not a second key.
    play.playUntil (5.0, { { 4.0, MidiEvent::noteOn (1, 60, 100) },
                           { 4.5, MidiEvent::noteOn (1, 60, 90) } });
    CHECK (play.heard["held"] == 1);

    play.playUntil (6.0, { { 5.0, MidiEvent::controlChange (1, 123, 0) } });
    CHECK (play.heard["held"] == 0);
}

/** Pace is attacks, density is notes: the same eighths played as chords of three are
    as fast and three times as dense. And both have to fall when the player stops. */
void testListenHearsPaceAndDensity()
{
    std::printf ("Listen hears pace and density, and hears the player stop\n");

    TestGraph test;
    Performance play (test);
    CHECK (play.build());

    std::vector<Performance::Timed> eighths;

    for (int i = 0; i < 16; ++i)
    {
        const auto beat = i * 0.5;

        for (int pitch : { 60, 64, 67 })
        {
            eighths.push_back ({ beat, MidiEvent::noteOn (1, pitch, 100) });
            eighths.push_back ({ beat + 0.25, MidiEvent::noteOff (1, pitch) });
        }
    }

    play.playUntil (7.9, eighths);

    CHECK (play.heard["playing"] == 1);
    CHECK (near (play.heard["pace"], 2.0));
    CHECK (near (play.heard["density"], 6.0));
    CHECK (play.heard["level"] > 90 && play.heard["level"] <= 100);

    // Quiet since 7.5: two beats on, the gap so far is the least the next one can be.
    play.playUntil (9.5);
    CHECK (play.heard["playing"] == 1);
    CHECK (near (play.heard["pace"], 0.5, 0.1));

    // And past the Silence knob the phrase is over, and nothing is being played.
    play.playUntil (16.0);
    CHECK (play.heard["playing"] == 0);
    CHECK (play.heard["pace"] == 0);
    CHECK (play.heard["density"] == 0);

    // An outlet speaks when it has something new to say, not on every tick of the clock.
    const auto held = play.said["held"];
    play.playUntil (24.0);
    CHECK (play.said["held"] == held);
}

/** Listen is a tap: whatever it hears goes on exactly as it came. */
void testListenPassesEverythingThrough()
{
    std::printf ("Listen passes MIDI through untouched\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"), node ("listen", "listen"), node ("out", "midi.out") },
                         { cable ("in", "listen"), cable ("listen", "out") } }));

    test.input.add (MidiEvent::noteOn (3, 60, 100, 10));
    test.input.add (MidiEvent::controlChange (3, 64, 127, 20));
    test.input.add (MidiEvent::controlChange (3, 1, 42, 30));
    test.input.add (MidiEvent::noteOff (3, 60, 0, 40));
    test.run();

    CHECK (test.output.size() == 4);

    for (size_t i = 0; i < test.output.size() && i < 4; ++i)
    {
        CHECK (test.output[i].status == test.input[i].status);
        CHECK (test.output[i].data1 == test.input[i].data1);
        CHECK (test.output[i].data2 == test.input[i].data2);
        CHECK (test.output[i].sampleOffset == test.input[i].sampleOffset);
    }
}

/** Range is where somebody decides what counts as busy. */
void testRangeMapsASignalOntoZeroToOne()
{
    std::printf ("Range maps a signal onto 0…1, clamped, and upside down on request\n");

    TestGraph test;
    test.addType ("probe", R"(
node.inputs  = {}
node.outputs = {}
node.inlets  = { "in" }

function on.signal(s) log(string.format("%.3f", s.value)) end
)");

    CHECK (test.build ({ { node ("v", "value", { { "to", 10 }, { "value", 0.3 } }),
                           node ("r", "range", { { "low", 0 }, { "high", 4 } }),
                           node ("probe", "probe") },
                         { signalCable ("v", "r"), signalCable ("r", "probe") } }));

    const auto last = [&test]
    {
        const auto logs = test.logsOf ("probe");
        return logs.empty() ? -1.0 : std::stod (logs.back());
    };

    test.run();
    CHECK (near (last(), 0.75, 0.001));

    // Past the end it stays at the end.
    auto* value = test.graph->findNode ("v");
    value->parameters.setById ("value", 0.8);
    test.run();
    CHECK (near (last(), 1.0, 0.001));

    // Moving an end says the last number again, in its new meaning.
    auto* range = test.graph->findNode ("r");
    range->parameters.setById ("high", 16);
    test.run();
    CHECK (near (last(), 0.5, 0.001));

    // Low above high turns it over.
    range->parameters.setById ("low", 16);
    range->parameters.setById ("high", 0);
    test.run();
    CHECK (near (last(), 0.5, 0.001));

    value->parameters.setById ("value", 0.4);
    test.run();
    CHECK (near (last(), 0.75, 0.001));
}

void testCaseInsensitiveClashesAndWindowsReservedNames()
{
    std::printf ("case-insensitive clashes and reserved Windows names are refused\n");

    CHECK (! isScriptName ("CON"));
    CHECK (! isScriptName ("nul"));
    CHECK (! isScriptName ("com1"));
    CHECK (! isScriptName ("LPT9.extra"));
    CHECK (isScriptName ("console"));

    const auto folder = std::filesystem::temp_directory_path() / "mops_test_case_clash";
    std::error_code ec;
    std::filesystem::remove_all (folder, ec);
    std::filesystem::create_directories (folder, ec);

    ScriptRegistry library;
    library.add ({ "user", "Yours", folder.string(), "user.", true });
    library.reload();

    CHECK (library.save ("user", "myEcho", "on.other = pass", false).ok);

    // A case-variant name clashes even on case-sensitive filesystems so patches travel cleanly.
    const auto clash = library.save ("user", "MyEcho", "on.other = pass", false);
    CHECK (! clash.ok);
    CHECK (clash.clash);

    // Overwriting a case-variant clash keeps the existing file name and node type rather
    // than creating a second file on Linux or silently renaming the type on APFS/NTFS.
    const auto replaced = library.save ("user", "MyEcho", "node.name = 'Updated'\non.other = pass", true);
    CHECK (replaced.ok);
    CHECK (replaced.name == "myEcho");
    CHECK (replaced.type == "user.myEcho");
    CHECK (library.all().size() == 1);
    CHECK (library.find ("user.myEcho") != nullptr && library.find ("user.myEcho")->node.name == "Updated");

    std::filesystem::remove_all (folder, ec);
}

void testDelayResetClearsHeldRepeats()
{
    std::printf ("delay clears its held repeat counts on reset\n");

    TestGraph test;
    CHECK (test.build ({ { node ("in", "midi.in"),
                           node ("d", "delay", { { "timeMode", 0.0 }, { "timeMs", 20.0 },
                                                 { "repeats", 3.0 }, { "feedback", 0.8 }, { "dry", 1.0 } }),
                           node ("out", "midi.out") },
                         { cable ("in", "d"), cable ("d", "out") } }));

    test.input.add (MidiEvent::noteOn (1, 60, 100));
    test.run (512);
    test.input.clear();

    // Transport stop / reset drops parked repeats; releasing the key afterwards must not
    // emit phantom delayed note-offs for repeats that were cancelled.
    test.graph->reset();
    test.input.add (MidiEvent::noteOff (1, 60, 0));
    test.run (512);
    test.input.clear();

    auto delayedNoteOffs = 0;

    for (int block = 0; block < 12; ++block)
    {
        test.run (512);

        for (const auto& e : test.output)
            if (e.isNoteOff())
                ++delayedNoteOffs;
    }

    CHECK (delayedNoteOffs == 0);
}

} // anonymous namespace

//==============================================================================
int main()
{
    testEveryBundledScriptCompiles();
    testTheCatalogueIsTheLibrary();
    testUserScriptsBecomeNodeTypes();
    testUserScriptsDoNotShadowBuiltIns();
    testSavingAScriptMakesItANodeType();
    testSavingDoesNotLandOnTopOfAScriptWithoutBeingAsked();
    testANameHasToBeAName();
    testTheBuiltInLibraryIsNotWrittenTo();
    testRenamingAScriptRenamesItsNodeType();
    testDeletingAScriptTakesItOutOfTheLibrary();
    testABrokenScriptIsStillSaved();
    testABrokenScriptIsReportedAndNotRegistered();
    testPortsComeFromTheScript();
    testAPatchScriptDescribesItsOwnPorts();
    testAPatchScriptCannotBeAnEndOfThePatch();
    testABrokenPatchScriptReportsItselfRatherThanItsCables();

    testMidiInFiltersByChannel();
    testVelocityModes();
    testVelocityToCC();
    testChannelSetFollowsHeldNotes();
    testMergeInterleavesItsInputs();
    testIdenticalNotesFromTwoPathsBothEnd();
    testProbabilityIsRepeatable();
    testSplitCopiesOtherEventsToBothOutputs();
    testDelayEchoesDoNotSwallowTheNoteOff();
    testHumanizeKeepsNoteLengths();

    testUnknownNoteOffsPassThrough();
    testHumanizeKeepsShortNotes();
    testDelayHandlesTheSameNoteTwice();
    testDelayEndsFollowTheSpacingTheyWereSentWith();
    testIdenticalNotesKeepTheirOwnRoutes();
    testTheHostEndOfAPatchHasNoPortsOfItsOwn();
    testPortNamesHaveToBeNames();
    testAnEmptyScriptIsAComplaintAboutTheScript();
    testNeighbouringSeedsSoundDifferent();

    testTheValueNodeSendsItsKnobToWhoeverIsCabledToIt();
    testListenCountsWhatIsHeld();
    testListenHearsPaceAndDensity();
    testListenPassesEverythingThrough();
    testRangeMapsASignalOntoZeroToOne();
    testCaseInsensitiveClashesAndWindowsReservedNames();
    testDelayResetClearsHeldRepeats();

    return mops::test::report();
}
