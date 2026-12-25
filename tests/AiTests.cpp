// The assistant, everywhere it can be tested without a network.
//
// Which is nearly all of it, and is a major reason this layer lives in C++ rather than
// in the web view: a fake transport replays a recorded stream and the prompt, the wire
// format, the tool dispatch and the conversation store are all ordinary functions with
// edges worth asserting on.

#include "ai/AiConfig.h"
#include "ai/ChatStore.h"
#include "ai/OpenAiClient.h"
#include "ai/PatchDiff.h"
#include "ai/PromptBuilder.h"
#include "ai/SseParser.h"
#include "ai/Tools.h"

#include <cstdio>

using namespace mops;
using namespace mops::ai;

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

//==============================================================================
/** Answers a request from a script, in the pieces a real server would send it in. */
class ReplayTransport final : public HttpTransport
{
public:
    explicit ReplayTransport (juce::StringArray chunksToSend, int statusToReport = 200)
        : chunks (std::move (chunksToSend)), status (statusToReport) {}

    HttpResult post (const HttpRequest& request, const ChunkHandler& onChunk,
                     const ContinueCheck& shouldContinue) override
    {
        lastRequest = request;

        for (const auto& chunk : chunks)
        {
            if (shouldContinue != nullptr && ! shouldContinue())
                break;

            onChunk (chunk);
        }

        return { status, {} };
    }

    HttpRequest lastRequest;

private:
    juce::StringArray chunks;
    int status;
};

//==============================================================================
class FakeHost final : public ToolHost
{
public:
    juce::var patchDocument() override { return juce::JSON::parse (documentJson); }
    juce::var catalogue() override { return juce::JSON::parse (catalogueJson); }

    juce::var status() override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("scripts", juce::Array<juce::var> {});
        object->setProperty ("logs", juce::Array<juce::var> {});
        object->setProperty ("midiEvents", 0);
        return juce::var (object);
    }

    juce::String scriptSource (const juce::String& target, juce::String& error) override
    {
        if (target != "script-1")
        {
            error = "there is no node and no node type called '" + target + "'";
            return {};
        }

        return existingScript;
    }

    juce::String checkScriptSource (const juce::String& source) override
    {
        ++checksRun;
        return source.contains ("syntax error here") ? "line 1: unexpected symbol" : juce::String();
    }

    juce::String documentJson = R"({"version":1,
        "nodes":[{"id":"in","type":"midi.in","position":{"x":0,"y":0},"params":{}},
                 {"id":"script-1","type":"script","position":{"x":100,"y":0},"params":{"code":"function on.note(n) end"}},
                 {"id":"out","type":"midi.out","position":{"x":200,"y":0},"params":{}}],
        "connections":[{"from":"in","fromPort":0,"to":"script-1","toPort":0}]})";

    juce::String catalogueJson = R"({"nodeTypes":[
        {"type":"script","name":"Script","category":"Scripts","description":"Runs Lua.",
         "role":"normal","inputs":[{"name":"in"}],"outputs":[{"name":"out"}],
         "parameters":[{"id":"code","name":"Script","type":"code","defaultText":"x"}]},
        {"type":"delay","name":"Delay","category":"Time","description":"Delays events.",
         "role":"normal","inputs":[{"name":"in"}],"outputs":[{"name":"out"}],
         "parameters":[{"id":"time","name":"Time","type":"number","min":0,"max":4}]}]})";

    juce::String existingScript = "function on.note(n)\n  n.pitch = n.pitch + 12\nend\n";
    int checksRun = 0;
};

//==============================================================================
juce::File makeTempDirectory (const juce::String& name)
{
    const auto directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
                               .getChildFile ("mops-ai-tests")
                               .getChildFile (name);

    directory.deleteRecursively();
    directory.createDirectory();
    return directory;
}

//==============================================================================
void testSseParsing()
{
    std::printf ("server-sent events\n");

    {
        SseParser parser;
        juce::StringArray seen;

        parser.feed ("data: one\n\ndata: two\n\n", [&] (const juce::String& d) { seen.add (d); });

        CHECK (seen.size() == 2);
        CHECK (seen[0] == "one");
        CHECK (seen[1] == "two");
    }

    // The bug every implementation of this has once: a frame arriving in pieces that do
    // not respect its boundaries, with the split inside the JSON.
    {
        SseParser parser;
        juce::StringArray seen;
        const auto collect = [&] (const juce::String& d) { seen.add (d); };

        parser.feed ("data: {\"choi", collect);
        CHECK (seen.isEmpty());

        parser.feed ("ces\":[{\"delta\":{\"content\":\"hi\"}}]}", collect);
        CHECK (seen.isEmpty());

        parser.feed ("\n\n", collect);
        CHECK (seen.size() == 1);
        CHECK (seen[0] == "{\"choices\":[{\"delta\":{\"content\":\"hi\"}}]}");
    }

    // Carriage returns, comments, and a sender that closes without a final blank line.
    {
        SseParser parser;
        juce::StringArray seen;
        const auto collect = [&] (const juce::String& d) { seen.add (d); };

        parser.feed (": keep-alive\r\ndata: a\r\n\r\ndata: b", collect);
        CHECK (seen.size() == 1);
        CHECK (seen[0] == "a");

        parser.finish (collect);
        CHECK (seen.size() == 2);
        CHECK (seen[1] == "b");
    }

    // Several data lines in one frame join with a newline, which is what the format says
    // and what a provider that sends long content relies on.
    {
        SseParser parser;
        juce::StringArray seen;

        parser.feed ("data: first\ndata: second\n\n", [&] (const juce::String& d) { seen.add (d); });

        CHECK (seen.size() == 1);
        CHECK (seen[0] == "first\nsecond");
    }
}

