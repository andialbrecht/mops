// Tests the JSON layer between the web UI and the engine, using documents shaped
// exactly the way the editor sends them.

#include "GraphJson.h"

#include <cstdio>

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

/** The patch from the report: the played note straight through, plus a copy seven
    semitones up, both arriving at the same MIDI Out input. */
const char* const dryPlusTransposedDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",   "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "t",   "type": "transpose", "position": { "x": 340, "y": 100 }, "params": { "semitones": 7 } },
    { "id": "out", "type": "midi.out",  "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "t",   "toPort": 0 },
    { "from": "t",  "fromPort": 0, "to": "out", "toPort": 0 },
    { "from": "in", "fromPort": 0, "to": "out", "toPort": 0 }
  ]
})";

void testDocumentSurvivesTheRoundTrip()
{
    std::printf ("a UI document compiles into a working graph\n");

    const auto document = juce::JSON::parse (juce::String (dryPlusTransposedDocument));
    CHECK (document.getDynamicObject() != nullptr);

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (document, spec, error));
    CHECK (error.isEmpty());
    CHECK (spec.nodes.size() == 3);
    CHECK (spec.connections.size() == 3);

    // The parameter has to survive as a number, not as text.
    const auto& transpose = spec.nodes[1];
    CHECK (transpose.params.count ("semitones") == 1);
    CHECK (transpose.params.at ("semitones") == 7.0);
    CHECK (transpose.textParams.empty());

    auto registry = createDefaultRegistry();
    auto compiled = compileGraph (spec, registry);

    for (const auto& e : compiled.errors)
        std::printf ("  compile error: %s %s\n", e.nodeId.c_str(), e.message.c_str());

    CHECK (compiled.ok());

    if (! compiled.ok())
        return;

    compiled.graph->prepare ({ 48000.0, 512 });

    EventBuffer input, output;
    input.add (MidiEvent::noteOn (1, 60, 100, 0));

    ProcessContext context;
    context.numSamples = 512;
    context.sampleRate = 48000.0;

    compiled.graph->process (context, input, output);

    CHECK (output.size() == 2);

    bool sawOriginal = false;
    bool sawTransposed = false;

    for (const auto& event : output)
    {
        sawOriginal |= event.noteNumber() == 60;
        sawTransposed |= event.noteNumber() == 67;
    }

    CHECK (sawOriginal);
    CHECK (sawTransposed);
}

/** A script body arrives as a string and has to end up as a text parameter, while
    the knobs stay numeric. */
void testScriptParametersAreSplitByType()
{
    std::printf ("script code and knobs are told apart\n");

    const auto document = juce::JSON::parse (juce::String (R"({
      "version": 1,
      "nodes": [
        { "id": "s", "type": "script", "position": { "x": 0, "y": 0 },
          "params": { "code": "params.a = Knob()\\nfunction on.note(n) end", "a": 0.5, "b": 0 } }
      ],
      "connections": []
    })"));

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (document, spec, error));
    CHECK (spec.nodes.size() == 1);
    CHECK (spec.nodes[0].textParams.count ("code") == 1);
    CHECK (spec.nodes[0].params.count ("a") == 1);
    CHECK (spec.nodes[0].params.at ("a") == 0.5);
}

/** Booleans come across from JavaScript as true/false, not as 1/0. */
void testBooleanParametersSurvive()
{
    std::printf ("boolean parameters survive\n");

    const auto document = juce::JSON::parse (juce::String (R"({
      "version": 1,
      "nodes": [
        { "id": "f", "type": "noteFilter", "position": { "x": 0, "y": 0 },
          "params": { "low": 48, "high": 72, "invert": true, "passOthers": false } }
      ],
      "connections": []
    })"));

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (document, spec, error));
    CHECK (spec.nodes[0].params.at ("invert") == 1.0);
    CHECK (spec.nodes[0].params.at ("passOthers") == 0.0);
    CHECK (spec.nodes[0].textParams.empty());
}

void testDefaultDocumentIsValid()
{
    std::printf ("the default document compiles\n");

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (graphjson::makeDefaultDocument(), spec, error));

    auto registry = createDefaultRegistry();
    CHECK (compileGraph (spec, registry).ok());
}

