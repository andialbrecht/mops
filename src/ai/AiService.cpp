#include "AiService.h"

#include "PatchDiff.h"
#include "PromptBuilder.h"

#include <algorithm>
#include <set>

namespace mops::ai
{

namespace
{

/** Patch ids held open by a live instance in this process.

    Duplicating a plugin in the DAW copies the state, so two instances would arrive
    holding the same id and write over each other's conversation. Across two hosts at
    once this is unhandled, and as far as anyone can tell not worth handling. */
juce::CriticalSection& liveIdLock()
{
    static juce::CriticalSection lock;
    return lock;
}

std::set<juce::String>& liveIds()
{
    static std::set<juce::String> ids;
    return ids;
}

juce::var toolCallSummary (const ToolCall& call)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("name", call.name);
    object->setProperty ("arguments", call.arguments.substring (0, 400));
    return juce::var (object);
}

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

juce::var messageToVar (const Message& message)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("role", roleName (message.role));
    object->setProperty ("text", message.text);
    object->setProperty ("reasoning", message.reasoning);
    object->setProperty ("selection", message.selection);
    object->setProperty ("toolName", message.toolName);
    object->setProperty ("proposalId", message.proposalId);

    juce::Array<juce::var> calls;

    for (const auto& call : message.toolCalls)
        calls.add (toolCallSummary (call));

    object->setProperty ("toolCalls", calls);
    return juce::var (object);
}

juce::var proposalToVar (const Proposal& proposal)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", proposal.id);
    object->setProperty ("kind", proposal.kind == Proposal::Kind::patch ? "patch" : "script");
    object->setProperty ("target", proposal.target);
    object->setProperty ("summary", proposal.summary);
    object->setProperty ("source", proposal.source);
    object->setProperty ("previousSource", proposal.previousSource);
    object->setProperty ("accepted", proposal.accepted);
    object->setProperty ("discarded", proposal.discarded);
    object->setProperty ("undone", proposal.undone);

    // One level of undo, offered exactly once, and only while there is something to put
    // back. It is not a general undo stack and does not pretend to be one.
    object->setProperty ("canUndo", proposal.accepted && ! proposal.undone && proposal.hadPrevious);
    return juce::var (object);
}

/** What the user actually sent, with what they had marked folded into it. Kept apart in
    the store -- the two are different things and the panel draws them differently -- and
    joined here because the model wants one message. */
juce::String messageTextForWire (const Message& message)
{
    if (message.selection.isEmpty())
        return message.text;

    return message.text
         + "\n\nThe part I have marked in the editor, which is the part to work on:\n\n```lua\n"
         + message.selection + "\n```";
}

} // anonymous namespace

//==============================================================================
AiService::AiService (AiHost& hostToUse, const juce::File& directory,
                      std::unique_ptr<HttpTransport> customTransport)
    : juce::Thread ("mops assistant"),
      host (hostToUse),
      dataDirectory (directory),
      store (directory),
      reference (Reference::userSkillsDirectory (directory)),
      transport (customTransport != nullptr ? std::move (customTransport)
                                            : std::make_unique<JuceHttpTransport>()),
      client (*transport)
{
    config = AiConfig::read (directory);
    startThread();
}

AiService::~AiService()
{
    alive->store (false, std::memory_order_release);
    cancelRequested = true;
    activeGeneration.store (-1, std::memory_order_release);
    signalThreadShouldExit();

    // The worker may be inside a blocking read. Cancelling the stream is what makes this
    // destructor finish now rather than at the connection timeout.
    transport->cancel();
    wakeUp.signal();
    stopThread (5000);

    const juce::ScopedLock lock (liveIdLock());
    liveIds().erase (patchId);
}

//==============================================================================
bool AiService::isAvailable() const
{
    return config.isConfigured();
}

juce::var AiService::configToVar() const
{
    auto value = config.toVar();

    if (auto* object = value.getDynamicObject())
    {
        object->setProperty ("skillsPath", Reference::userSkillsDirectory (dataDirectory).getFullPathName());
        object->setProperty ("chatsPath", store.directory().getFullPathName());
    }

    return value;
}

void AiService::setConfig (const juce::var& value, const juce::String& newKey, bool keyProvided)
{
    auto updated = AiConfig::fromVar (value);
    updated.directory = dataDirectory;

    // The key travels by itself and is written by itself. Nothing that reaches the web
    // view ever carries it, in either direction but this one.
    if (keyProvided)
        AiConfig::writeStoredKey (newKey, dataDirectory);

    AiConfig::write (updated, dataDirectory);
    config = updated;
}