//==============================================================================
void testStreamingClient()
{
    std::printf ("the OpenAI-compatible client\n");

    AiConfig config;
    config.endpoint = "http://localhost:1234/v1";
    config.model = "local-model";

    ChatRequest request;
    request.config = config;
    request.system = "be brief";
    Message hello;
    hello.role = Role::user;
    hello.text = "hello";
    request.messages.push_back (hello);

    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"content\":\"Hel\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{\"content\":\"lo\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}],"
            "\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":2}}\n\n",
            "data: [DONE]\n\n" });

        OpenAiClient client (transport);

        juce::String streamed;
        LlmCallbacks callbacks;
        callbacks.onText = [&] (const juce::String& delta) { streamed += delta; };

        const auto result = client.send (request, callbacks);

        CHECK (result.error.isEmpty());
        CHECK (result.text == "Hello");
        CHECK (streamed == "Hello");
        CHECK (result.finishReason == "stop");
        CHECK (result.promptTokens == 11);
        CHECK (result.completionTokens == 2);

        // The path is appended to whatever base the provider documents, and a base that
        // already carries it is not given it twice.
        CHECK (transport.lastRequest.url == "http://localhost:1234/v1/chat/completions");

        // No key configured, no Authorization header -- a model on this machine does not
        // want one and sending an empty bearer token is worse than sending nothing.
        CHECK (! transport.lastRequest.headers.containsKey ("Authorization"));
    }

    // Tool calls arrive in pieces keyed by index: the name in one delta, the arguments a
    // few characters at a time over the next several.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_a\","
            "\"function\":{\"name\":\"check_script\",\"arguments\":\"{\\\"sou\"}}]}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,"
            "\"function\":{\"arguments\":\"rce\\\":\\\"x\\\"}\"}}]}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n",
            "data: [DONE]\n\n" });

        OpenAiClient client (transport);
        const auto result = client.send (request, {});

        CHECK (result.toolCalls.size() == 1);
        CHECK (result.toolCalls[0].name == "check_script");
        CHECK (result.toolCalls[0].id == "call_a");
        CHECK (result.toolCalls[0].arguments == "{\"source\":\"x\"}");
    }

    // LM Studio and other llama.cpp servers stream tool calls with no id at all. An
    // empty one goes back out twice -- on the assistant message and as `tool_call_id` --
    // and a chat template matching the two on a blank string throws inside the server,
    // which arrives as a 500 on the *next* request rather than as an error on this one.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,"
            "\"function\":{\"name\":\"get_status\",\"arguments\":\"{}\"}}]}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n" });

        OpenAiClient client (transport);
        const auto result = client.send (request, {});

        CHECK (result.toolCalls.size() == 1);
        CHECK (result.toolCalls[0].id.isNotEmpty());

        // And the invented id has to be unique across the whole conversation, not just
        // within one request. Numbering from the start of each batch gave round two's
        // first call the same id as round one's, so the history sent afterwards held two
        // different calls under one id -- the same ambiguity as the blank id it replaced.
        ReplayTransport again ({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,"
            "\"function\":{\"name\":\"get_status\",\"arguments\":\"{}\"}}]}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n" });

        OpenAiClient second (again);
        const auto next = second.send (request, {});

        CHECK (next.toolCalls.size() == 1);
        CHECK (next.toolCalls[0].id != result.toolCalls[0].id);
    }

    // Cut off at the answer limit part way through a tool call. The arguments are then
    // not JSON, and without the reason travelling with them the error that reaches the
    // surface is "the arguments were not a JSON object" -- true, and no help.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c\","
            "\"function\":{\"name\":\"propose_script\",\"arguments\":\"{\\\"source\\\":\\\"func\"}}]}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"length\"}]}\n\n" });

        OpenAiClient client (transport);
        const auto result = client.send (request, {});

        CHECK (result.finishReason == "length");
        CHECK (result.toolCalls.size() == 1);
    }

    // A reasoning model. LM Studio and llama.cpp follow DeepSeek and put the thinking in
    // `reasoning_content`; a turn that spends itself there and produces no content is not
    // unusual for a small one, and reading only `content` makes that look like silence.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"Let me see. \"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"The delay node...\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n" });

        OpenAiClient client (transport);

        juce::String thought;
        LlmCallbacks callbacks;
        callbacks.onReasoning = [&] (const juce::String& delta) { thought += delta; };

        const auto result = client.send (request, callbacks);

        CHECK (result.error.isEmpty());
        CHECK (result.text.isEmpty());
        CHECK (result.reasoning == "Let me see. The delay node...");
        CHECK (thought == result.reasoning);
    }

    // The other way it arrives: inside the content, in tags the server did not take out.
    // Left there it reads as the whole answer.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"content\":\"<think>hmm</think>Here it is.\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n" });

        OpenAiClient client (transport);
        const auto result = client.send (request, {});

        CHECK (result.text == "Here it is.");
        CHECK (result.reasoning == "hmm");
    }

    // And it has to be taken out *while* it streams, with the tag itself cut in half by a
    // chunk boundary. Splitting only at the end was correct about the finished message
    // and wrong about every moment before it: the panel showed the thinking as the
    // answer, live, and the thinking pane filled in all at once when the turn ended.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"content\":\"<thi\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{\"content\":\"nk>weighing it up</thin\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{\"content\":\"k>Use a delay.\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n" });

        OpenAiClient client (transport);

        juce::String streamed, thought;
        LlmCallbacks callbacks;
        callbacks.onText = [&] (const juce::String& delta) { streamed += delta; };
        callbacks.onReasoning = [&] (const juce::String& delta) { thought += delta; };

        const auto result = client.send (request, callbacks);

        CHECK (result.text == "Use a delay.");
        CHECK (result.reasoning == "weighing it up");

        // The point of the whole exercise: nothing between the tags was ever offered as
        // answer text, and the thinking arrived as it was written.
        CHECK (streamed == "Use a delay.");
        CHECK (thought == "weighing it up");
    }

    // A `<think>` that never closes, which is what a turn cut off at the answer limit
    // leaves behind. All of it is thinking, and none of it is an answer.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"content\":\"<think>still going\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"length\"}]}\n\n" });

        OpenAiClient client (transport);

        juce::String streamed;
        LlmCallbacks callbacks;
        callbacks.onText = [&] (const juce::String& delta) { streamed += delta; };

        const auto result = client.send (request, callbacks);

        CHECK (result.text.isEmpty());
        CHECK (result.reasoning == "still going");
        CHECK (streamed.isEmpty());
    }

    // A stray `<` in ordinary prose is not the start of a tag, and must not be held back
    // for a delta that may never come.
    {
        ReplayTransport transport ({
            "data: {\"choices\":[{\"delta\":{\"content\":\"if x < 3 then\"}}]}\n\n",
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n" });

        OpenAiClient client (transport);

        juce::String streamed;
        LlmCallbacks callbacks;
        callbacks.onText = [&] (const juce::String& delta) { streamed += delta; };

        const auto result = client.send (request, callbacks);

        CHECK (result.text == "if x < 3 then");
        CHECK (streamed == "if x < 3 then");
    }

    // A server that fails inside its own templating answers with an HTML page. Pasting
    // the markup into the panel tells nobody anything.
    {
        ReplayTransport transport ({ "<!DOCTYPE html><html><head><title>Error</title></head>"
                                     "<body><pre>Internal Server Error</pre></body></html>" }, 500);
        OpenAiClient client (transport);

        const auto result = client.send (request, {});

        CHECK (result.error.contains ("Internal Server Error"));
        CHECK (! result.error.contains ("<html"));
        CHECK (result.error.contains ("failed while building the prompt"));
    }

    // A server that answers a streaming request with an ordinary body, which several
    // local ones do. Reading it is a better answer than reporting a failure.
    {
        ReplayTransport transport ({ R"({"choices":[{"message":{"content":"plain"},"finish_reason":"stop"}]})" });
        OpenAiClient client (transport);

        const auto result = client.send (request, {});

        CHECK (result.error.isEmpty());
        CHECK (result.text == "plain");
    }

    // An error document with a status code, which is what a wrong model name looks like.
    {
        ReplayTransport transport ({ R"({"error":{"message":"model not found"}})" }, 404);
        OpenAiClient client (transport);

        const auto result = client.send (request, {});

        CHECK (result.error == "model not found");
        CHECK (result.text.isEmpty());
    }

    //==============================================================================
    // The body: where a conversation turns into a provider's shape.
    {
        ChatRequest withTools = request;

        Message assistant;
        assistant.role = Role::assistant;
        assistant.toolCalls.push_back ({ "call_a", "check_script", "{}" });
        withTools.messages.push_back (assistant);

        Message toolReply;
        toolReply.role = Role::tool;
        toolReply.toolCallId = "call_a";
        toolReply.text = "ok";
        withTools.messages.push_back (toolReply);

        juce::Array<juce::var> tools;
        auto* tool = new juce::DynamicObject();
        tool->setProperty ("name", "check_script");
        tool->setProperty ("description", "checks");
        tool->setProperty ("parameters", juce::var (new juce::DynamicObject()));
        tools.add (juce::var (tool));
        withTools.tools = tools;

        const auto body = OpenAiClient::buildBody (withTools);
        auto* messages = body.getProperty ("messages", {}).getArray();

        CHECK (messages != nullptr && messages->size() == 4);
        CHECK (messages->getReference (0).getProperty ("role", "").toString() == "system");
        CHECK (messages->getReference (0).getProperty ("content", "").toString() == "be brief");

        // A message carrying only tool calls still needs a content field: several
        // OpenAI-compatible servers reject the object outright without one.
        CHECK (messages->getReference (2).getProperty ("content", juce::var()).isString());
        CHECK (messages->getReference (2).getProperty ("tool_calls", {}).getArray() != nullptr);
        CHECK (messages->getReference (3).getProperty ("tool_call_id", "").toString() == "call_a");

        auto* wireTools = body.getProperty ("tools", {}).getArray();
        CHECK (wireTools != nullptr && wireTools->size() == 1);
        CHECK (wireTools->getReference (0).getProperty ("type", "").toString() == "function");
        CHECK (wireTools->getReference (0).getProperty ("function", {})
                        .getProperty ("name", "").toString() == "check_script");
    }
}

//==============================================================================
void testTools()
{
    std::printf ("tools\n");

    FakeHost host;
    Reference reference;

    const ToolContext scriptScope { { ScopeKind::scriptNode, "script-1" }, &host, &reference, {} };
    const ToolContext patchScope { { ScopeKind::patch, {} }, &host, &reference, {} };

    // Which tools a scope is offered. The patch tools are absent from a script
    // conversation, which is what keeps "add a delay after this" from acting on the
    // canvas while somebody is looking at Lua.
    {
        const auto names = [] (const juce::var& schemas)
        {
            juce::StringArray result;

            for (const auto& schema : *schemas.getArray())
                result.add (schema.getProperty ("name", "").toString());

            return result;
        };

        const auto script = names (toolSchemas (scriptScope));
        const auto patch = names (toolSchemas (patchScope));

        CHECK (script.contains ("check_script"));
        CHECK (script.contains ("propose_script"));
        CHECK (! script.contains ("propose_patch"));
        CHECK (! script.contains ("get_patch"));
        CHECK (patch.contains ("get_patch"));
        CHECK (patch.contains ("propose_patch"));
    }

    // A tool that is not on offer is refused in words the model can act on, rather than
    // dropping the turn.
    {
        const auto result = dispatchTool ({ "1", "get_patch", "{}" }, scriptScope);
        CHECK (result.content.startsWith ("error:"));
        CHECK (result.proposal == std::nullopt);
    }

    // Arguments that are not JSON: the same.
    {
        const auto result = dispatchTool ({ "1", "check_script", "{not json" }, scriptScope);
        CHECK (result.content.startsWith ("error:"));
    }

    // An empty target falls back to the scope, which is what makes `get_script` usable
    // with no arguments at all.
    {
        const auto result = dispatchTool ({ "1", "get_script", "{}" }, scriptScope);
        CHECK (result.content == host.existingScript);
    }

    //==============================================================================
    // A script that does not compile is refused rather than proposed: it is not a thing
    // to ask somebody to read a diff of.
    {
        const auto before = host.checksRun;
        const auto result = dispatchTool ({ "1", "propose_script",
                                            R"({"source":"syntax error here"})" }, scriptScope);

        CHECK (result.proposal == std::nullopt);
        CHECK (result.content.contains ("does not compile"));
        CHECK (host.checksRun == before + 1);
    }

    {
        const auto result = dispatchTool ({ "1", "propose_script",
                                            R"({"source":"function on.note(n) end\n"})" }, scriptScope);

        CHECK (result.proposal.has_value());
        CHECK (result.proposal->kind == Proposal::Kind::script);
        CHECK (result.proposal->target == "script-1");
        CHECK (result.proposal->previousSource == host.existingScript);
        CHECK (result.proposal->hadPrevious);
        CHECK (result.proposal->summary.isNotEmpty());

        // Offered, not applied. Nothing about the host has changed.
        CHECK (host.patchDocument().getProperty ("nodes", {}).getArray()->size() == 3);
    }

    // Offered twice. A small model that loops does this, and a second identical card is
    // not a second decision for anybody to make.
    {
        const auto first = dispatchTool ({ "1", "propose_script",
                                           R"({"source":"function on.note(n) end\n"})" }, scriptScope);
        CHECK (first.proposal.has_value());

        std::vector<Proposal> offered { *first.proposal };
        auto withHistory = scriptScope;
        withHistory.offered = &offered;

        const auto again = dispatchTool ({ "2", "propose_script",
                                           R"({"source":"function on.note(n) end\n"})" }, withHistory);

        CHECK (again.proposal == std::nullopt);
        CHECK (again.content.contains ("already offered"));

        // Discarded is not offered: asking again after the person said no is reasonable.
        offered[0].discarded = true;
        const auto afterDiscard = dispatchTool ({ "3", "propose_script",
                                                  R"({"source":"function on.note(n) end\n"})" }, withHistory);
        CHECK (afterDiscard.proposal.has_value());
    }

    // A patch proposal that is the patch as it already is says so rather than offering a
    // card with nothing in it.
    {
        const auto document = juce::JSON::toString (host.patchDocument(), false);
        const auto result = dispatchTool ({ "1", "propose_patch", "{\"document\":" + document + "}" },
                                          patchScope);

        CHECK (result.proposal == std::nullopt);
        CHECK (result.content.startsWith ("error:"));
    }

    //==============================================================================
    // The fallback for a model that cannot call tools.
    {
        CHECK (extractFencedCode ("here you go:\n```lua\nfunction on.note(n) end\n```\nthat's it")
                   == "function on.note(n) end");
        CHECK (extractFencedCode ("no code here").isEmpty());
        CHECK (extractFencedCode ("```\nno language tag\n```") == "no language tag");
    }
}

//==============================================================================
void testReference()
{
    std::printf ("the reference index\n");

    Reference reference;

    CHECK (! reference.entries().empty());

    // Nothing is compiled in for the assistant's sake. The manual was, sliced into
    // sections, and the scripts in examples/ were too -- a hundred kilobytes of Lua in
    // every build. The API is in the system prompt whole, and what a tool is good for is
    // "show me one that was actually written", which the built-in nodes already are.
    //
    // Checked by kind rather than by name. The first version of this test asked only
    // whether the old manual section names were gone -- they were, because the manual had
    // quietly gone back to being one entry, which is worse than either. A name-shaped
    // check cannot see that; this can.
    for (const auto& entry : reference.entries())
    {
        CHECK (! entry.name.startsWith ("manual/"));
        CHECK (! entry.name.startsWith ("example/"));
        CHECK (entry.name.startsWith ("node/") || entry.name.startsWith ("skill/"));
    }

    CHECK (reference.find ("manual/scripting") == nullptr);
    CHECK (reference.find ("scripting") == nullptr);
    CHECK (reference.find ("example/arp") == nullptr);
    CHECK (reference.find ("arp") == nullptr);

    // Every node type mops ships with is readable, and it is the Lua the engine runs.
    CHECK (reference.find ("node/transpose") != nullptr);
    CHECK (reference.find ("node/transpose")->text.contains ("node.name"));

    // A model that asks for the last part of a name has asked a reasonable question.
    CHECK (reference.find ("transpose") == reference.find ("node/transpose"));
    CHECK (reference.find ("there-is-no-such-thing") == nullptr);

    // The index has to fit in a prompt beside everything else. It is one line per entry
    // by construction; this is the guard on that staying true.
    CHECK (approximateTokens (reference.index()) < 2000);

    // The invariant that makes `list_references` unnecessary, and the one whose failure
    // would look exactly like a model that cannot find anything: the index is the menu,
    // it is in the system prompt of every round, and **everything on it can be ordered**.
    // An index line naming something `find` cannot resolve would have the model asking
    // for it, being refused, and asking for the next one -- round after round, with no
    // way to tell from its side that the list it was handed was wrong.
    {
        auto listed = 0;

        for (const auto& line : juce::StringArray::fromLines (reference.index()))
        {
            const auto name = line.trim().upToFirstOccurrenceOf (" ", false, false);

            if (name.isEmpty())
                continue;

            ++listed;
            CHECK (reference.find (name) != nullptr);
        }

        // And the menu is the whole stock: an entry that exists but is not listed can
        // only be found by guessing, which is the same failure from the other end.
        CHECK (listed == (int) reference.entries().size());
    }
}

//==============================================================================
void testPromptBuilding()
{
    std::printf ("the system prompt\n");

    FakeHost host;
    Reference reference;

    PromptInputs inputs;
    inputs.reference = &reference;
    inputs.config.contextTokens = 8000;

    // Script scope carries the script and does not carry the patch.
    {
        inputs.scope = { ScopeKind::scriptNode, "script-1" };
        inputs.scriptSource = host.existingScript;

        const auto prompt = buildSystemPrompt (inputs);

        CHECK (prompt.contains ("A node emits what it produces"));
        CHECK (prompt.contains ("script-1"));
        CHECK (prompt.contains ("n.pitch + 12"));
        // The API is stated rather than offered: the whole of it, in the prompt, so an
        // ordinary script needs no round trip at all.
        CHECK (prompt.contains ("on.release(n)"));
        CHECK (prompt.contains ("emit.note_off"));
        CHECK (prompt.contains ("lookahead"));
        CHECK (prompt.contains ("thirty_second"));

        // The two that cost a whole afternoon between them.
        CHECK (prompt.contains ("read it **inside the handler**"));
        CHECK (prompt.contains ("A `return` leaves the handler"));

        // The sandbox, because it is the thing a model that has read a lot of Lua gets
        // wrong first.
        CHECK (prompt.contains ("no `require`"));
    }

    // Patch scope carries the document, and only the node types the patch actually uses
    // -- the whole catalogue is most of a small model's window.
    {
        PromptInputs patchInputs;
        patchInputs.reference = &reference;
        patchInputs.config.contextTokens = 8000;
        patchInputs.scope = { ScopeKind::patch, {} };
        patchInputs.patchDocument = host.patchDocument();
        patchInputs.catalogue = host.catalogue();

        const auto prompt = buildSystemPrompt (patchInputs);

        CHECK (prompt.contains ("midi.in"));
        CHECK (prompt.contains ("script-1"));
        CHECK (! prompt.contains ("Delays events."));

        // No MIDI has arrived, so the advice that an empty monitor is a routing problem
        // is in the prompt rather than waiting to be guessed at.
        CHECK (prompt.contains ("host routing problem"));
    }

    // The ceiling. A small window drops the scope layer rather than the rules, because
    // the rules are what makes an answer right.
    {
        PromptInputs tight;
        tight.reference = &reference;
        tight.config.contextTokens = 1600;
        tight.scope = { ScopeKind::scriptNode, "script-1" };
        tight.scriptSource = juce::String::repeatedString ("-- a very long script line\n", 400);

        const auto prompt = buildSystemPrompt (tight);

        CHECK (prompt.contains ("A node emits what it produces"));
        CHECK (prompt.contains ("truncated to fit the context ceiling"));
        CHECK (approximateTokens (prompt) < 4000);
    }
}

//==============================================================================
void testTrimming()
{
    std::printf ("fitting a conversation under the ceiling\n");

    const auto exchange = [] (const juce::String& question, int toolResultTokens)
    {
        std::vector<Message> made;

        Message user;
        user.role = Role::user;
        user.text = question;
        made.push_back (user);

        Message assistant;
        assistant.role = Role::assistant;
        assistant.toolCalls.push_back ({ "c", "read_reference", R"({"name":"scripting/generating"})" });
        made.push_back (assistant);

        Message result;
        result.role = Role::tool;
        result.toolCallId = "c";
        result.toolName = "read_reference";
        result.text = juce::String::repeatedString ("x", toolResultTokens * 4);
        made.push_back (result);

        return made;
    };

    // The bug this is here for: four manual sections read in one turn came to 2495 tokens
    // against a budget of 2529, so from the second round on the trimmer ate the very
    // sections the model had just read -- and it read them again, to the round limit.
    // Whatever the budget, the exchange being answered survives whole.
    {
        auto messages = exchange ("the old question", 300);

        for (const auto& message : exchange ("what I am asking now", 2000))
            messages.push_back (message);

        const auto result = trimHistory (messages, 800);

        CHECK (result.droppedSomething);
        CHECK (result.stillOver);
        CHECK (messages.size() == 3);
        CHECK (messages[0].role == Role::user);
        CHECK (messages[0].text == "what I am asking now");

        // And the tool result is still there, which is the whole point: without it the
        // next round asks for the same section again.
        CHECK (messages[2].role == Role::tool);
        CHECK (messages[2].text.length() == 8000);
    }

    // Whole exchanges, never half: a tool result whose call has gone is an answer to a
    // question nothing asked, and several providers reject the request for it.
    {
        auto messages = exchange ("one", 400);

        for (const auto& message : exchange ("two", 400))
            messages.push_back (message);

        for (const auto& message : exchange ("three", 400))
            messages.push_back (message);

        trimHistory (messages, 900);

        CHECK (! messages.empty());
        CHECK (messages.front().role == Role::user);

        // No orphans anywhere.
        for (size_t i = 0; i < messages.size(); ++i)
            if (messages[i].role == Role::tool)
                CHECK (i > 0 && ! messages[i - 1].toolCalls.empty());
    }

    // Room enough: nothing is touched.
    {
        auto messages = exchange ("plenty of room", 100);
        const auto before = messages.size();

        const auto result = trimHistory (messages, 100000);

        CHECK (! result.droppedSomething);
        CHECK (! result.stillOver);
        CHECK (messages.size() == before);
    }
}

//==============================================================================
void testPatchDiff()
{
    std::printf ("what a proposal says about itself\n");

    const auto before = juce::JSON::parse (R"({"version":1,
        "nodes":[{"id":"in","type":"midi.in","position":{"x":0,"y":0},"params":{}},
                 {"id":"out","type":"midi.out","position":{"x":200,"y":0},"params":{}}],
        "connections":[{"from":"in","fromPort":0,"to":"out","toPort":0}]})");

    const auto after = juce::JSON::parse (R"({"version":1,
        "nodes":[{"id":"in","type":"midi.in","position":{"x":0,"y":0},"params":{}},
                 {"id":"delay-1","type":"delay","position":{"x":100,"y":0},"params":{"time":0.5}},
                 {"id":"out","type":"midi.out","position":{"x":200,"y":0},"params":{}}],
        "connections":[{"from":"in","fromPort":0,"to":"delay-1","toPort":0},
                       {"from":"delay-1","fromPort":0,"to":"out","toPort":0}]})");

    const auto forwards = describePatchChange (before, after);

    CHECK (forwards.contains ("adds a delay node (delay-1)"));
    CHECK (forwards.contains ("connects in → delay-1"));
    CHECK (forwards.contains ("disconnects in → out"));

    const auto backwards = describePatchChange (after, before);
    CHECK (backwards.contains ("removes the delay node (delay-1)"));

    CHECK (describePatchChange (before, before).isEmpty());

    // A parameter change reads as one, and a script body -- which is the one value not
    // worth printing -- reads as a rewrite.
    {
        const auto changed = juce::JSON::parse (R"({"version":1,
            "nodes":[{"id":"delay-1","type":"delay","position":{"x":0,"y":0},"params":{"time":1.0}}],
            "connections":[]})");
        const auto original = juce::JSON::parse (R"({"version":1,
            "nodes":[{"id":"delay-1","type":"delay","position":{"x":0,"y":0},"params":{"time":0.5}}],
            "connections":[]})");

        CHECK (describePatchChange (original, changed).contains ("sets delay-1's time to 1"));
    }

    CHECK (describeScriptChange ("a\nb\nc", "a\nB\nc").contains ("first difference at line 2"));
    CHECK (describeScriptChange ("same", "same").isEmpty());
    CHECK (describeScriptChange ("", "one\ntwo").contains ("writes 2 lines"));

    // Port changes on multi-output nodes and removed parameters are reported too.
    {
        const auto portZero = juce::JSON::parse (R"({"version":1,
            "nodes":[{"id":"sp","type":"split","position":{"x":0,"y":0},"params":{"point":60}},
                     {"id":"out","type":"midi.out","position":{"x":200,"y":0},"params":{}}],
            "connections":[{"from":"sp","fromPort":0,"to":"out","toPort":0}]})");
        const auto portOne = juce::JSON::parse (R"({"version":1,
            "nodes":[{"id":"sp","type":"split","position":{"x":0,"y":0},"params":{}},
                     {"id":"out","type":"midi.out","position":{"x":200,"y":0},"params":{}}],
            "connections":[{"from":"sp","fromPort":1,"to":"out","toPort":0}]})");

        const auto diff = describePatchChange (portZero, portOne);
        CHECK (diff.contains ("connects sp:1 → out"));
        CHECK (diff.contains ("disconnects sp → out"));
        CHECK (diff.contains ("resets sp's point"));
    }
}

