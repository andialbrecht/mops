#pragma once

#include "engine/Graph.h"
#include "engine/Macros.h"
#include "engine/ScriptRegistry.h"

#include <juce_core/juce_core.h>

namespace mops::graphjson
{

/** The node catalogue as the web UI consumes it: palette entries, ports and the
    parameter descriptions the inspector renders. */
juce::var catalogToVar (const NodeRegistry& registry);

/** Where the node types came from: the script locations, what is in them, and
    anything that could not be loaded. The UI shows the user where their own scripts
    go, and says so when one of them is broken. */
juce::var scriptsToVar (const ScriptRegistry& scripts);

/** Reads a UI document into a spec the engine can compile. Layout information such as
    node positions is carried in the document but ignored here. */
bool documentToSpec (const juce::var& document, GraphSpec& spec, juce::String& error);

juce::var errorsToVar (const std::vector<GraphError>& errors);

/** The document's macro section, always exactly `numMacros` of them. A document without
    one -- every patch written before macros existed -- reads as that many empty macros
    rather than as an error, which is the whole of the compatibility story. */
std::vector<MacroDefinition> documentToMacros (const juce::var& document);

juce::var macrosToVar (const std::vector<MacroDefinition>& macros);

/** Replaces the macro section of a document, leaving everything else as it was. */
juce::var withMacros (const juce::var& document, const std::vector<MacroDefinition>& macros);

/** What the nodes of a running graph turned out to be, for the ones that are not what
    their type says. A script node builds its controls *and* its ports from the script it
    was given, so neither the inspector nor the canvas can be drawn from the catalogue
    alone -- this is how they find out what a particular node actually has. */
juce::var declaredInterfacesToVar (CompiledGraph& graph);

/** The document a fresh instance starts with: MIDI In wired straight to MIDI Out. */
juce::var makeDefaultDocument();

} // namespace mops::graphjson
