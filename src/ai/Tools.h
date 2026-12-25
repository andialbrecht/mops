#pragma once

#include "AiConfig.h"
#include "AiTypes.h"
#include "Reference.h"

#include <optional>
#include <vector>

namespace mops::ai
{

/**
    What the assistant can reach, from the outside.

    An interface so that the service does not know about the processor and the tests do
    not need one. Everything here is answered on the message thread -- the service
    marshals -- because it reads the document, the registry and the running graph.
*/
class ToolHost
{
public:
    virtual ~ToolHost() = default;

    virtual juce::var patchDocument() = 0;
    virtual juce::var catalogue() = 0;
    virtual juce::var status() = 0;

    /** A node id or a node type. `error` is set when there is no such thing. */
    virtual juce::String scriptSource (const juce::String& target, juce::String& error) = 0;

    /** Empty when the script parses. Changes nothing -- not the patch, not the graph,
        not the document -- which is what lets the model call it as often as it likes. */
    virtual juce::String checkScriptSource (const juce::String& source) = 0;
};

//==============================================================================
struct ToolContext
{
    Scope scope;
    ToolHost* host = nullptr;
    const Reference* reference = nullptr;
    AiConfig config;

    /** What has already been offered in this conversation. A model that offers the same
        thing twice is not making progress, and a second identical card is not a second
        decision for anybody to make. */
    const std::vector<Proposal>* offered = nullptr;
};

struct ToolResult
{
    /** What goes back to the model. */
    juce::String content;

    /** Set by the two write tools. Neither of them changes anything: a proposal waits
        for a person. */
    std::optional<Proposal> proposal;

    /** For the activity line in the panel. */
    juce::String summary;
};

/** The tools this scope is offered, in the neutral `{ name, description, parameters }`
    shape `LlmClient` translates. */
juce::var toolSchemas (const ToolContext&);

/** Runs one. A call that names a tool this scope does not have, or whose arguments do
    not parse, comes back as an error the model can read and retry from -- never as a
    dropped turn. */
ToolResult dispatchTool (const ToolCall&, const ToolContext&);

/** The fallback for a model that cannot call tools: the first fenced Lua block in an
    answer becomes a script proposal. Empty when there is none. */
juce::String extractFencedCode (const juce::String& text);

} // namespace mops::ai