//==============================================================================
void testConfigAndCredentials()
{
    std::printf ("configuration, and where the key is not\n");

    const auto directory = makeTempDirectory ("config");

    AiConfig config;
    config.directory = directory;
    config.endpoint = "https://api.openai.com/v1";
    config.model = "a-model";

    // No key and a hosted endpoint is not configured: it would fail on the first turn,
    // and saying so before the assistant appears is better than after.
    CHECK (! config.isConfigured());
    CHECK (! config.isLocal());

    // A model on this machine needs no key, and demanding one would be the plugin
    // insisting on a secret to talk to a program on the same disk.
    {
        auto local = config;
        local.endpoint = "http://localhost:1234/v1";
        CHECK (local.isLocal());
        CHECK (local.isConfigured());

        local.endpoint = "http://192.168.1.40:1234/v1";
        CHECK (local.isLocal());

        local.endpoint = "https://openrouter.ai/api/v1";
        CHECK (! local.isLocal());
    }

    //==============================================================================
    // The three places a key can come from, in the order they are looked for. Explicit
    // configuration wins over the one mops stores, because somebody who points at a file
    // means it.
    {
        AiConfig::writeStoredKey ("stored-key", directory);
        CHECK (config.key() == "stored-key");
        CHECK (config.keySource() == "stored");
        CHECK (config.isConfigured());

        const auto keyFile = directory.getChildFile ("elsewhere.key");
        keyFile.replaceWithText ("file-key\n");   // a trailing newline is the ordinary case

        auto pointed = config;
        pointed.keyFile = keyFile.getFullPathName();
        CHECK (pointed.key() == "file-key");
        CHECK (pointed.keySource() == "file");
    }

    //==============================================================================
    // Written down and read back, and the key is not in what was written down.
    {
        AiConfig::write (config, directory);

        const auto text = AiConfig::settingsFile (directory).loadFileAsString();
        CHECK (! text.contains ("stored-key"));

        const auto read = AiConfig::read (directory);
        CHECK (read.endpoint == config.endpoint);
        CHECK (read.model == config.model);
        CHECK (read.directory == directory);
    }

    //==============================================================================
    // What crosses to the web view. Key isolation rests on this invariant: the panel
    // can say there is a key and where it came from, and can never read it.
    {
        const auto exported = config.toVar();

        CHECK (! juce::JSON::toString (exported, true).contains ("stored-key"));
        CHECK (static_cast<bool> (exported.getProperty ("hasKey", false)));
        CHECK (exported.getProperty ("keySource", "").toString() == "stored");

        // And nothing the web view sends back can set one by the back door.
        auto* smuggled = new juce::DynamicObject();
        smuggled->setProperty ("endpoint", "http://localhost:1234/v1");
        smuggled->setProperty ("model", "m");
        smuggled->setProperty ("key", "smuggled-key");

        auto parsed = AiConfig::fromVar (juce::var (smuggled));
        parsed.directory = juce::File();
        CHECK (parsed.key().isEmpty());
    }

    // A settings file that has gone bad costs an endpoint, not the editor.
    {
        AiConfig::settingsFile (directory).replaceWithText ("{ this is not json");
        const auto read = AiConfig::read (directory);
        CHECK (read.endpoint.isEmpty());
        CHECK (! read.isConfigured());
    }

    directory.getParentDirectory().deleteRecursively();
}