//==============================================================================
void AiService::adoptPatchChatId (const juce::String& id)
{
    const juce::ScopedLock lock (liveIdLock());

    liveIds().erase (patchId);

    if (id.isEmpty())
    {
        patchId = ChatStore::makePatchId();
        liveIds().insert (patchId);
        return;
    }

    if (liveIds().count (id) == 0)
    {
        patchId = id;
        liveIds().insert (patchId);
        return;
    }

    // Somebody duplicated the instance. The copy gets its own id and its own copy of the
    // conversation, so both sides keep what was said and neither overwrites the other.
    patchId = ChatStore::makePatchId();
    liveIds().insert (patchId);
    chats.clear();
    store.copyPatch (id, patchId);
}

juce::String AiService::idFor (const Scope& scope) const
{
    return ChatStore::idFor (patchId, scope);
}

Chat& AiService::chatFor (const Scope& scope)
{
    const auto id = idFor (scope);
    const auto existing = chats.find (id);

    if (existing != chats.end())
        return existing->second;

    return chats.emplace (id, store.load (id, scope)).first->second;
}

void AiService::saveChat (const Chat& chat)
{
    store.save (chat);
}

//==============================================================================
juce::var AiService::chatToVar (const Scope& scope)
{
    const auto& chat = chatFor (scope);

    juce::Array<juce::var> messages;

    for (const auto& message : chat.messages)
        messages.add (messageToVar (message));

    juce::Array<juce::var> proposals;

    for (const auto& proposal : chat.proposals)
        proposals.add (proposalToVar (proposal));

    auto* object = new juce::DynamicObject();
    object->setProperty ("id", chat.id);
    object->setProperty ("scope", scope.key());
    object->setProperty ("messages", messages);
    object->setProperty ("proposals", proposals);
    object->setProperty ("running", chat.running);
    object->setProperty ("partial", chat.partial);
    object->setProperty ("partialReasoning", chat.partialReasoning);
    object->setProperty ("activity", chat.activity);
    object->setProperty ("error", chat.error);
    object->setProperty ("promptTokens", chat.promptTokens);
    object->setProperty ("completionTokens", chat.completionTokens);
    object->setProperty ("elapsedMs", chat.elapsedMs);
    object->setProperty ("endpoint", config.endpoint);
    object->setProperty ("model", config.model);
    object->setProperty ("local", config.isLocal());
    object->setProperty ("busy", turn.active && ! (turn.scope == scope));

    return juce::var (object);
}

void AiService::notify (const Scope& scope)
{
    if (onChange == nullptr)
        return;

    onChange (chatToVar (scope));
}

//==============================================================================
void AiService::send (const Scope& scope, const juce::String& text, const juce::String& selection)
{
    auto& chat = chatFor (scope);

    if (turn.active)
    {
        // Refused rather than queued: by the time the first answer lands, what the second
        // question should say has probably changed.
        chat.error = "the assistant is still answering. Stop that turn first.";
        notify (scope);
        return;
    }

    if (! config.isConfigured())
    {
        chat.error = "the assistant is not configured.";
        notify (scope);
        return;
    }

    // The backstop for "let it see the whole patch" being off. The editor already leaves
    // the patch scope off the list when it is, but the setting is about what leaves this
    // machine, and a promise like that is not one the UI should be the only keeper of.
    if (scope.kind == ScopeKind::patch && ! config.patchScopeEnabled)
    {
        chat.error = "the assistant is set to scripts only. Turn on \"let it see the whole "
                     "patch\" in its settings to ask about the patch.";
        notify (scope);
        return;
    }

    Message message;
    message.role = Role::user;
    message.text = text;
    message.selection = selection;
    chat.messages.push_back (message);

    chat.running = true;
    chat.error.clear();
    chat.partial.clear();
    chat.activity = "thinking";
    chat.promptTokens = chat.completionTokens = chat.elapsedMs = 0;

    saveChat (chat);

    turn = { scope, 0, true, false, {}, false, ++lastGeneration };
    activeGeneration.store (turn.generation, std::memory_order_release);
    overBudget = false;
    cancelRequested = false;
    transport->resume();
    turnStartedAt = juce::Time::getMillisecondCounter();

    notify (scope);
    startRound();
}

