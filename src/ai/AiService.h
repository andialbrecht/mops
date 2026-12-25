#pragma once

#include "ChatStore.h"
#include "HttpTransport.h"
#include "OpenAiClient.h"
#include "Tools.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <map>
#include <memory>

namespace mops::ai
{

/**
    What the assistant needs from the plugin.

    The reading half is `ToolHost`, which is what the model reaches. The two calls below
    are the other half, and only *accepting* a proposal uses them -- they go through the
    paths that already exist (`applyDocument`, `saveScript`) so that a change the
    assistant made and a change somebody typed are the same change.
*/
class AiHost : public ToolHost
{
public:
    /** Empty on success, otherwise something to show. */
    virtual juce::String applyScript (const juce::String& target, const juce::String& source) = 0;
    virtual juce::String applyPatch (const juce::var& document) = 0;
};

//==============================================================================
/**
    One conversation at a time, on a thread, outliving the editor window.

    Owned by the processor rather than by the editor, which is the point: a local model
    takes tens of seconds to answer, and an answer thrown away because somebody clicked
    off the plugin is what makes a feature feel unreliable. The UI is a *view* onto this
    -- it asks for the state and draws it -- so closing the window mid-turn and opening
    it again shows the finished answer.

    **The worker thread only ever does network.** Everything that reads the patch, the
    registry or the graph happens on the message thread, and the two hand work to each
    other rather than waiting on each other: no lock is held across a socket read, and
    nothing in here can block the thread that draws.
*/
class AiService final : private juce::Thread
{
public:
    AiService (AiHost&, const juce::File& dataDirectory,
               std::unique_ptr<HttpTransport> customTransport = nullptr);
    ~AiService() override;

    //==============================================================================
    /** Configured, and therefore visible in the UI at all. */
    bool isAvailable() const;

    juce::var configToVar() const;

    /** Whether the patch scope is switched on. The catalogue carries it so the editor
        knows which conversations to offer without asking a second time. */
    bool patchScopeEnabled() const { return config.patchScopeEnabled; }

    /** `keyProvided` distinguishes "the user typed a new key" from "the user changed the
        model and the key field was left alone", which the panel cannot say by sending an
        empty string -- an empty string is also how a key is removed. */
    void setConfig (const juce::var&, const juce::String& newKey, bool keyProvided);

    //==============================================================================
    /** The one id that travels with the patch. Everything else is derived from it, so
        the document carries one field rather than one per node. */
    juce::String patchChatId() const { return patchId; }

    /** Called when a patch is loaded. An id already held open by another live instance
        -- which is what duplicating a plugin in the DAW produces -- is forked rather
        than shared, or the two would write over each other. */
    void adoptPatchChatId (const juce::String& id);

    //==============================================================================
    juce::var chatToVar (const Scope&);
    void send (const Scope&, const juce::String& text, const juce::String& selection);
    void cancel();
    void clearChat (const Scope&);

    juce::var acceptProposal (const Scope&, const juce::String& proposalId);
    juce::var discardProposal (const Scope&, const juce::String& proposalId);
    juce::var undoProposal (const Scope&, const juce::String& proposalId);

    /** Housekeeping: what is stored, and getting rid of one. */
    juce::var listChats() const;
    void deleteChat (const juce::String& id);

    /** Reads the skills folder again, for a note just written. */
    void rescanReference();

    /** Carries a library script's conversation over when the script is renamed. Its id
        is the node type, so without this a rename that felt cosmetic would orphan it. */
    void renameScriptChat (const juce::String& fromType, const juce::String& toType);

    //==============================================================================
    /** Called on the message thread whenever there is something new to draw. The payload
        is enough to render a streaming answer without a round trip. */
    std::function<void (const juce::var&)> onChange;

private:
    void run() override;

    Chat& chatFor (const Scope&);
    juce::String idFor (const Scope&) const;

    void startRound();
    void finishRound (LlmResult, int generation);
    void notify (const Scope&);
    void saveChat (const Chat&);

    /** Message thread. Reads the host, so it cannot be done from the worker. */
    ChatRequest buildRequest (const Scope&);

    AiHost& host;
    juce::File dataDirectory;
    ChatStore store;
    Reference reference;

    std::unique_ptr<HttpTransport> transport;
    OpenAiClient client;

    AiConfig config;
    juce::String patchId;

    std::map<juce::String, Chat> chats;

    //==============================================================================
    /** The turn in flight, if any. One at a time: a second prompt while a model is
        answering is refused rather than queued, because the answer to the first one is
        about to change what the second one should say. */
    struct Turn
    {
        Scope scope;
        int round = 0;
        bool active = false;

        /** A model that described a tool call in its thinking and then emitted none has
            been asked once to actually make it. Once, and only once: a model that does
            it twice is not going to be talked round on the third try. */
        bool nudged = false;

        /** Every reference read during this turn. A name appearing twice is the shape of
            a model that cannot see what it read -- which is a context ceiling too low
            far more often than it is a confused model, and the difference matters to
            whoever has to fix it. */
        juce::StringArray referencesRead;
        bool readSomethingTwice = false;

        /** Which turn this is, counting from the first. The worker carries the number it
            was started for and everything it posts back is checked against this one, so
            a turn that was cancelled, cleared away or replaced while its request was
            still unwinding cannot write into whatever is here now. */
        int generation = 0;
    };

    Turn turn;
    int lastGeneration = 0;

    ChatRequest pending;

    /** The generation `pending` belongs to. Under `pendingLock` with it, because the
        worker has to read the two together. */
    int pendingGeneration = 0;
    juce::CriticalSection pendingLock;
    juce::WaitableEvent wakeUp;
    /** Thread-safe lifetime token checked on the message thread before touching `this`
        from a posted async callback, so the worker thread never constructs a JUCE
        WeakReference off the message thread. */
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    /** Mirrors the current generation for the worker's `shouldContinue` check, so a
        cancelled or cleared turn stops unwinding even if a new turn immediately starts. */
    std::atomic<int> activeGeneration { 0 };
    std::atomic<bool> cancelRequested { false };
    juce::uint32 turnStartedAt = 0;
    juce::uint32 lastNotifyAt = 0;

    /** The last request did not fit under the ceiling even after everything droppable
        was dropped. Kept so the turn can say so if it then goes wrong, rather than the
        person being told only that it went round eight times. */
    bool overBudget = false;

    static constexpr int maxRounds = 8;

    JUCE_DECLARE_WEAK_REFERENCEABLE (AiService)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AiService)
};

} // namespace mops::ai
