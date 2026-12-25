#include "ChatStore.h"

namespace mops::ai
{

namespace
{

/** A node id or a node type becomes part of a file name, so it has to be one. The
    engine's own rules already keep both to letters, digits and a few joiners, but a
    document is a file somebody can edit and this is the boundary where that stops
    mattering. */
juce::String safe (const juce::String& text)
{
    juce::String result;

    for (auto character : text)
    {
        const auto keep = juce::CharacterFunctions::isLetterOrDigit (character)
                       || character == '-' || character == '.';

        // Through `charToString` rather than `<<`: in a conditional expression a
        // `juce_wchar` and a `char` literal promote to `int`, which picks the numeric
        // overload and writes the code point as digits. It round-trips, so nothing looks
        // wrong until a file name has to be recognised by something other than this
        // function.
        result += juce::String::charToString (keep ? character : (juce::juce_wchar) '_');
    }

    return result;
}

/** The length cap, which belongs to the *parts* an id is built from rather than to the
    id: capping the whole thing meant `fileFor` handed back a name that was no longer the
    id it was given, so `list()` reported a stem that nothing else recognised and deleting
    one left the conversation open in the panel.

    Past the cap the tail becomes a hash of the whole, because the part of a node id that
    makes it unique is at the end -- plain truncation would give every node of a long
    enough type the same conversation. */
juce::String shorten (const juce::String& text, int limit)
{
    if (text.length() <= limit)
        return text;

    const auto digest = juce::String::toHexString ((juce::int64) text.hashCode64());

    return text.substring (0, limit - digest.length() - 1) + "-" + digest;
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

Role roleFromName (const juce::String& name)
{
    if (name == "assistant") return Role::assistant;
    if (name == "tool")      return Role::tool;

    return Role::user;
}

juce::var messageToVar (const Message& message)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("role", roleName (message.role));
    object->setProperty ("text", message.text);

    // Bounded: a reasoning model's working is thousands of tokens per turn, and this is
    // a record of what was said rather than of how it was arrived at. Enough of it is
    // kept to answer "why did it say nothing", which is the only question it settles.
    if (message.reasoning.isNotEmpty())
        object->setProperty ("reasoning", message.reasoning.substring (0, 4000));

    if (message.selection.isNotEmpty())
        object->setProperty ("selection", message.selection);

    if (message.proposalId.isNotEmpty())
        object->setProperty ("proposalId", message.proposalId);

    if (message.toolCallId.isNotEmpty())
    {
        object->setProperty ("toolCallId", message.toolCallId);
        object->setProperty ("toolName", message.toolName);
    }

    if (! message.toolCalls.empty())
    {
        juce::Array<juce::var> calls;

        for (const auto& call : message.toolCalls)
        {
            auto* entry = new juce::DynamicObject();
            entry->setProperty ("id", call.id);
            entry->setProperty ("name", call.name);
            entry->setProperty ("arguments", call.arguments);
            calls.add (juce::var (entry));
        }

        object->setProperty ("toolCalls", calls);
    }

    return juce::var (object);
}

Message messageFromVar (const juce::var& value)
{
    Message message;
    message.role = roleFromName (value.getProperty ("role", "user").toString());
    message.text = value.getProperty ("text", "").toString();
    message.reasoning = value.getProperty ("reasoning", "").toString();
    message.selection = value.getProperty ("selection", "").toString();
    message.proposalId = value.getProperty ("proposalId", "").toString();
    message.toolCallId = value.getProperty ("toolCallId", "").toString();
    message.toolName = value.getProperty ("toolName", "").toString();

    if (auto* calls = value.getProperty ("toolCalls", {}).getArray())
        for (const auto& call : *calls)
            message.toolCalls.push_back ({ call.getProperty ("id", "").toString(),
                                           call.getProperty ("name", "").toString(),
                                           call.getProperty ("arguments", "").toString() });

    return message;
}

juce::var proposalToVar (const Proposal& proposal)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", proposal.id);
    object->setProperty ("kind", proposal.kind == Proposal::Kind::patch ? "patch" : "script");
    object->setProperty ("target", proposal.target);
    object->setProperty ("summary", proposal.summary);
    object->setProperty ("source", proposal.source);
    object->setProperty ("document", proposal.document);
    object->setProperty ("previousSource", proposal.previousSource);
    object->setProperty ("previousDocument", proposal.previousDocument);
    object->setProperty ("hadPrevious", proposal.hadPrevious);
    object->setProperty ("accepted", proposal.accepted);
    object->setProperty ("discarded", proposal.discarded);
    object->setProperty ("undone", proposal.undone);
    return juce::var (object);
}

Proposal proposalFromVar (const juce::var& value)
{
    Proposal proposal;
    proposal.id = value.getProperty ("id", "").toString();
    proposal.kind = value.getProperty ("kind", "script").toString() == "patch" ? Proposal::Kind::patch
                                                                              : Proposal::Kind::script;
    proposal.target = value.getProperty ("target", "").toString();
    proposal.summary = value.getProperty ("summary", "").toString();
    proposal.source = value.getProperty ("source", "").toString();
    proposal.document = value.getProperty ("document", {});
    proposal.previousSource = value.getProperty ("previousSource", "").toString();
    proposal.previousDocument = value.getProperty ("previousDocument", {});
    proposal.hadPrevious = value.getProperty ("hadPrevious", false);
    proposal.accepted = value.getProperty ("accepted", false);
    proposal.discarded = value.getProperty ("discarded", false);
    proposal.undone = value.getProperty ("undone", false);
    return proposal;
}

} // anonymous namespace

