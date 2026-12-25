#pragma once

#include "AiConfig.h"
#include "AiTypes.h"

#include <functional>
#include <vector>

namespace mops::ai
{

/** One turn's worth of input, in mops' own shapes. */
struct ChatRequest
{
    juce::String system;
    std::vector<Message> messages;

    /** Provider-neutral: an array of `{ name, description, parameters }`, where
        `parameters` is a JSON schema. Each client wraps it in whatever its wire format
        wants. Empty means: do not offer any. */
    juce::var tools;

    AiConfig config;
};

struct LlmCallbacks
{
    /** Assistant text as it arrives. Not called at all when streaming is off. */
    std::function<void (const juce::String&)> onText;

    /** A reasoning model's thinking, which arrives before any answer does and can go on
        for half a minute. Separate from `onText` because it is not the answer -- but it
        has to reach the panel, or a model that thinks is a model that looks hung. */
    std::function<void (const juce::String&)> onReasoning;

    /** False asks the client to stop reading and close the connection. */
    std::function<bool()> shouldContinue;
};

struct LlmResult
{
    juce::String text;

    /** What the model thought on the way, when it says. Never sent back: it is the
        model's working, it is enormous, and providers ask for it not to be. */
    juce::String reasoning;

    std::vector<ToolCall> toolCalls;

    /** In words fit to show. Empty means the turn worked. */
    juce::String error;
    juce::String finishReason;

    int promptTokens = 0;
    int completionTokens = 0;
};

//==============================================================================
/**
    A model, whatever it turns out to be.

    The wire format never leaves the implementation: everything above this interface --
    the service, the store, the tools, the UI -- speaks `Message` and `ToolCall`. Adding
    Anthropic's Messages API later is therefore one file and no migration.

    `send` is synchronous and is called on a worker thread.
*/
class LlmClient
{
public:
    virtual ~LlmClient() = default;

    virtual LlmResult send (const ChatRequest&, const LlmCallbacks&) = 0;
};

} // namespace mops::ai