void testCatalogListsEveryNodeType()
{
    std::printf ("the catalogue reaches the UI\n");

    auto registry = createDefaultRegistry();
    const auto catalog = graphjson::catalogToVar (registry);
    const auto* root = catalog.getDynamicObject();

    CHECK (root != nullptr);

    const auto types = root->getProperty ("nodeTypes");
    CHECK (types.isArray());
    CHECK (types.getArray()->size() == (int) registry.all().size());

    // The script node must publish its default source, or a new node starts empty.
    bool foundScript = false;

    for (const auto& entry : *types.getArray())
    {
        if (entry.getProperty ("type", {}).toString() != "script")
            continue;

        foundScript = true;
        const auto parameters = entry.getProperty ("parameters", {});
        CHECK (parameters.isArray());
        CHECK (parameters.getArray()->getFirst().getProperty ("defaultText", {}).toString().isNotEmpty());
    }

    CHECK (foundScript);
}

/** The library list the UI manages scripts from: one entry per script, with both names
    on it. The file name is what a rename changes; the declared one is what the palette
    writes on the node, and a script that does not compile has not declared one. */
void testTheLibraryListReachesTheUi()
{
    std::printf ("the library says what is in it, script by script\n");

    const auto scripts = createDefaultScriptRegistry();
    const auto published = graphjson::scriptsToVar (scripts);
    const auto locations = published.getProperty ("locations", {});

    CHECK (locations.isArray());
    CHECK (locations.getArray()->size() == 1);

    const auto builtin = locations.getArray()->getFirst();

    CHECK (builtin.getProperty ("id", {}).toString() == "builtin");
    CHECK (! static_cast<bool> (builtin.getProperty ("editable", {})));

    const auto members = builtin.getProperty ("scripts", {});

    CHECK (members.isArray());
    CHECK (members.getArray()->size() == (int) scripts.all().size());

    bool foundTranspose = false;

    for (const auto& entry : *members.getArray())
    {
        if (entry.getProperty ("type", {}).toString() != "transpose")
            continue;

        foundTranspose = true;
        CHECK (entry.getProperty ("name", {}).toString() == "transpose");
        CHECK (entry.getProperty ("label", {}).toString() == "Transpose");
        CHECK (entry.getProperty ("error", {}).toString().isEmpty());
    }

    CHECK (foundTranspose);
}

/** A script node's controls come from the script, so the inspector cannot be drawn
    from the catalogue alone. This is the shape the UI merges over it. */
void testScriptDeclaredParametersReachTheUi()
{
    std::printf ("a script's own controls are published per node\n");

    const char* const document = R"({
      "version": 1,
      "nodes": [
        { "id": "in",  "type": "midi.in",  "position": { "x": 0, "y": 0 }, "params": {} },
        { "id": "s",   "type": "script",   "position": { "x": 1, "y": 0 },
          "params": { "code": "params.semis = Knob(\"Transpose\").range(-24, 24).step(1)\nparams.which = Controller()\nfunction on.note(n) end" } },
        { "id": "out", "type": "midi.out", "position": { "x": 2, "y": 0 }, "params": {} }
      ],
      "connections": [
        { "from": "in", "fromPort": 0, "to": "s",   "toPort": 0 },
        { "from": "s",  "fromPort": 0, "to": "out", "toPort": 0 }
      ]
    })";

    GraphSpec spec;
    juce::String error;
    CHECK (graphjson::documentToSpec (juce::JSON::parse (juce::String (document)), spec, error));

    auto registry = createDefaultRegistry();
    auto compiled = compileGraph (spec, registry);
    CHECK (compiled.ok());

    if (! compiled.ok())
        return;

    const auto published = graphjson::declaredInterfacesToVar (*compiled.graph);
    CHECK (published.isArray());
    CHECK (published.getArray()->size() == 1);

    const auto entry = published.getArray()->getFirst();
    CHECK (entry.getProperty ("nodeId", {}).toString() == "s");

    const auto parameters = entry.getProperty ("parameters", {});
    CHECK (parameters.isArray() && parameters.getArray()->size() == 3);

    const auto knob = (*parameters.getArray())[1];
    CHECK (knob.getProperty ("id", {}).toString() == "semis");
    CHECK (knob.getProperty ("name", {}).toString() == "Transpose");
    CHECK (knob.getProperty ("type", {}).toString() == "integer");
    CHECK (static_cast<double> (knob.getProperty ("min", {})) == -24.0);

    // The Controller() type is new, and the UI needs its name to render it.
    CHECK ((*parameters.getArray())[2].getProperty ("type", {}).toString() == "cc");

    // And the ports, for the same reason: a script in the patch names its own, so the
    // canvas cannot draw this node from the catalogue either.
    CHECK (entry.getProperty ("inputs", {}).getArray()->size() == 1);
    CHECK (entry.getProperty ("outputs", {}).getArray()->size() == 1);
    CHECK (entry.getProperty ("inlets", {}).getArray()->isEmpty());
    CHECK (entry.getProperty ("outlets", {}).getArray()->isEmpty());
}