//==============================================================================
void testChatStore()
{
    std::printf ("conversations on disk\n");

    const auto directory = makeTempDirectory ("chats");
    const ChatStore store (directory);

    const Scope patchScope { ScopeKind::patch, {} };
    const Scope nodeScope { ScopeKind::scriptNode, "script-1" };
    const Scope libraryScope { ScopeKind::libraryScript, "user.arp" };

    // A library script's conversation is about a node type rather than about any one
    // patch, so its id does not carry the patch's.
    CHECK (ChatStore::idFor ("abc", patchScope) == "abc");
    CHECK (ChatStore::idFor ("abc", nodeScope) == "abc-node-script-1");
    CHECK (ChatStore::idFor ("abc", libraryScope) == "script-user.arp");
    CHECK (ChatStore::idFor ("def", libraryScope) == ChatStore::idFor ("abc", libraryScope));

    // Scope keys survive the round trip across the bridge to the UI.
    CHECK (Scope::fromKey (nodeScope.key()) == nodeScope);
    CHECK (Scope::fromKey (libraryScope.key()) == libraryScope);
    CHECK (Scope::fromKey (patchScope.key()) == patchScope);
    CHECK (Scope::fromKey ("nonsense") == patchScope);

    //==============================================================================
    // An unknown id is a new conversation, never an error.
    {
        const auto fresh = store.load ("nothing-here", patchScope);
        CHECK (fresh.messages.empty());
        CHECK (fresh.id == "nothing-here");
    }

    Chat chat;
    chat.id = ChatStore::idFor ("abc", nodeScope);
    chat.scope = nodeScope;

    Message user;
    user.role = Role::user;
    user.text = "make it swing";
    user.selection = "n.pitch = n.pitch + 12";
    chat.messages.push_back (user);

    Message assistant;
    assistant.role = Role::assistant;
    assistant.text = "right";
    assistant.toolCalls.push_back ({ "call_a", "check_script", "{\"source\":\"x\"}" });
    chat.messages.push_back (assistant);

    Message toolReply;
    toolReply.role = Role::tool;
    toolReply.toolCallId = "call_a";
    toolReply.toolName = "check_script";
    toolReply.text = "ok";
    chat.messages.push_back (toolReply);

    Proposal proposal;
    proposal.id = "p1";
    proposal.target = "script-1";
    proposal.source = "function on.note(n) end";
    proposal.previousSource = "old";
    proposal.hadPrevious = true;
    proposal.accepted = true;
    chat.proposals.push_back (proposal);

    store.save (chat);

    {
        const auto loaded = store.load (chat.id, nodeScope);

        CHECK (loaded.messages.size() == 3);
        CHECK (loaded.messages[0].selection == "n.pitch = n.pitch + 12");
        CHECK (loaded.messages[1].toolCalls.size() == 1);
        CHECK (loaded.messages[1].toolCalls[0].id == "call_a");
        CHECK (loaded.messages[2].toolCallId == "call_a");
        CHECK (loaded.proposals.size() == 1);
        CHECK (loaded.proposals[0].accepted);
        CHECK (loaded.proposals[0].previousSource == "old");

        // Mid-turn state is not conversation and is not stored: a running flag on disk
        // would come back as a turn that never finishes.
        CHECK (! loaded.running);
        CHECK (loaded.partial.isEmpty());
    }

    //==============================================================================
    // Duplicating a plugin instance in the DAW copies the state, so both instances would
    // arrive holding the same id. The copy takes the conversation with it.
    {
        Chat patchChat;
        patchChat.id = "abc";
        patchChat.scope = patchScope;
        patchChat.messages.push_back (user);
        store.save (patchChat);

        store.copyPatch ("abc", "xyz");

        CHECK (store.load ("xyz", patchScope).messages.size() == 1);
        CHECK (store.load ("xyz-node-script-1", nodeScope).messages.size() == 3);

        // The library script's is deliberately not copied: it belongs to the node type,
        // and a second instance is still talking about the same script.
        CHECK (! directory.getChildFile ("chats").getChildFile ("xyzscript-user.arp.json").existsAsFile());
    }

    //==============================================================================
    // A node id is not bounded by anything, and it becomes a file name. What matters is
    // not that it is shortened but that the id and the file agree afterwards: `list`
    // hands its stems to the settings screen and they come back to `remove`.
    {
        const juce::String longType { "arpeggiator_with_swing_ratchets_and_a_very_long_name_indeed" };
        const Scope longOne { ScopeKind::scriptNode, longType + "_a1b2c3" };
        const Scope longTwo { ScopeKind::scriptNode, longType + "_d4e5f6" };

        const auto idOne = ChatStore::idFor ("abc", longOne);
        const auto idTwo = ChatStore::idFor ("abc", longTwo);

        // The unique part of a node id is at its end, so plain truncation would have
        // given every node of this type one shared conversation.
        CHECK (idOne != idTwo);

        Chat first;
        first.id = idOne;
        first.scope = longOne;
        first.messages.push_back (user);
        store.save (first);

        CHECK (store.load (idOne, longOne).messages.size() == 1);
        CHECK (store.load (idTwo, longTwo).messages.empty());

        // The id round-trips through the file name. Before, `fileFor` capped the composed
        // id, so the stem `list` reported was not an id anything else knew.
        const auto listed = store.list();
        auto found = false;

        for (const auto& entry : *listed.getArray())
            if (entry.getProperty ("id", "").toString() == idOne)
                found = true;

        CHECK (found);

        store.remove (idOne);
        CHECK (store.load (idOne, longOne).messages.empty());
    }

    //==============================================================================
    {
        const auto listed = store.list();
        CHECK (listed.getArray() != nullptr && listed.getArray()->size() >= 3);

        store.remove ("xyz");
        CHECK (store.load ("xyz", patchScope).messages.empty());
    }

    directory.getParentDirectory().deleteRecursively();
}