void AiService::cancel()
{
    if (! turn.active)
        return;

    cancelRequested = true;
    transport->cancel();
}

void AiService::clearChat (const Scope& scope)
{
    auto& chat = chatFor (scope);

    if (turn.active && turn.scope == scope)
    {
        // Cancelling only asks the worker to stop, and it is somewhere in a socket read
        // when it is asked. Whatever it comes back with belongs to a conversation that no
        // longer exists, so the turn is abandoned here rather than waited for: the
        // generation moves on, and `finishRound` drops what arrives against the old one.
        cancel();

        turn.active = false;
        ++lastGeneration;
        activeGeneration.store (lastGeneration, std::memory_order_release);
        chat.running = false;
    }

    chat.messages.clear();
    chat.proposals.clear();
    chat.partial.clear();
    chat.error.clear();
    chat.activity.clear();

    saveChat (chat);
    notify (scope);
}

//==============================================================================
ChatRequest AiService::buildRequest (const Scope& scope)
{
    auto& chat = chatFor (scope);

    PromptInputs inputs;
    inputs.scope = scope;
    inputs.config = config;
    inputs.reference = &reference;

    if (scope.isScript())
    {
        juce::String error;
        inputs.scriptSource = host.scriptSource (scope.target, error);
    }
    else
    {
        inputs.patchDocument = host.patchDocument();
        inputs.catalogue = host.catalogue();
    }

    const auto status = host.status();

    if (auto* scripts = status.getProperty ("scripts", {}).getArray())
    {
        for (const auto& entry : *scripts)
        {
            const auto error = entry.getProperty ("error", "").toString();

            if (error.isEmpty())
                continue;

            const auto nodeId = entry.getProperty ("nodeId", "").toString();

            if (scope.kind == ScopeKind::scriptNode && nodeId != scope.target)
                continue;

            inputs.liveError << (inputs.liveError.isEmpty() ? "" : "; ") << nodeId << ": " << error;
        }
    }

    if (auto* logs = status.getProperty ("logs", {}).getArray())
    {
        for (const auto& entry : *logs)
        {
            if (entry.isString())
                inputs.logs.add (entry.toString());
            else if (entry.getDynamicObject() != nullptr)
                inputs.logs.add (entry.getProperty ("nodeId", "").toString() + ": "
                                 + entry.getProperty ("message", "").toString());
        }
    }

    inputs.midiArriving = static_cast<int> (status.getProperty ("midiEvents", 0)) > 0;

    ChatRequest request;
    request.config = config;
    request.system = buildSystemPrompt (inputs);

    ToolContext context { scope, &host, &reference, config };

    if (config.toolsEnabled)
        request.tools = toolSchemas (context);

    //==============================================================================
    // The history, trimmed from the front to fit. What is left out is the beginning of
    // the conversation, which is the least of it -- the system prompt carries the rules
    // and the scope carries the state, so an old exchange is the only thing that can go.
    auto messages = chat.messages;

    // An assistant turn that produced only thinking is kept in the conversation -- it is
    // what the panel shows to explain the pause -- and is nothing to the model but an
    // empty message. Some servers reject one outright.
    messages.erase (std::remove_if (messages.begin(), messages.end(),
                                    [] (const Message& message)
                                    {
                                        return message.role == Role::assistant
                                            && message.toolCalls.empty()
                                            && message.text.trim().isEmpty();
                                    }),
                    messages.end());

    for (auto& message : messages)
        if (message.role == Role::user)
            message.text = messageTextForWire (message);

    const auto budget = juce::jmax (500, config.contextTokens
                                             - approximateTokens (request.system)
                                             - config.maxTokens);

    const auto trimmed = trimHistory (messages, budget);

    if (trimmed.droppedSomething)
        request.system << "\n\nEarlier exchanges in this conversation were left out to fit the "
                          "context ceiling. What remains is the current one, whole.";

    overBudget = trimmed.stillOver;

    request.messages = std::move (messages);
    return request;
}

void AiService::startRound()
{
    const auto scope = turn.scope;

    {
        const juce::ScopedLock lock (pendingLock);
        pending = buildRequest (scope);
        pendingGeneration = turn.generation;
    }

    wakeUp.signal();
}

