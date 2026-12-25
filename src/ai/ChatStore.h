#pragma once

#include "AiTypes.h"

namespace mops::ai
{

/**
    Conversations on disk, in `<app data>/mops/chats/`.

    Not in the patch: the plugin state is written by hosts into every undo step, and a
    preset shared with somebody else would carry the whole conversation with it. For a
    feature whose reason to exist is privacy, the second one settles it.

    What travels with the patch instead is one id. A script node's conversation and the
    patch's are derived from it, so the document carries one field rather than one per
    node; a library script's is derived from its node type, so it outlives every patch
    it was ever used in and follows the script when it is renamed.

    The directory is passed in, the way `ScriptRegistry` is told where the user's scripts
    live: it keeps every path in the processor and lets the tests write into a temporary
    folder.
*/
class ChatStore
{
public:
    explicit ChatStore (const juce::File& dataDirectory);

    /** The file name a conversation gets. Readable on purpose -- somebody looking in the
        folder should be able to tell what they are looking at, and delete one by hand. */
    static juce::String idFor (const juce::String& patchChatId, const Scope&);

    /** Empty when there is nothing stored: an unknown id is a new conversation, never an
        error. */
    Chat load (const juce::String& id, const Scope&) const;
    void save (const Chat&) const;
    void remove (const juce::String& id) const;

    /** Every conversation stored, with its scope, its size and when it was last touched
        -- for the housekeeping list. Nothing here deletes anything by itself: a
        heuristic that decided a patch was gone would be deleting somebody's writing. */
    juce::var list() const;

    /** Copies every conversation belonging to one patch id onto another. What a
        duplicated plugin instance does, so that two instances of the same patch stop
        writing over each other. */
    void copyPatch (const juce::String& fromPatchId, const juce::String& toPatchId) const;

    juce::File directory() const { return chats; }

    /** A fresh patch id. Not a UUID for its own sake: it is a file name people will see
        in a folder, so it is short and typeable. */
    static juce::String makePatchId();

private:
    juce::File fileFor (const juce::String& id) const;

    juce::File chats;
};

} // namespace mops::ai
