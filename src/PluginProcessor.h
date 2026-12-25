#pragma once

#include "MacroParameter.h"
#include "UiSettings.h"
#include "ai/AiService.h"
#include "engine/Graph.h"
#include "engine/Macros.h"
#include "engine/ScriptRegistry.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mops
{

/**
    A lock-free ring the audio thread fills with events for the UI's MIDI monitor.
    Dropping events when the UI is slow is fine -- it is a display, not a recording.
*/
class MidiActivityRing
{
public:
    static constexpr size_t numSlots = 128;

    void push (const MidiEvent& e) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);

        if (w - readIndex.load (std::memory_order_acquire) >= numSlots)
            return;

        slots[w % numSlots] = e;
        writeIndex.store (w + 1, std::memory_order_release);
    }

    bool pop (MidiEvent& e) noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);

        if (r == writeIndex.load (std::memory_order_acquire))
            return false;

        e = slots[r % numSlots];
        readIndex.store (r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<MidiEvent, numSlots> slots {};
    std::atomic<uint64_t> writeIndex { 0 };
    std::atomic<uint64_t> readIndex { 0 };
};

/**
    What the host has heard from us and not yet heard the end of.

    A note the plugin sends is owed a note-off by whatever emitted it -- a script's
    `releaseDueNotes`, a node's NoteRouter, the note-off arriving at the input. Swapping
    the graph frees all three at once, together with the events parked for later blocks,
    so at the moment of an Apply the only thing left that knows the note is sounding is
    this side of the output.

    All-notes-off says roughly the same thing in one message, and says it to a receiver
    that may not be listening: plenty of hardware ignores CC 123, a receiver holding the
    sustain pedal keeps sounding through it, and a host recording our output records a
    note-on with no partner and no way to guess where it ended. Those three want a real
    note-off, so panic sends both -- the note-offs for what was actually sounding, then
    CC 123 for whatever this table could not have known about.

    Counted rather than flagged: the same note can be down more than once, on the same
    channel, from two paths through a patch, and a receiver that counts note-ons wants
    as many offs back. Audio thread only -- written where MIDI goes out, read where the
    panic flag is consumed, both inside processBlock.
*/
class SoundingNotes
{
public:
    /** Follows one outgoing event. Anything that is not a note is none of its business. */
    void follow (const MidiEvent& event) noexcept
    {
        const auto channel = event.channel() - 1;
        const auto note = event.noteNumber();

        if (! event.isNote() || note < 0 || note > 127)
            return;

        auto& count = counts[(size_t) channel][(size_t) note];

        if (event.isNoteOn())
        {
            // 255 at once is not a chord anybody played; stopping there keeps the count
            // from wrapping round to nothing owed.
            if (count < 255)
                ++count;
        }
        else if (count > 0)
        {
            --count;
        }
    }

    /** Calls fn(channel, note) once per note-on still owed an off, then forgets them. */
    template <typename Fn>
    void releaseAll (Fn&& fn) noexcept
    {
        for (size_t channel = 0; channel < counts.size(); ++channel)
        {
            for (size_t note = 0; note < counts[channel].size(); ++note)
            {
                for (auto owed = counts[channel][note]; owed > 0; --owed)
                    fn ((int) channel + 1, (int) note);

                counts[channel][note] = 0;
            }
        }
    }

private:
    std::array<std::array<uint8_t, 128>, 16> counts {};
};

