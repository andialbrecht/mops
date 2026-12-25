#include "OpenAiClient.h"

#include "SseParser.h"

#include <atomic>

namespace mops::ai
{

namespace
{

const char* roleName (Role role)
{
    switch (role)
    {
        case Role::assistant: return "assistant";
        case Role::tool:      return "tool";
        case Role::user:      break;
    }

    return "user";
}

juce::var toolCallToVar (const ToolCall& call)
{
    auto* function = new juce::DynamicObject();
    function->setProperty ("name", call.name);
    function->setProperty ("arguments", call.arguments);

    auto* object = new juce::DynamicObject();
    object->setProperty ("id", call.id);
    object->setProperty ("type", "function");
    object->setProperty ("function", juce::var (function));

    return juce::var (object);
}

juce::var messageToVar (const Message& message)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("role", roleName (message.role));

    if (message.role == Role::tool)
    {
        object->setProperty ("tool_call_id", message.toolCallId);
        object->setProperty ("content", message.text);
        return juce::var (object);
    }

    // A message that carries only tool calls still needs a content field: several
    // OpenAI-compatible servers reject the object outright without one, and the string
    // they all accept is the empty one.
    object->setProperty ("content", message.text);

    if (! message.toolCalls.empty())
    {
        juce::Array<juce::var> calls;

        for (const auto& call : message.toolCalls)
            calls.add (toolCallToVar (call));

        object->setProperty ("tool_calls", calls);
    }

    return juce::var (object);
}

/** `{ name, description, parameters }` in mops' own list becomes the nested shape the
    wire wants. Keeping the neutral form outside this file is what lets a second
    provider be a second file. */
juce::var toolsToVar (const juce::var& tools)
{
    juce::Array<juce::var> wrapped;

    if (auto* list = tools.getArray())
    {
        for (const auto& tool : *list)
        {
            auto* function = new juce::DynamicObject();
            function->setProperty ("name", tool.getProperty ("name", ""));
            function->setProperty ("description", tool.getProperty ("description", ""));
            function->setProperty ("parameters", tool.getProperty ("parameters", {}));

            auto* entry = new juce::DynamicObject();
            entry->setProperty ("type", "function");
            entry->setProperty ("function", juce::var (function));
            wrapped.add (juce::var (entry));
        }
    }

    return wrapped;
}

juce::String completionsUrl (const juce::String& endpoint)
{
    auto base = endpoint.trim();

    while (base.endsWithChar ('/'))
        base = base.dropLastCharacters (1);

    // Providers document their base with `/v1` on it and people paste it both ways.
    // Adding the path twice is the one mistake worth being forgiving about.
    if (base.endsWith ("/chat/completions"))
        return base;

    return base + "/chat/completions";
}

/** A server that fails inside its own templating answers with an HTML page, and pasting
    the markup into the panel tells nobody anything. What is worth keeping out of one is
    whatever it put in a `<pre>` or a `<title>`. */
juce::String textFromHtml (const juce::String& html)
{
    for (const auto* tag : { "pre", "title" })
    {
        const juce::String open { juce::String ("<") + tag };
        const auto start = html.indexOfIgnoreCase (open);

        if (start < 0)
            continue;

        const auto from = html.indexOfChar (start, '>');
        const auto to = html.indexOfIgnoreCase (from, juce::String ("</") + tag);

        if (from < 0 || to < 0)
            continue;

        if (const auto text = html.substring (from + 1, to).trim(); text.isNotEmpty())
            return text;
    }

    return {};
}

juce::String errorFromBody (int status, const juce::String& body)
{
    const auto parsed = juce::JSON::parse (body);

    if (parsed.getDynamicObject() != nullptr)
    {
        const auto error = parsed.getProperty ("error", {});

        if (const auto message = error.getProperty ("message", "").toString(); message.isNotEmpty())
            return message;

        if (const auto message = parsed.getProperty ("message", "").toString(); message.isNotEmpty())
            return message;
    }

    const auto trimmed = body.trim();

    if (trimmed.startsWithChar ('<'))
    {
        const auto text = textFromHtml (trimmed);

        return "HTTP " + juce::String (status) + " from the server"
             + (text.isNotEmpty() ? ": " + text : juce::String())
             + ". It answered with an error page rather than JSON, which usually means it "
               "failed while building the prompt from these messages rather than while "
               "running the model. Its own log will say what threw.";
    }

    if (trimmed.isNotEmpty())
        return "HTTP " + juce::String (status) + ": " + trimmed.substring (0, 400);

    return "HTTP " + juce::String (status);
}

/** What a reasoning model calls its thinking, depending on who wrote the server.
    DeepSeek's `reasoning_content` is what llama.cpp and LM Studio adopted; OpenRouter
    normalises to `reasoning`. Neither is in the OpenAI specification, and a provider
    that has neither simply has none. */
juce::String reasoningOf (const juce::var& object)
{
    if (const auto value = object.getProperty ("reasoning_content", "").toString(); value.isNotEmpty())
        return value;

    return object.getProperty ("reasoning", "").toString();
}

/** The other way it arrives: inside the content, wrapped in `<think>` tags, because the
    template puts it there and the server does not take it out again. Left in place it is
    the whole of the answer as far as anyone reading the panel can tell. */
void splitThinking (LlmResult& result)
{
    for (;;)
    {
        const auto open = result.text.indexOf ("<think>");

        if (open < 0)
            break;

        const auto close = result.text.indexOf (open, "</think>");

        // Still arriving, or never closed: everything from the tag on is thinking.
        if (close < 0)
        {
            result.reasoning += result.text.substring (open + 7);
            result.text = result.text.substring (0, open);
            break;
        }

        result.reasoning += result.text.substring (open + 7, close);
        result.text = result.text.substring (0, open) + result.text.substring (close + 8);
    }

    result.text = result.text.trim();
}

void readUsage (const juce::var& usage, LlmResult& result)
{
    if (usage.getDynamicObject() == nullptr)
        return;

    result.promptTokens = (int) usage.getProperty ("prompt_tokens", 0);
    result.completionTokens = (int) usage.getProperty ("completion_tokens", 0);
}

} // anonymous namespace