//==============================================================================
void AiService::run()
{
    while (! threadShouldExit())
    {
        wakeUp.wait (-1);

        if (threadShouldExit())
            return;

        ChatRequest request;
        int generation = 0;

        {
            const juce::ScopedLock lock (pendingLock);
            request = pending;
            generation = pendingGeneration;
        }

        if (request.config.model.isEmpty())
            continue;

        LlmCallbacks callbacks;
        callbacks.shouldContinue = [this, generation]
        {
            return ! threadShouldExit()
                && activeGeneration.load (std::memory_order_acquire) == generation
                && ! cancelRequested.load (std::memory_order_acquire);
        };

        const auto token = alive;

        callbacks.onReasoning = [this, token, generation] (const juce::String& delta)
        {
            juce::MessageManager::callAsync ([this, token, delta, generation]
            {
                if (token->load (std::memory_order_acquire) && turn.generation == generation)
                {
                    auto& chat = chatFor (turn.scope);
                    chat.partialReasoning += delta;
                    chat.activity = "thinking";

                    const auto now = juce::Time::getMillisecondCounter();

                    if (now - lastNotifyAt < 100)
                        return;

                    lastNotifyAt = now;
                    notify (turn.scope);
                }
            });
        };

        callbacks.onText = [this, token, generation] (const juce::String& delta)
        {
            juce::MessageManager::callAsync ([this, token, delta, generation]
            {
                if (token->load (std::memory_order_acquire) && turn.generation == generation)
                {
                    auto& chat = chatFor (turn.scope);
                    chat.partial += delta;
                    chat.activity = "writing";

                    // Ten times a second at most. Every one of these carries the whole
                    // conversation -- proposals, scripts and all -- across the bridge and
                    // through a JSON parse, and text arriving faster than it can be read
                    // buys nothing for it.
                    const auto now = juce::Time::getMillisecondCounter();

                    if (now - lastNotifyAt < 100)
                        return;

                    lastNotifyAt = now;
                    notify (turn.scope);
                }
            });
        };

        auto result = client.send (request, callbacks);

        juce::MessageManager::callAsync ([this, token, result, generation]
        {
            if (token->load (std::memory_order_acquire))
                finishRound (result, generation);
        });
    }
}

