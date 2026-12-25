#pragma once

#include "HttpTransport.h"
#include "LlmClient.h"

namespace mops::ai
{

/**
    Anything that speaks `POST /v1/chat/completions`.

    Which is OpenAI, OpenRouter, LM Studio, llama.cpp's server, vLLM, Together, Groq and
    most of the rest -- one client, a hosted service and a model on your own machine, and
    that is the reason this is the format mops learns first.

    The transport is injected so the tests can replay a recorded stream.
*/
class OpenAiClient final : public LlmClient
{
public:
    explicit OpenAiClient (HttpTransport& transportToUse) : transport (transportToUse) {}

    LlmResult send (const ChatRequest&, const LlmCallbacks&) override;

    //==============================================================================
    /** The request body, exposed for the tests: it is where the shape of a conversation
        turns into the shape of a provider, and it is worth asserting on directly. */
    static juce::var buildBody (const ChatRequest&);

    /** Reads one non-streamed response. Also how a streamed turn is finished off, since
        the accumulated deltas are assembled into the same shape. */
    static void readMessage (const juce::var& choiceMessage, LlmResult&);

private:
    HttpTransport& transport;
};

//==============================================================================
/**
    Assembles `tool_calls` out of a stream.

    They arrive in pieces keyed by index -- the name in one delta, the arguments a few
    characters at a time over the next several -- so something has to hold the partial
    calls until the stream ends. Separate from the client because it is the fiddliest
    thing here and the tests deserve to reach it.
*/
class ToolCallAssembler
{
public:
    void feedDelta (const juce::var& toolCallsArray);
    std::vector<ToolCall> take();

private:
    std::vector<ToolCall> calls;
};

//==============================================================================
/**
    Separates thinking from answer while both are still arriving.

    A reasoning model that has no `reasoning_content` field puts its thinking in the
    content between `<think>` tags, and `splitThinking` takes it out again -- but only
    once the whole answer is in. Streamed, that is too late: the thinking is what the
    panel shows live, labelled as the answer, and the thinking pane stays empty until the
    turn ends and everything jumps.

    So the same split, one delta at a time. The tag itself can be cut in half by a chunk
    boundary, which is the whole reason this needs to remember anything: a tail that could
    still turn out to be the start of a tag is held back until the next delta settles it.
*/
class ThinkingSplitter
{
public:
    /** What of this delta is which. Either may be empty. */
    struct Parts
    {
        juce::String text;
        juce::String reasoning;
    };

    Parts feed (const juce::String& delta);

    /** Whatever was still held back, which was never the start of a tag after all. Goes
        wherever the stream ended up -- inside a `<think>` that was never closed, that is
        thinking. */
    Parts finish();

private:
    juce::String held;
    bool inside = false;
};

} // namespace mops::ai