//==============================================================================
void ToolCallAssembler::feedDelta (const juce::var& toolCallsArray)
{
    auto* list = toolCallsArray.getArray();

    if (list == nullptr)
        return;

    for (const auto& entry : *list)
    {
        // The index is what ties the pieces together; a server that omits it is saying
        // there is only one call in flight.
        const auto indexVar = entry.getProperty ("index", {});
        const auto rawIndex = indexVar.isVoid() ? 0 : (int) indexVar;

        if (rawIndex < 0 || rawIndex > 64)
            continue;

        const auto index = static_cast<size_t> (rawIndex);

        while (calls.size() <= index)
            calls.push_back ({});

        auto& call = calls[index];

        if (const auto id = entry.getProperty ("id", "").toString(); id.isNotEmpty())
            call.id = id;

        const auto function = entry.getProperty ("function", {});

        if (function.getDynamicObject() == nullptr)
            continue;

        if (const auto name = function.getProperty ("name", "").toString(); name.isNotEmpty())
            call.name = name;

        call.arguments += function.getProperty ("arguments", "").toString();
    }
}

std::vector<ToolCall> ToolCallAssembler::take()
{
    std::vector<ToolCall> result;

    for (auto& call : calls)
    {
        if (call.name.isEmpty())
            continue;

        // Several llama.cpp-based servers -- LM Studio among them -- stream tool calls
        // with no `id` at all. An empty one is never useful and is actively harmful: it
        // goes back out on the assistant message and again as `tool_call_id`, and a chat
        // template that tries to match the two on a blank string is a 500 from the server
        // on the *next* request, which is a long way from where the trouble started.
        //
        // Counted process-wide rather than from the start of this batch. An assembler
        // lives for one request, so numbering within it made round two's first call
        // `call_0` again -- and the history sent on round three then held two different
        // calls under one id, which is the same ambiguity as the blank one it replaced.
        if (call.id.isEmpty())
        {
            static std::atomic<int> nextSynthetic { 0 };
            call.id = "call_" + juce::String (nextSynthetic.fetch_add (1));
        }

        result.push_back (call);
    }

    calls.clear();
    return result;
}