void testLocalEndpointDetection()
{
    std::printf ("local endpoints are told apart from internet ones\n");

    // Keep this table in sync with `ui/src/ai.test.ts`.
    const struct { const char* endpoint; bool expectedLocal; } cases[] = {
        { "",                            false },
        { "http://localhost:1234/v1",    true  },
        { "localhost:1234/v1",           true  },
        { "http://127.0.0.1:11434/v1",   true  },
        { "http://[::1]:1234/v1",        true  },
        { "http://studio.local:8080/v1", true  },
        { "http://10.0.0.5:8080/v1",     true  },
        { "http://192.168.1.42:1234/v1", true  },
        { "http://172.16.0.1:1234/v1",   true  },
        { "http://172.31.255.1:1234/v1", true  },
        { "http://172.32.0.1:1234/v1",   false },
        { "https://api.openai.com/v1",   false },
        { "https://openrouter.ai/api/v1", false },
    };

    for (const auto& entry : cases)
    {
        AiConfig cfg;
        cfg.endpoint = entry.endpoint;
        CHECK (cfg.isLocal() == entry.expectedLocal);
    }
}

void testNegativeToolCallIndexIsIgnored()
{
    std::printf ("a negative tool-call index is ignored safely\n");

    ToolCallAssembler assembler;
    assembler.feedDelta (juce::JSON::parse (R"([{"index":-1,"function":{"name":"bad","arguments":"{}"}},
                                                {"index":0,"function":{"name":"good","arguments":"{}"}}])"));
    const auto calls = assembler.take();
    CHECK (calls.size() == 1 && calls[0].name == "good");
}