//==============================================================================
ChatStore::ChatStore (const juce::File& dataDirectory)
    : chats (dataDirectory.getChildFile ("chats"))
{
}

juce::String ChatStore::makePatchId()
{
    return juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()).paddedLeft ('0', 16);
}

juce::String ChatStore::idFor (const juce::String& patchChatId, const Scope& scope)
{
    switch (scope.kind)
    {
        // A library script's conversation is about a node type, not about any one patch
        // it appears in -- so it is keyed on the type and shared by every patch that
        // uses it, which is the same thing the script itself is.
        case ScopeKind::libraryScript: return "script-" + shorten (safe (scope.target), 60);
        case ScopeKind::scriptNode:    return patchChatId + "-node-" + shorten (safe (scope.target), 60);
        case ScopeKind::patch:         break;
    }

    return patchChatId;
}

juce::File ChatStore::fileFor (const juce::String& id) const
{
    // Sanitised but never shortened: every id `idFor` makes is already short enough, and
    // a name that differs from the id it was made from is what made `list` and `remove`
    // disagree about which conversation is which.
    return chats.getChildFile (safe (id) + ".json");
}

//==============================================================================
Chat ChatStore::load (const juce::String& id, const Scope& scope) const
{
    Chat chat;
    chat.id = id;
    chat.scope = scope;

    const auto file = fileFor (id);

    if (! file.existsAsFile())
        return chat;

    const auto parsed = juce::JSON::parse (file.loadFileAsString());

    if (parsed.getDynamicObject() == nullptr)
        return chat;

    if (auto* messages = parsed.getProperty ("messages", {}).getArray())
        for (const auto& message : *messages)
            chat.messages.push_back (messageFromVar (message));

    if (auto* proposals = parsed.getProperty ("proposals", {}).getArray())
        for (const auto& proposal : *proposals)
            chat.proposals.push_back (proposalFromVar (proposal));

    return chat;
}

void ChatStore::save (const Chat& chat) const
{
    chats.createDirectory();

    juce::Array<juce::var> messages;

    for (const auto& message : chat.messages)
        messages.add (messageToVar (message));

    juce::Array<juce::var> proposals;

    for (const auto& proposal : chat.proposals)
        proposals.add (proposalToVar (proposal));

    auto* object = new juce::DynamicObject();
    object->setProperty ("version", 1);
    object->setProperty ("scope", chat.scope.key());
    object->setProperty ("messages", messages);
    object->setProperty ("proposals", proposals);

    // Nothing here is ever the key, and nothing here is ever the config: a conversation
    // is what was said.
    fileFor (chat.id).replaceWithText (juce::JSON::toString (juce::var (object), false));
}

void ChatStore::remove (const juce::String& id) const
{
    fileFor (id).deleteFile();
}

//==============================================================================
juce::var ChatStore::list() const
{
    juce::Array<juce::var> result;

    for (const auto& file : chats.findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto parsed = juce::JSON::parse (file.loadFileAsString());

        auto* entry = new juce::DynamicObject();
        entry->setProperty ("id", file.getFileNameWithoutExtension());
        entry->setProperty ("scope", parsed.getProperty ("scope", "").toString());
        entry->setProperty ("bytes", (int) file.getSize());
        entry->setProperty ("modified", file.getLastModificationTime().toISO8601 (true));

        auto* messages = parsed.getProperty ("messages", {}).getArray();
        entry->setProperty ("messages", messages != nullptr ? messages->size() : 0);

        result.add (juce::var (entry));
    }

    return result;
}

void ChatStore::copyPatch (const juce::String& fromPatchId, const juce::String& toPatchId) const
{
    if (fromPatchId.isEmpty() || toPatchId.isEmpty() || fromPatchId == toPatchId)
        return;

    for (const auto& file : chats.findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto stem = file.getFileNameWithoutExtension();

        if (stem != fromPatchId && ! stem.startsWith (fromPatchId + "-node-"))
            continue;

        // The library scripts are deliberately not copied: they belong to the node type,
        // and a second instance of a patch is still talking about the same script.
        //
        // Through `fileFor` rather than by joining the name here, so that the copy lands
        // where a load will look for it.
        file.copyFileTo (fileFor (toPatchId + stem.fromFirstOccurrenceOf (fromPatchId, false, false)));
    }
}

} // namespace mops::ai