//==============================================================================
namespace
{

/** How much of the end of `text` could be the beginning of `tag`. Zero when none of it
    could, which is the ordinary case; anything else has to be held back. */
int partialTagLength (const juce::String& text, const juce::String& tag)
{
    for (auto length = std::min (text.length(), tag.length() - 1); length > 0; --length)
        if (text.substring (text.length() - length) == tag.substring (0, length))
            return length;

    return 0;
}

} // anonymous namespace

ThinkingSplitter::Parts ThinkingSplitter::feed (const juce::String& delta)
{
    held += delta;

    Parts parts;

    for (;;)
    {
        const juce::String tag { inside ? "</think>" : "<think>" };

        if (const auto at = held.indexOf (tag); at >= 0)
        {
            (inside ? parts.reasoning : parts.text) += held.substring (0, at);
            held = held.substring (at + tag.length());
            inside = ! inside;
            continue;
        }

        const auto keep = partialTagLength (held, tag);

        (inside ? parts.reasoning : parts.text) += held.substring (0, held.length() - keep);
        held = held.substring (held.length() - keep);
        break;
    }

    return parts;
}

ThinkingSplitter::Parts ThinkingSplitter::finish()
{
    Parts parts;
    (inside ? parts.reasoning : parts.text) = held;
    held.clear();
    return parts;
}

//==============================================================================
juce::var OpenAiClient::buildBody (const ChatRequest& request)
{
    juce::Array<juce::var> messages;

    if (request.system.isNotEmpty())
    {
        auto* system = new juce::DynamicObject();
        system->setProperty ("role", "system");
        system->setProperty ("content", request.system);
        messages.add (juce::var (system));
    }

    for (const auto& message : request.messages)
        messages.add (messageToVar (message));

    auto* body = new juce::DynamicObject();
    body->setProperty ("model", request.config.model);
    body->setProperty ("messages", messages);
    body->setProperty ("temperature", request.config.temperature);
    body->setProperty ("max_tokens", request.config.maxTokens);
    body->setProperty ("stream", request.config.streaming);

    if (request.config.streaming)
    {
        // Without this the usage block never arrives on a streamed turn, and the panel
        // has nothing to show for what the turn cost. Servers that do not know the
        // option ignore it.
        auto* streamOptions = new juce::DynamicObject();
        streamOptions->setProperty ("include_usage", true);
        body->setProperty ("stream_options", juce::var (streamOptions));
    }

    if (auto* list = request.tools.getArray(); list != nullptr && ! list->isEmpty())
    {
        body->setProperty ("tools", toolsToVar (request.tools));
        body->setProperty ("tool_choice", "auto");
    }

    return juce::var (body);
}

void OpenAiClient::readMessage (const juce::var& message, LlmResult& result)
{
    result.text = message.getProperty ("content", "").toString();
    result.reasoning = reasoningOf (message);

    ToolCallAssembler assembler;
    assembler.feedDelta (message.getProperty ("tool_calls", {}));
    result.toolCalls = assembler.take();

    splitThinking (result);
}

