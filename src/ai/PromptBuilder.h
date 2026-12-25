#pragma once

#include "AiConfig.h"
#include "AiTypes.h"
#include "Reference.h"

#include <vector>

namespace mops::ai
{

/** Everything the system prompt is built out of. Assembled by the service on the
    message thread, where the document and the graph can be read. */
struct PromptInputs
{
    Scope scope;
    AiConfig config;
    const Reference* reference = nullptr;

    /** Script scope: what is in the editor now. */
    juce::String scriptSource;
    juce::String scriptName;

    /** Patch scope: the document, and only the node types it actually uses. */
    juce::var patchDocument;
    juce::var catalogue;

    /** The live layer: what is wrong at this moment. */
    juce::String liveError;
    juce::StringArray logs;
    bool midiArriving = false;
};

/**
    The system prompt, in layers, of which only the first is unconditional.

    The order is deliberate and is what the token ceiling cuts from the bottom of: the
    rules, then the index of what can be fetched, then the scope, then what is wrong
    right now.
*/
juce::String buildSystemPrompt (const PromptInputs&);

/** Four characters to a token, which is close enough for deciding what to leave out and
    is not pretending to be a tokeniser. */
int approximateTokens (const juce::String&);

struct TrimResult
{
    bool droppedSomething = false;

    /** Still over budget with nothing droppable left: the ceiling is smaller than one
        exchange. The caller sends it anyway — a clear refusal from the provider is worth
        more than a request quietly cut down to something that cannot answer. */
    bool stillOver = false;
};

/**
    Cuts a conversation down to a token budget, from the front, by whole exchanges.

    Two rules, and both were learned the hard way. **The exchange being answered is never
    trimmed**: everything since the last user message is what the model has done about the
    question, and dropping it deletes the reference it just read — so the next round it
    reads it again, and again, to the round limit. And **whole exchanges**, because
    half of one is a tool result answering a call that is no longer in the request, which
    several providers reject outright.
*/
TrimResult trimHistory (std::vector<Message>& messages, int budget);

} // namespace mops::ai