void testCatalogToolIncludesSignalsAndChoices()
{
    std::printf ("get_catalog keeps signal ports and choice options\n");

    struct CatalogHost final : ToolHost
    {
        juce::var patchDocument() override { return {}; }
        juce::var catalogue() override
        {
            return juce::JSON::parse (R"({"nodeTypes":[{
                "type":"listen","name":"Listen","category":"Control","description":"listens","role":"normal",
                "inputs":[{"name":"in"}],"outputs":[{"name":"out"}],
                "inlets":[{"name":"gate"}],"outlets":[{"name":"held"},{"name":"pace"}],
                "parameters":[{"id":"mode","name":"Mode","type":"choice","choices":["fast","slow"]}]
            }]})");
        }
        juce::var status() override { return {}; }
        juce::String scriptSource (const juce::String&, juce::String&) override { return {}; }
        juce::String checkScriptSource (const juce::String&) override { return {}; }
    };

    CatalogHost host;
    AiConfig patchCfg;
    patchCfg.patchScopeEnabled = true;
    ToolContext ctx { Scope { ScopeKind::patch, {} }, &host, nullptr, patchCfg };
    const auto catResult = dispatchTool ({ "1", "get_catalog", "{}" }, ctx);
    CHECK (catResult.content.contains ("\"inlets\": \"gate\""));
    CHECK (catResult.content.contains ("\"outlets\": \"held, pace\""));
    CHECK (catResult.content.contains ("\"fast\""));
    CHECK (catResult.content.contains ("\"slow\""));
}

void testStreamingHttpErrorPreservesSseErrorMessage()
{
    std::printf ("an SSE error frame on a non-2xx response is not overwritten\n");

    ReplayTransport transport (
        juce::StringArray { R"(data: {"error":{"message":"context window exceeded"}})" "\n\n" },
        400);
    OpenAiClient client (transport);

    ChatRequest request;
    request.config.endpoint = "http://localhost:1234/v1";
    request.config.model = "test";
    request.config.streaming = true;

    const auto result = client.send (request, {});
    CHECK (result.error.contains ("context window exceeded"));
}

} // anonymous namespace

//==============================================================================
int main()
{
    std::printf ("mops assistant tests\n\n");

    testSseParsing();
    testStreamingClient();
    testTools();
    testReference();
    testPromptBuilding();
    testTrimming();
    testPatchDiff();
    testConfigAndCredentials();
    testChatStore();
    testLocalEndpointDetection();
    testNegativeToolCallIndexIsIgnored();
    testCatalogToolIncludesSignalsAndChoices();
    testStreamingHttpErrorPreservesSseErrorMessage();

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
