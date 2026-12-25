#pragma once

// Shared between the engine tests and the script API tests. No framework on purpose:
// the engine has no JUCE dependency and this keeps it that way, while still being
// runnable with ctest.

#include "engine/Graph.h"
#include "engine/ScriptNode.h"
#include "engine/ScriptRegistry.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace mops::test
{

inline int failures = 0;
inline int checks = 0;

inline void check (bool condition, const std::string& what, const char* file, int line)
{
    ++checks;

    if (! condition)
    {
        ++failures;
        std::printf ("  FAILED: %s\n    at %s:%d\n", what.c_str(), file, line);
    }
}

inline int report()
{
    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

#define CHECK(cond) mops::test::check ((cond), #cond, __FILE__, __LINE__)

//==============================================================================
struct TestGraph
{
    NodeRegistry registry = createDefaultRegistry();
    std::unique_ptr<CompiledGraph> graph;
    EventBuffer input, output;

    /** What the host would be telling us. Tests that care about musical time move
        these between blocks; everything else can ignore them. */
    ProcessContext context;

    /** A library node type made out of a source, without a file to put it in. Only a
        library script may name its own ports, which is what most signal tests need. */
    void addType (const std::string& type, const std::string& source)
    {
        std::string error;
        auto descriptor = describeScript (type, type, source, &error);

        // Said here rather than discovered later as a cable that does not fit: a script
        // that failed to compile publishes the default ports, not the ones it names.
        if (! error.empty())
            std::printf ("  script '%s' does not compile: %s\n", type.c_str(), error.c_str());

        check (error.empty(), "the script for '" + type + "' compiles", __FILE__, __LINE__);
        registry.add (std::move (descriptor));
    }

    TestGraph()
    {
        context.numSamples = 512;
        context.sampleRate = 48000.0;
        context.transport.bpm = 120.0;
    }

    bool build (const GraphSpec& spec)
    {
        auto result = compileGraph (spec, registry);

        if (! result.ok())
        {
            for (const auto& error : result.errors)
                std::printf ("  compile error: %s %s\n", error.nodeId.c_str(), error.message.c_str());

            return false;
        }

        graph = std::move (result.graph);
        graph->prepare ({ context.sampleRate, 512 });
        return true;
    }

    void run (int numSamples = 512)
    {
        context.numSamples = numSamples;
        graph->process (context, input, output);

        // Where the playhead would be by the start of the next block.
        if (context.transport.isPlaying)
            context.transport.ppqPosition += numSamples / context.samplesPerBeat();
    }

    /** Whatever a script node is currently complaining about, empty if it is healthy. */
    std::string errorOf (const std::string& nodeId)
    {
        std::string message;

        graph->visitNodes ([&] (const std::string& id, Node& node)
        {
            if (id != nodeId)
                return;

            if (auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (&node))
                message = diagnostics->getErrorMessage();
        });

        return message;
    }

    std::vector<std::string> logsOf (const std::string& nodeId)
    {
        std::vector<std::string> messages;

        graph->visitNodes ([&] (const std::string& id, Node& node)
        {
            if (id != nodeId)
                return;

            if (auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (&node))
                messages = diagnostics->takeLogMessages();
        });

        return messages;
    }
};

inline NodeSpec node (std::string id, std::string type, std::map<std::string, double> params = {},
                      std::map<std::string, std::string> textParams = {})
{
    return { std::move (id), std::move (type), std::move (params), std::move (textParams) };
}

inline ConnectionSpec cable (std::string from, std::string to, int fromPort = 0, int toPort = 0)
{
    return { std::move (from), fromPort, std::move (to), toPort, ConnectionKind::midi };
}

/** An outlet to an inlet. The other kind of cable, with its own port numbering. */
inline ConnectionSpec signalCable (std::string from, std::string to, int fromPort = 0, int toPort = 0)
{
    return { std::move (from), fromPort, std::move (to), toPort, ConnectionKind::signal };
}

} // namespace mops::test
