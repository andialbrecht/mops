#pragma once

#include <juce_core/juce_core.h>

#include <vector>

/**
    What a conversation with a model is made of.

    Deliberately mops' own shapes rather than any provider's: `LlmClient` translates at
    the wire and nothing above it knows what an OpenAI message looks like. That is what
    makes a second provider one file.
*/
namespace mops::ai
{

//==============================================================================
/** Which conversation this is.

    Two scopes, and the script one is two things wearing one name: a script the *patch*
    owns, which is identified by its node id, and a script the *library* owns, which is
    identified by its node type and outlives every patch. They persist differently, so
    they cannot share an identity. */
enum class ScopeKind
{
    patch,
    scriptNode,
    libraryScript
};

struct Scope
{
    ScopeKind kind = ScopeKind::patch;

    /** The node id, or the node type. Empty for the patch. */
    juce::String target;

    bool operator== (const Scope& other) const
    {
        return kind == other.kind && target == other.target;
    }

    /** How the scope is written down -- in the store's index, and across the bridge to
        the UI. Parsing is `Scope::fromKey`, and the two are tested against each other. */
    juce::String key() const
    {
        switch (kind)
        {
            case ScopeKind::scriptNode:    return "node:" + target;
            case ScopeKind::libraryScript: return "script:" + target;
            case ScopeKind::patch:         break;
        }

        return "patch";
    }

    static Scope fromKey (const juce::String& key)
    {
        if (key.startsWith ("node:"))
            return { ScopeKind::scriptNode, key.fromFirstOccurrenceOf ("node:", false, false) };

        if (key.startsWith ("script:"))
            return { ScopeKind::libraryScript, key.fromFirstOccurrenceOf ("script:", false, false) };

        return {};
    }

    bool isScript() const { return kind != ScopeKind::patch; }
};

//==============================================================================
enum class Role
{
    user,
    assistant,
    tool
};

/** One call the model asked for. `arguments` is JSON as the model wrote it, which is
    to say it may not parse -- the dispatcher answers a malformed call with an error
    the model can read rather than dropping the turn. */
struct ToolCall
{
    juce::String id;
    juce::String name;
    juce::String arguments;
};

struct Message
{
    Role role = Role::user;
    juce::String text;

    /** A reasoning model's thinking. Kept beside the answer rather than in it, shown
        folded away, and never sent back to the model. */
    juce::String reasoning;

    /** Assistant only. */
    std::vector<ToolCall> toolCalls;

    /** Tool results only: which call this answers, and what it was called. */
    juce::String toolCallId;
    juce::String toolName;

    /** Set on the assistant message that produced a proposal, so reopening a
        conversation shows the card where it happened rather than at the end. */
    juce::String proposalId;

    /** What the user had marked when they sent this, if anything. Kept because the
        answer only makes sense beside it. */
    juce::String selection;
};

//==============================================================================
/** A change the model would like to make, and has not made.

    Every write tool produces one of these instead of doing anything: applying recompiles
    every script node and resets Lua states mid-playback, the canvas has no undo, and
    reading diffs teaches the user Lua. Accepting is a separate call from the UI, goes
    through the paths that already exist (`applyDocument`, `saveScript`), and keeps what
    it replaced so there is one level of undo. */
struct Proposal
{
    enum class Kind { script, patch };

    juce::String id;
    Kind kind = Kind::script;

    /** For a script: the node id or the node type it is for. */
    juce::String target;

    juce::String source;          ///< script proposals
    juce::var document;           ///< patch proposals

    /** What it changes, in sentences, generated from the two versions rather than from
        the model -- so it cannot misdescribe what it is about to do. */
    juce::String summary;

    /** What was there before, kept for as long as the proposal is remembered. */
    juce::String previousSource;
    juce::var previousDocument;
    bool hadPrevious = false;

    bool accepted = false;
    bool discarded = false;

    /** Set once the change has been put back, so the undo is offered exactly once. */
    bool undone = false;
};

//==============================================================================
/** A conversation as the panel draws it. The UI owns none of this: it asks for the
    state and renders it, which is what lets a turn outlive the editor window. */
struct Chat
{
    juce::String id;
    Scope scope;
    std::vector<Message> messages;
    std::vector<Proposal> proposals;

    /** Mid-turn: what has arrived so far, and what the model is doing. Neither is
        stored -- a conversation on disk has only finished messages in it. */
    bool running = false;
    juce::String partial;

    /** Thinking as it arrives. A 9B reasoning model can spend half a minute here before
        a single word of the answer, and a panel that shows nothing for that long is a
        panel somebody force-quits. */
    juce::String partialReasoning;

    juce::String activity;
    juce::String error;

    /** Tokens the last turn reported, when the provider says. */
    int promptTokens = 0;
    int completionTokens = 0;
    int elapsedMs = 0;
};

} // namespace mops::ai