//==============================================================================
LlmResult OpenAiClient::send (const ChatRequest& request, const LlmCallbacks& callbacks)
{
    LlmResult result;

    HttpRequest http;
    http.url = completionsUrl (request.config.endpoint);
    http.body = juce::JSON::toString (buildBody (request), true);
    http.headers.set ("Content-Type", "application/json");
    http.headers.set ("Accept", request.config.streaming ? "text/event-stream" : "application/json");

    if (const auto key = request.config.key(); key.isNotEmpty())
        http.headers.set ("Authorization", "Bearer " + key);

    SseParser parser;
    ToolCallAssembler assembler;
    ThinkingSplitter splitter;
    juce::String raw;
    auto sawStreamData = false;

    const auto handleFrame = [&] (const juce::String& payload)
    {
        if (payload.trim() == "[DONE]")
            return;

        const auto parsed = juce::JSON::parse (payload);

        if (parsed.getDynamicObject() == nullptr)
            return;

        sawStreamData = true;
        readUsage (parsed.getProperty ("usage", {}), result);

        // An error can arrive inside the stream rather than as a status code -- a model
        // that does not exist, a context length exceeded halfway through.
        if (const auto error = parsed.getProperty ("error", {}); error.getDynamicObject() != nullptr)
        {
            result.error = error.getProperty ("message", "the provider reported an error").toString();
            return;
        }

        auto* choices = parsed.getProperty ("choices", {}).getArray();

        if (choices == nullptr || choices->isEmpty())
            return;

        const auto& choice = choices->getReference (0);

        if (const auto reason = choice.getProperty ("finish_reason", "").toString(); reason.isNotEmpty())
            result.finishReason = reason;

        const auto delta = choice.getProperty ("delta", {});

        if (delta.getDynamicObject() == nullptr)
            return;

        if (const auto thinking = reasoningOf (delta); thinking.isNotEmpty())
        {
            result.reasoning += thinking;

            if (callbacks.onReasoning != nullptr)
                callbacks.onReasoning (thinking);
        }

        if (const auto content = delta.getProperty ("content", "").toString(); content.isNotEmpty())
        {
            // Through the splitter rather than straight out: a model whose thinking is in
            // the content would otherwise have it shown live as its answer, and the
            // thinking pane would fill in all at once at the end.
            const auto parts = splitter.feed (content);

            result.text += parts.text;
            result.reasoning += parts.reasoning;

            if (callbacks.onText != nullptr && parts.text.isNotEmpty())
                callbacks.onText (parts.text);

            if (callbacks.onReasoning != nullptr && parts.reasoning.isNotEmpty())
                callbacks.onReasoning (parts.reasoning);
        }

        assembler.feedDelta (delta.getProperty ("tool_calls", {}));
    };

    const auto outcome = transport.post (
        http,
        [&] (const juce::String& chunk)
        {
            if (request.config.streaming)
                parser.feed (chunk, handleFrame);

            // Keep raw bytes only until SSE frames have started arriving (or when not
            // streaming), so a long stream does not duplicate its entire payload in memory.
            if (! request.config.streaming || ! sawStreamData)
                raw += chunk;
        },
        callbacks.shouldContinue);

    if (request.config.streaming)
        parser.finish (handleFrame);

    if (outcome.error.isNotEmpty())
    {
        result.error = outcome.error;
        return result;
    }

    if (outcome.status < 200 || outcome.status >= 300)
    {
        if (result.error.isEmpty())
            result.error = errorFromBody (outcome.status, raw);

        return result;
    }

    if (! request.config.streaming || ! sawStreamData)
    {
        // Either it was never a stream, or the server answered a stream request with an
        // ordinary body -- which some local servers do, and which is a worse failure to
        // report than to simply read.
        const auto parsed = juce::JSON::parse (raw);
        auto* choices = parsed.getProperty ("choices", {}).getArray();

        if (choices != nullptr && ! choices->isEmpty())
        {
            readMessage (choices->getReference (0).getProperty ("message", {}), result);
            result.finishReason = choices->getReference (0).getProperty ("finish_reason", "").toString();
            readUsage (parsed.getProperty ("usage", {}), result);

            if (callbacks.onText != nullptr && result.text.isNotEmpty())
                callbacks.onText (result.text);

            return result;
        }

        if (result.error.isEmpty())
            result.error = raw.trim().isEmpty() ? "the provider sent an empty answer"
                                                : errorFromBody (outcome.status, raw);

        return result;
    }

    result.toolCalls = assembler.take();

    const auto rest = splitter.finish();
    result.text += rest.text;
    result.reasoning += rest.reasoning;

    if (callbacks.onText != nullptr && rest.text.isNotEmpty())
        callbacks.onText (rest.text);

    if (callbacks.onReasoning != nullptr && rest.reasoning.isNotEmpty())
        callbacks.onReasoning (rest.reasoning);

    // Nothing left for it to find on a streamed turn -- the splitter took the tags out as
    // they arrived. Kept for the trim, and because a server that streams one whole
    // message in a single frame is a server that could stream anything.
    splitThinking (result);
    return result;
}

} // namespace mops::ai