//==============================================================================
class MopsAudioProcessor final : public juce::AudioProcessor,
                                 private ai::AiHost
{
public:
    MopsAudioProcessor();
    ~MopsAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return true; }
    bool isMidiEffect() const override           { return JucePlugin_IsMidiEffect != 0; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override                          { return 1; }
    int getCurrentProgram() override                       { return 0; }
    void setCurrentProgram (int) override                  {}
    const juce::String getProgramName (int) override       { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    // Everything below is the message-thread API the editor talks to.

    /** The node catalogue, for the palette and the inspector. */
    juce::var getCatalog() const;

    /** Reads the script locations again and rebuilds the catalogue from them, so a
        script the user has just written is a node type without restarting the host.
        The patch is recompiled against the new catalogue. */
    juce::var rescanScripts();

    /** Where a user's own scripts go. Created if it is not there: a folder somebody is
        told about has to exist for them to put anything in it. */
    static juce::File getUserScriptDirectory();

    //==============================================================================
    /** Keeping a script in the library, which is what the user asked for -- the file in
        the folder is only how it is stored, and they should never have to go there.

        All three write, then do exactly what `rescanScripts` does, and hand back the
        catalogue with a `library` section saying what happened. One call: a script saved
        is a node type in the palette and a patch rebuilt against it, without a second
        round trip that could half-succeed.

        Returns the catalogue with `{ ok, error, type, name }` under `library`, and the
        recompile under `apply`. A refusal changes nothing and says why. */
    juce::var saveScript (const juce::String& location, const juce::String& name,
                          const juce::String& source, bool overwrite);
    juce::var renameScript (const juce::String& type, const juce::String& name);
    juce::var deleteScript (const juce::String& type);

    /** One script's source, so the editor can open what is in the library rather than
        only write to it. Returns { source, name, type, editable, error }. */
    juce::var readScript (const juce::String& type) const;

    /** The current patch, including the layout the UI needs to redraw it. */
    juce::var getDocument() const;

    /** Compiles and installs a patch. Returns { ok, errors } for the UI to display. */
    juce::var applyDocument (const juce::var& document);

    /** Stores a patch without rebuilding anything. Used for changes the engine does
        not care about -- node positions, mainly -- so that dragging a node around does
        not restart script runtimes or interrupt held notes. */
    void saveDocument (const juce::var& document);

    /** Changes one live parameter without rebuilding anything. */
    void setNodeParameter (const juce::String& nodeId, const juce::String& paramId, double value);

    /** Parses a script and says whether it parses, touching neither the patch nor the
        running graph. The editor asks while the script is being typed, which is the
        one thing applyDocument must not be used for. Returns { error }. */
    juce::var checkScript (const juce::String& source) const;

    /** The macros: what they are called, what they drive, and where they stand. */
    juce::var getMacros() const;

    /** Replaces the names and the mappings -- not the values, which belong to the host.
        Deliberately does not rebuild the graph: relinking a mapping touches no node's
        structure, and a rebuild would restart every script runtime in the patch. */
    juce::var setMacros (const juce::var& macros);

    /** Moves one macro, telling the host so it can record it. */
    void setMacroValue (int index, double value);

    /** Brackets a drag, so a host records a sweep rather than a straight line. */
    void beginMacroGesture (int index);
    void endMacroGesture (int index);

    /** Script errors, script logs and recent MIDI, polled by the editor. */
    juce::var getStatus();

    /** What the running nodes turned out to be, for the ones a script describes: their
        controls and their ports, neither of which their node type can answer for. */
    juce::var nodeInterfaces();

    /** Lets go of everything the host is still holding for us, at the start of the next
        block: a note-off for each note we sent and never ended, then all-notes-off on
        every channel for whatever else is down. */
    void panic() { panicRequested.store (true); }

    //==============================================================================
    /** The assistant, which is optional and absent from the UI until it is configured.

        It lives here rather than on the editor because a local model takes tens of
        seconds to answer, and the editor is created and destroyed every time somebody
        opens and closes the plugin window. */
    bool aiAvailable() const { return assistant.isAvailable(); }

    juce::var getAiConfig() const { return assistant.configToVar(); }

    /** The key is write-only. `keyProvided` is what distinguishes "here is a new key"
        from "I changed the model and left the key field alone" -- an empty string cannot
        say it, because an empty string is also how a key is removed. */
    juce::var setAiConfig (const juce::var& config, const juce::String& key, bool keyProvided);

    juce::var getAiChat (const juce::String& scopeKey);
    juce::var sendAiMessage (const juce::String& scopeKey, const juce::String& text,
                             const juce::String& selection);
    void cancelAiTurn() { assistant.cancel(); }
    juce::var clearAiChat (const juce::String& scopeKey);

    juce::var acceptAiProposal (const juce::String& scopeKey, const juce::String& proposalId);
    juce::var discardAiProposal (const juce::String& scopeKey, const juce::String& proposalId);
    juce::var undoAiProposal (const juce::String& scopeKey, const juce::String& proposalId);

    juce::var listAiChats() const { return assistant.listChats(); }
    juce::var deleteAiChat (const juce::String& id);

    /** How the editor hears about a token arriving. Set while an editor is open and
        cleared when it goes -- a turn carries on either way. */
    void setAiListener (std::function<void (const juce::var&)> listener)
    {
        assistant.onChange = std::move (listener);
    }

private:
    //==============================================================================
    // What the assistant may read (ai::ToolHost) and what accepting a proposal does
    // (ai::AiHost). All of it on the message thread.
    juce::var patchDocument() override { return getDocument(); }
    juce::var catalogue() override { return getCatalog(); }
    juce::var status() override;
    juce::String scriptSource (const juce::String& target, juce::String& error) override;
    juce::String checkScriptSource (const juce::String& source) override;
    juce::String applyScript (const juce::String& target, const juce::String& source) override;
    juce::String applyPatch (const juce::var& newDocument) override;

    /** Which parameter of a node type carries a script, if any. */
    const ParamDescriptor* codeParameterFor (const juce::String& nodeType) const;

    /** Tells an open editor to read the patch again. What an accepted proposal needs and
        nothing else does: every other way the document changes, the editor was the one
        that changed it. */
    void tellEditorTheDocumentChanged();

    /** The id the conversations hang from. Kept out of the document the UI sends and put
        back into the one that is stored, because the editor rebuilds the document from
        its own state on every edit and would drop a field it knows nothing about. */
    void restoreChatId (juce::var& target) const;

private:
    //==============================================================================
    /** As a pure MIDI effect mops has no audio at all. As an instrument -- the shape
        Cubase requires -- it needs an output bus, which it fills with silence. */
    static BusesProperties makeBusesProperties();

    /** The answer every library call gives: what the change did, and the catalogue as it
        stands afterwards. */
    juce::var afterLibraryChange (const LibraryChange& change);

    void installGraph (std::unique_ptr<CompiledGraph> newGraph);
    void emitPanic (juce::MidiBuffer& midi, int sampleOffset);

    /** Message thread. Points the mappings at the graph that is installed, drops the ones
        whose target has gone, and tells the host what the macros now read as. Called
        after every graph swap and after every mapping change -- the routing table holds
        pointers into the graph's nodes, so the two are only ever valid together. */
    void rebuildMacroRouting();

    /** The definitions with their values taken from the parameters, which are what the
        host has been moving. Used whenever the macros are written down. */
    std::vector<MacroDefinition> currentMacros() const;

    /** Builds the catalogue out of the script library. Every node type mops has is a
        script, so this is the whole of it. */
    void loadScripts();

    ScriptRegistry scripts;
    NodeRegistry registry;

    /** Guards the compiled graph and the nodes inside it. The audio thread only ever
        tries the lock and passes MIDI through untouched if it cannot get it, so the
        message thread is free to hold it while building or freeing a graph. */
    juce::SpinLock graphLock;
    std::unique_ptr<CompiledGraph> graph;

    juce::var document;
    juce::CriticalSection documentLock;

    /** The sixteen the host sees. Owned by the AudioProcessor once added; these are the
        same objects, kept for reaching them by index without a search. */
    std::array<MacroParameter*, numMacros> macroParameters {};

    /** Message thread: the names and mappings as they stand. The values are not in here
        -- the parameters above hold those, because the host is what moves them. */
    std::vector<MacroDefinition> macros { numMacros };

    /** Audio thread: where the macros are, sampled once at the top of each block. */
    std::array<double, numMacros> macroValues {};
    MacroRouting macroRouting;

    EventBuffer inputEvents;
    EventBuffer outputEvents;
    juce::MidiBuffer passThrough;

    PrepareInfo prepareInfo;
    std::atomic<double> preparedSampleRate { 44100.0 };
    std::atomic<bool> panicRequested { false };
    std::atomic<bool> bufferOverflowed { false };

    MidiActivityRing activityIn;
    MidiActivityRing activityOut;

    /** Audio thread: what we have sent and not ended, so a panic can name it. Not
        cleared when the host prepares or releases us -- a note-off for a note nobody is
        holding is inert everywhere, and the thread that owns this table is not the one
        those calls arrive on. */
    SoundingNotes soundingNotes;

    /** Audio thread, relaxed: how many channel-voice messages have ever reached the
        plugin. The assistant needs to know whether *any* MIDI is arriving -- an empty
        monitor is a host routing problem rather than a patch problem, and it should be
        able to say so -- and the monitor's ring cannot answer that, because reading it
        empties it. A counter is the one thing that survives being read. */
    std::atomic<uint64_t> midiEventsSeen { 0 };

    /** A copy of what the monitor was last told, for the assistant to read without
        taking it: `getStatus` drains the log queue, and two readers of one queue means
        whichever asked last sees nothing. */
    juce::StringArray recentLogs;

    ai::AiService assistant { *this, userDataDirectory() };

    /** Checked on the message thread by async notifications posted from off-thread host
        calls (such as setStateInformation), so we never touch `this` or `getActiveEditor()`
        after destruction. */
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MopsAudioProcessor)
};

} // namespace mops