/** A script that says it has an outlet says so here, which is the only way the canvas
    can learn of it: the node type it is an instance of has none. */
void testAPatchScriptsPortsReachTheCanvas()
{
    std::printf ("a script node's own ports are published per node\n");

    const char* const document = R"({
      "version": 1,
      "nodes": [
        { "id": "s", "type": "script", "position": { "x": 0, "y": 0 },
          "params": { "code": "node.name = 'Signal Logger'\nnode.category = 'Utility'\nnode.outlets = { 'echoed' }\nfunction on.note(n) end" } }
      ],
      "connections": []
    })";

    GraphSpec spec;
    juce::String error;
    CHECK (graphjson::documentToSpec (juce::JSON::parse (juce::String (document)), spec, error));

    auto registry = createDefaultRegistry();
    auto compiled = compileGraph (spec, registry);
    CHECK (compiled.ok());

    if (! compiled.ok())
        return;

    const auto entry = graphjson::declaredInterfacesToVar (*compiled.graph).getArray()->getFirst();

    // The name goes the same way, and for the same reason: the node is not called what
    // its type is called, and only the node can say so.
    CHECK (entry.getProperty ("name", {}).toString() == "Signal Logger");
    CHECK (entry.getProperty ("category", {}).toString() == "Utility");

    const auto outlets = entry.getProperty ("outlets", {});

    CHECK (outlets.getArray()->size() == 1);
    CHECK (outlets.getArray()->getFirst().getProperty ("name", {}).toString() == "echoed");

    // The catalogue's entry for the type has none, which is what makes the line above
    // the only place the canvas can find out.
    const auto catalog = graphjson::catalogToVar (registry);

    for (const auto& type : *catalog.getDynamicObject()->getProperty ("nodeTypes").getArray())
        if (type.getProperty ("type", {}).toString() == "script")
            CHECK (type.getProperty ("outlets", {}).getArray()->isEmpty());
}

//==============================================================================
// Macros. The section is new, and every rule about reading it exists so that a patch
// written before macros did still loads.

const char* const macroDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",   "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "t",   "type": "transpose", "position": { "x": 340, "y": 200 }, "params": {} },
    { "id": "out", "type": "midi.out",  "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "t",   "toPort": 0 },
    { "from": "t",  "fromPort": 0, "to": "out", "toPort": 0 }
  ],
  "macros": [
    { "name": "Brightness", "value": 0.25, "targets": [
      { "node": "t", "param": "semitones", "min": -12, "max": 12 },
      { "node": "t", "param": "channel" }
    ] },
    { "name": "", "value": 0, "targets": [] }
  ]
})";

void testMacrosSurviveTheRoundTrip()
{
    std::printf ("a macro section survives the round trip\n");

    const auto macros = graphjson::documentToMacros (juce::JSON::parse (juce::String (macroDocument)));

    CHECK (macros.size() == numMacros);
    CHECK (macros[0].name == "Brightness");
    CHECK (macros[0].value == 0.25);
    CHECK (macros[0].targets.size() == 2);
    CHECK (macros[0].targets[0].nodeId == "t");
    CHECK (macros[0].targets[0].paramId == "semitones");
    CHECK (macros[0].targets[0].hasRange());
    CHECK (macros[0].targets[0].min == -12.0);

    // No range written down means the parameter's own, which only resolving can know.
    CHECK (! macros[0].targets[1].hasRange());

    // Out and back in again.
    auto* root = new juce::DynamicObject();
    root->setProperty ("macros", graphjson::macrosToVar (macros));

    const auto returned = graphjson::documentToMacros (juce::var (root));

    CHECK (returned.size() == numMacros);
    CHECK (returned[0].name == "Brightness");
    CHECK (returned[0].value == 0.25);
    CHECK (returned[0].targets.size() == 2);
    CHECK (returned[0].targets[0].min == -12.0);
    CHECK (! returned[0].targets[1].hasRange());
}