//==============================================================================
void AiService::finishRound (LlmResult result, int generation)
{
    // Not the turn that is running now: it was cleared away, or replaced by one asked
    // while this one was still unwinding out of a socket read. Its answer is about a
    // conversation that no longer exists, and writing it here would put a message into a
    // chat somebody had just emptied.
    if (! turn.active || turn.generation != generation)
        return;

    const auto scope = turn.scope;
    auto& chat = chatFor (scope);

    chat.partial.clear();
    chat.partialReasoning.clear();
    chat.elapsedMs = (int) (juce::Time::getMillisecondCounter() - turnStartedAt);

    if (result.promptTokens > 0)
        chat.promptTokens = result.promptTokens;

    if (result.completionTokens > 0)
        chat.completionTokens += result.completionTokens;

    const auto stop = [&] (const juce::String& why)
    {
        chat.running = false;
        chat.activity.clear();
        chat.error = why;
        turn.active = false;
        saveChat (chat);
        notify (scope);
    };

    if (cancelRequested.load())
    {
        // What arrived before the stop is kept: it is the model's answer as far as it
        // got, and throwing it away would be the second thing to go wrong.
        if (result.text.isNotEmpty())
        {
            Message message;
            message.role = Role::assistant;
            message.text = result.text;
            chat.messages.push_back (message);
        }

        stop ({});
        return;
    }

    if (result.error.isNotEmpty())
    {
        stop (result.error);
        return;
    }

    Message assistant;
    assistant.role = Role::assistant;
    assistant.text = result.text;
    assistant.reasoning = result.reasoning;
    assistant.toolCalls = result.toolCalls;

    // The model stopped because it ran out of room, not because it had finished. That is
    // a setting rather than a mistake, and it has to be said in those words: a script of
    // any size arrives inside a tool call's arguments, so the first thing a low ceiling
    // breaks is the JSON, and the error that reaches the surface without this is "the
    // arguments were not a JSON object" -- true, and no help at all.
    const auto ranOutOfRoom = result.finishReason == "length";

    const auto tooSmall = "the model stopped at the answer limit of "
                        + juce::String (config.maxTokens)
                        + " tokens, part way through what it was writing. Raise 'Answer length' "
                          "in the assistant's settings -- rewriting a long script needs room for "
                          "the whole of it.";

    //==============================================================================
    if (! result.toolCalls.empty())
    {
        if (turn.round >= maxRounds)
        {
            chat.messages.push_back (assistant);

            // Reading the same section twice in one turn is not a confused model. It is a
            // model that cannot see what it read, and the reason is nearly always that the
            // context ceiling threw it away between rounds -- so say that, with the number
            // to change, rather than only that it went round eight times.
            stop (turn.readSomethingTwice || overBudget
                      ? "the assistant read the same thing more than once and never finished. "
                        "That happens when the context ceiling is too low to hold what it has "
                        "read: it is dropped between rounds, so it reads it again. Raise "
                        "'Context' in the settings -- it is " + juce::String (config.contextTokens)
                        + " tokens now, and one node's source can be a thousand on its own."
                      : "the assistant went round " + juce::String (maxRounds)
                        + " times without finishing.");
            return;
        }

        chat.messages.push_back (assistant);

        ToolContext context { scope, &host, &reference, config, &chat.proposals };
        juce::StringArray activity;
        auto anyToolFailed = false;

        for (const auto& call : result.toolCalls)
        {
            if (call.name == "read_reference")
            {
                const auto name = juce::JSON::parse (call.arguments).getProperty ("name", "").toString();

                if (turn.referencesRead.contains (name))
                    turn.readSomethingTwice = true;
                else
                    turn.referencesRead.add (name);
            }

            auto outcome = dispatchTool (call, context);
            anyToolFailed = anyToolFailed || outcome.content.startsWith ("error:");

            Message toolMessage;
            toolMessage.role = Role::tool;
            toolMessage.toolCallId = call.id;
            toolMessage.toolName = call.name;
            toolMessage.text = outcome.content;

            if (outcome.proposal.has_value())
            {
                auto proposal = *outcome.proposal;
                proposal.id = "p" + juce::String ((int) chat.proposals.size() + 1);
                toolMessage.proposalId = proposal.id;
                chat.proposals.push_back (proposal);
            }

            chat.messages.push_back (toolMessage);
            activity.add (outcome.summary);
        }

        chat.activity = activity.joinIntoString ("; ");

        // Going round again would ask the same model for the same thing under the same
        // ceiling, and cost another two minutes to fail the same way. Stopping here and
        // naming the setting is the honest answer.
        if (ranOutOfRoom && anyToolFailed)
        {
            stop (tooSmall);
            return;
        }

        ++turn.round;

        saveChat (chat);
        notify (scope);
        startRound();
        return;
    }

    //==============================================================================
    // No tool calls. With tools switched off -- which is how a small local model has to
    // be run -- a fenced Lua block in the answer is the proposal.
    if (! config.toolsEnabled && scope.isScript())
    {
        if (const auto code = extractFencedCode (result.text); code.isNotEmpty())
        {
            if (const auto problem = host.checkScriptSource (code); problem.isEmpty())
            {
                juce::String error;
                const auto previous = host.scriptSource (scope.target, error);

                Proposal proposal;
                proposal.id = "p" + juce::String ((int) chat.proposals.size() + 1);
                proposal.kind = Proposal::Kind::script;
                proposal.target = scope.target;
                proposal.source = code;
                proposal.previousSource = previous;
                proposal.hadPrevious = error.isEmpty();
                proposal.summary = describeScriptChange (previous, code);
                chat.proposals.push_back (proposal);
                assistant.proposalId = proposal.id;
            }
            else
            {
                assistant.text << "\n\n_(mops could not offer this script: " << problem << ")_";
            }
        }
    }

    chat.messages.push_back (assistant);

    if (ranOutOfRoom)
    {
        // Nothing was called, so nothing is broken -- but the answer stops mid-sentence,
        // and one that does should say why rather than look like the model's idea of
        // finished.
        stop (tooSmall);
        return;
    }

    // A turn that produced no answer, no tool call and no error is the worst thing this
    // can do, because it is indistinguishable from a bug in mops -- and for a reasoning
    // model it is not even unusual: it thinks for half a minute and then says nothing.
    // Whatever the cause, silence is never the right report.
    if (result.text.trim().isEmpty() && result.toolCalls.empty())
    {
        // The characteristic failure of a small reasoning model given tools: it works out
        // what to call, writes that down in its thinking -- "let me read the delay script
        // first" -- and then stops, having narrated the call instead of making it. Asking
        // once costs one round and often gets it.
        if (result.reasoning.isNotEmpty() && ! turn.nudged && turn.round + 1 < maxRounds)
        {
            turn.nudged = true;
            ++turn.round;

            Message nudge;
            nudge.role = Role::user;
            nudge.text = "You described what you were going to do but did not call anything. "
                         "Make that call now. Do not explain it first, and do not answer in "
                         "prose -- use a tool.";
            chat.messages.push_back (nudge);

            chat.activity = "asking it again";
            saveChat (chat);
            notify (scope);
            startRound();
            return;
        }

        stop (result.reasoning.isNotEmpty()
                  ? "the model worked out what to do, said so in its thinking, and then made no "
                    "call -- twice. Small models given several tools do this. Turning tools off "
                    "in the settings often gets a straight answer out of one instead, and a "
                    "model built for code rather than for reasoning does better at this loop."
                  : "the model ended the turn without saying anything.");
        return;
    }

    stop ({});
}