/** Every patch that exists today has no macro section. None of them may fail to load. */
void testADocumentWithoutMacrosLoads()
{
    std::printf ("a patch written before macros still loads\n");

    const auto macros = graphjson::documentToMacros (
        juce::JSON::parse (juce::String (dryPlusTransposedDocument)));

    CHECK (macros.size() == numMacros);

    for (const auto& macro : macros)
    {
        CHECK (macro.name.empty());
        CHECK (macro.value == 0.0);
        CHECK (macro.targets.empty());
    }

    CHECK (graphjson::documentToMacros (juce::var()).size() == numMacros);
    CHECK (graphjson::documentToMacros (graphjson::makeDefaultDocument()).size() == numMacros);
}

/** Too few and too many are both things a hand-edited or future patch can be. */
void testAMacroListOfTheWrongLength()
{
    std::printf ("a macro list of the wrong length is read anyway\n");

    juce::Array<juce::var> few;
    auto* single = new juce::DynamicObject();
    single->setProperty ("name", "Only one");
    few.add (juce::var (single));

    auto* shortRoot = new juce::DynamicObject();
    shortRoot->setProperty ("macros", few);

    const auto fromShort = graphjson::documentToMacros (juce::var (shortRoot));
    CHECK (fromShort.size() == numMacros);
    CHECK (fromShort[0].name == "Only one");
    CHECK (fromShort[numMacros - 1].name.empty());

    juce::Array<juce::var> many;

    for (int i = 0; i < 40; ++i)
    {
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("name", juce::String (i));
        many.add (juce::var (entry));
    }

    auto* longRoot = new juce::DynamicObject();
    longRoot->setProperty ("macros", many);

    const auto fromLong = graphjson::documentToMacros (juce::var (longRoot));
    CHECK (fromLong.size() == numMacros);
    CHECK (fromLong[numMacros - 1].name == juce::String (numMacros - 1).toStdString());
}

/** Reading is not resolving: a target that names something absent is carried here and
    dropped by MacroRouting, which is the one place that knows what a graph contains. */
void testUnknownTargetsAreCarriedByTheDocument()
{
    std::printf ("the document carries targets it cannot check\n");

    juce::Array<juce::var> targets;
    auto* target = new juce::DynamicObject();
    target->setProperty ("node", "gone");
    target->setProperty ("param", "semitones");
    targets.add (juce::var (target));

    auto* incomplete = new juce::DynamicObject();
    incomplete->setProperty ("node", "t");     // no param at all
    targets.add (juce::var (incomplete));

    auto* macro = new juce::DynamicObject();
    macro->setProperty ("targets", targets);

    juce::Array<juce::var> macros;
    macros.add (juce::var (macro));

    auto* root = new juce::DynamicObject();
    root->setProperty ("macros", macros);

    const auto read = graphjson::documentToMacros (juce::var (root));

    CHECK (read[0].targets.size() == 1);       // the half-written one is not a target
    CHECK (read[0].targets[0].nodeId == "gone");
}

void testWithMacrosLeavesTheRestAlone()
{
    std::printf ("writing macros back leaves the patch alone\n");

    const auto document = juce::JSON::parse (juce::String (dryPlusTransposedDocument));

    std::vector<MacroDefinition> macros (numMacros);
    macros[2].name = "Depth";
    macros[2].value = 1.0;
    macros[2].targets.push_back ({ "t", "semitones", 0, 7 });

    const auto updated = graphjson::withMacros (document, macros);

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (updated, spec, error));
    CHECK (spec.nodes.size() == 3);
    CHECK (spec.connections.size() == 3);

    const auto returned = graphjson::documentToMacros (updated);
    CHECK (returned[2].name == "Depth");
    CHECK (returned[2].targets.size() == 1);

    // And the original is untouched -- the document is cloned, not edited in place.
    CHECK (graphjson::documentToMacros (document)[2].name.empty());
}


//==============================================================================
/** A patch with a signal cable in it: the Script node has the fixed inlet and outlet
    its type gives it, so this is a document the editor can actually produce. */
const char* const signalDocument = R"({
  "version": 1,
  "nodes": [
    { "id": "in",  "type": "midi.in",  "position": { "x": 80,  "y": 200 }, "params": {} },
    { "id": "a",   "type": "script",   "position": { "x": 300, "y": 200 },
      "params": { "code": "node.outlets = { 'echoed' }\nfunction on.note(n) end" } },
    { "id": "b",   "type": "script",   "position": { "x": 460, "y": 200 },
      "params": { "code": "node.inlets = { 'cue' }\nfunction on.signal(s) end\nfunction on.note(n) end" } },
    { "id": "out", "type": "midi.out", "position": { "x": 620, "y": 200 }, "params": {} }
  ],
  "connections": [
    { "from": "in", "fromPort": 0, "to": "a",   "toPort": 0 },
    { "from": "a",  "fromPort": 0, "to": "b",   "toPort": 0 },
    { "from": "b",  "fromPort": 0, "to": "out", "toPort": 0 },
    { "from": "a",  "fromPort": 0, "to": "b",   "toPort": 0, "kind": "signal" }
  ]
})";

void testSignalCablesSurviveTheRoundTrip()
{
    std::printf ("a signal cable is read as one, and a cable without a kind is MIDI\n");

    const auto document = juce::JSON::parse (juce::String (signalDocument));

    GraphSpec spec;
    juce::String error;

    CHECK (graphjson::documentToSpec (document, spec, error));
    CHECK (spec.connections.size() == 4);

    auto midi = 0;
    auto signals = 0;

    for (const auto& connection : spec.connections)
        (connection.kind == ConnectionKind::signal ? signals : midi) += 1;

    CHECK (midi == 3);
    CHECK (signals == 1);

    auto registry = createDefaultRegistry();
    auto compiled = compileGraph (spec, registry);

    for (const auto& e : compiled.errors)
        std::printf ("  compile error: %s %s\n", e.nodeId.c_str(), e.message.c_str());

    CHECK (compiled.ok());
}

void testTheCatalogueSaysWhichSignalPortsATypeHas()
{
    std::printf ("the catalogue carries the signal ports, empty ones included\n");

    auto registry = createDefaultRegistry();
    const auto catalog = graphjson::catalogToVar (registry);
    const auto types = catalog.getDynamicObject()->getProperty ("nodeTypes");

    auto foundScript = false;

    for (const auto& entry : *types.getArray())
    {
        // Every type answers, so the editor can tell "none" from "an old plugin".
        CHECK (entry.getProperty ("inlets", {}).isArray());
        CHECK (entry.getProperty ("outlets", {}).isArray());

        if (entry.getProperty ("type", {}).toString() != "script")
            continue;

        // Including the Script node, whose type has none: a script in the patch names
        // its own, and they are published per node rather than per type.
        foundScript = true;
        CHECK (entry.getProperty ("inlets", {}).getArray()->isEmpty());
        CHECK (entry.getProperty ("outlets", {}).getArray()->isEmpty());
    }

    CHECK (foundScript);
}

} // anonymous namespace

//==============================================================================
int main()
{
    testDocumentSurvivesTheRoundTrip();
    testScriptParametersAreSplitByType();
    testBooleanParametersSurvive();
    testDefaultDocumentIsValid();
    testCatalogListsEveryNodeType();
    testTheLibraryListReachesTheUi();
    testScriptDeclaredParametersReachTheUi();

    testAPatchScriptsPortsReachTheCanvas();
    testSignalCablesSurviveTheRoundTrip();
    testTheCatalogueSaysWhichSignalPortsATypeHas();

    testMacrosSurviveTheRoundTrip();
    testADocumentWithoutMacrosLoads();
    testAMacroListOfTheWrongLength();
    testUnknownTargetsAreCarriedByTheDocument();
    testWithMacrosLeavesTheRestAlone();

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