//==============================================================================
juce::var AiService::acceptProposal (const Scope& scope, const juce::String& proposalId)
{
    auto& chat = chatFor (scope);

    for (auto& proposal : chat.proposals)
    {
        if (proposal.id != proposalId || proposal.accepted || proposal.discarded)
            continue;

        const auto error = proposal.kind == Proposal::Kind::patch
                               ? host.applyPatch (proposal.document)
                               : host.applyScript (proposal.target, proposal.source);

        if (error.isNotEmpty())
        {
            chat.error = error;
            notify (scope);
            return chatToVar (scope);
        }

        proposal.accepted = true;
        chat.error.clear();
        saveChat (chat);
        notify (scope);
        return chatToVar (scope);
    }

    return chatToVar (scope);
}

juce::var AiService::discardProposal (const Scope& scope, const juce::String& proposalId)
{
    auto& chat = chatFor (scope);

    for (auto& proposal : chat.proposals)
        if (proposal.id == proposalId)
            proposal.discarded = true;

    saveChat (chat);
    notify (scope);
    return chatToVar (scope);
}

juce::var AiService::undoProposal (const Scope& scope, const juce::String& proposalId)
{
    auto& chat = chatFor (scope);

    for (auto& proposal : chat.proposals)
    {
        if (proposal.id != proposalId || ! proposal.accepted || proposal.undone || ! proposal.hadPrevious)
            continue;

        const auto error = proposal.kind == Proposal::Kind::patch
                               ? host.applyPatch (proposal.previousDocument)
                               : host.applyScript (proposal.target, proposal.previousSource);

        if (error.isNotEmpty())
        {
            chat.error = error;
            notify (scope);
            return chatToVar (scope);
        }

        proposal.undone = true;
        chat.error.clear();
        saveChat (chat);
        notify (scope);
        return chatToVar (scope);
    }

    return chatToVar (scope);
}

//==============================================================================
juce::var AiService::listChats() const
{
    return store.list();
}

void AiService::deleteChat (const juce::String& id)
{
    if (turn.active && idFor (turn.scope) == id)
    {
        cancel();
        turn.active = false;
        ++lastGeneration;
        activeGeneration.store (lastGeneration, std::memory_order_release);
    }

    store.remove (id);

    for (auto entry = chats.begin(); entry != chats.end(); ++entry)
    {
        if (entry->first != id)
            continue;

        chats.erase (entry);
        break;
    }
}

void AiService::rescanReference()
{
    reference = Reference (Reference::userSkillsDirectory (dataDirectory));
}

void AiService::renameScriptChat (const juce::String& fromType, const juce::String& toType)
{
    const Scope from { ScopeKind::libraryScript, fromType };
    const Scope to { ScopeKind::libraryScript, toType };

    auto chat = chatFor (from);

    if (chat.messages.empty() && chat.proposals.empty())
        return;

    chats.erase (idFor (from));
    store.remove (idFor (from));

    chat.id = idFor (to);
    chat.scope = to;

    // The proposals point at the old type by name, and a proposal accepted after the
    // rename has to reach the script that is actually there.
    for (auto& proposal : chat.proposals)
        if (proposal.target == fromType)
            proposal.target = toType;

    store.save (chat);
    chats.emplace (chat.id, chat);
}

} // namespace mops::ai
