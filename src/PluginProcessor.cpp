#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "GraphJson.h"
#include "UiSettings.h"
#include "engine/ScriptNode.h"

namespace mops
{

namespace
{

/** Channel-voice messages are the ones the graph understands; program change and
    channel pressure carry a single data byte, the rest carry two. */
int messageLengthFor (uint8_t status) noexcept
{
    const auto type = status & 0xF0;
    return (type == 0xC0 || type == 0xD0) ? 2 : 3;
}

bool isChannelVoiceMessage (const uint8_t* data, int numBytes) noexcept
{
    return numBytes >= 2 && data[0] >= 0x80 && data[0] < 0xF0;
}

/** Everything about the library that a patch could be built differently because of. The
    scripts and the reasons the ones that failed did, in the order the registry holds
    them, so a file appearing, changing or going away all read as a different string. */
std::string libraryFingerprint (const ScriptRegistry& scripts)
{
    std::string print;

    for (const auto& entry : scripts.all())
    {
        print += entry.location;
        print += '/';
        print += entry.name;
        print += '\n';
        print += entry.source;
        print += '\0';
    }

    for (const auto& problem : scripts.problems())
    {
        print += problem;
        print += '\0';
    }

    return print;
}

juce::var midiEventToVar (const MidiEvent& e, const char* direction)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("dir", direction);
    object->setProperty ("status", e.status);
    object->setProperty ("channel", e.channel());
    object->setProperty ("data1", e.data1);
    object->setProperty ("data2", e.data2);
    object->setProperty ("offset", e.sampleOffset);
    return juce::var (object);
}

} // anonymous namespace

//==============================================================================
juce::AudioProcessor::BusesProperties MopsAudioProcessor::makeBusesProperties()
{
   #if JucePlugin_IsMidiEffect
    return {};
   #else
    return BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true);
   #endif
}

MopsAudioProcessor::MopsAudioProcessor()
    : juce::AudioProcessor (makeBusesProperties()),
      document (graphjson::makeDefaultDocument())
{
    // The macros exist before any patch does, and go on existing whatever the patch
    // becomes. That is the whole point of them: the host's parameter list is settled
    // when the plugin is instantiated and cannot follow a graph around.
    for (size_t i = 0; i < numMacros; ++i)
    {
        auto parameter = std::make_unique<MacroParameter> (static_cast<int> (i));
        macroParameters[i] = parameter.get();
        addParameter (parameter.release());
    }

    loadScripts();

    // Before the document is applied, because applying it stores it -- and storing it is
    // where the id is put back.
    assistant.adoptPatchChatId ({});

    applyDocument (document);
}

bool MopsAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
   #if JucePlugin_IsMidiEffect
    juce::ignoreUnused (layouts);
    return true;
   #else
    const auto output = layouts.getMainOutputChannelSet();

    return output == juce::AudioChannelSet::mono()
        || output == juce::AudioChannelSet::stereo()
        || output == juce::AudioChannelSet::disabled();
   #endif
}

MopsAudioProcessor::~MopsAudioProcessor()
{
    alive->store (false, std::memory_order_release);
}

//==============================================================================
void MopsAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    preparedSampleRate.store (sampleRate > 0.0 ? sampleRate : 44100.0, std::memory_order_relaxed);
    passThrough.ensureSize (2048);

    const juce::SpinLock::ScopedLockType lock (graphLock);
    prepareInfo = { sampleRate, samplesPerBlock };

    if (graph != nullptr)
    {
        graph->prepare (prepareInfo);
        graph->reset();
    }
}

void MopsAudioProcessor::releaseResources()
{
    const juce::SpinLock::ScopedLockType lock (graphLock);

    if (graph != nullptr)
        graph->reset();
}

//==============================================================================
void MopsAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    inputEvents.clear();
    passThrough.clear();

    for (const auto metadata : midiMessages)
    {
        if (isChannelVoiceMessage (metadata.data, metadata.numBytes))
        {
            MidiEvent event;
            event.status = metadata.data[0];
            event.data1 = metadata.data[1];
            event.data2 = metadata.numBytes > 2 ? metadata.data[2] : 0;
            event.sampleOffset = metadata.samplePosition;

            inputEvents.add (event);
            activityIn.push (event);
            midiEventsSeen.fetch_add (1, std::memory_order_relaxed);
        }
        else
        {
            // SysEx, clock, transport: none of the graph's business, passed straight on.
            passThrough.addEvent (metadata.data, metadata.numBytes, metadata.samplePosition);
        }
    }

    midiMessages.clear();

    if (panicRequested.exchange (false))
        emitPanic (midiMessages, 0);

    ProcessContext context;
    context.numSamples = buffer.getNumSamples();
    context.sampleRate = getSampleRate() > 0.0 ? getSampleRate() : preparedSampleRate.load (std::memory_order_relaxed);

    // Not `playHead`: AudioProcessor keeps a member of that name, and shadowing it warns.
    if (auto* hostPlayHead = getPlayHead())
    {
        if (const auto position = hostPlayHead->getPosition())
        {
            context.transport.isPlaying = position->getIsPlaying();

            if (const auto bpm = position->getBpm())
                context.transport.bpm = *bpm;

            if (const auto ppq = position->getPpqPosition())
                context.transport.ppqPosition = *ppq;

            if (const auto signature = position->getTimeSignature())
            {
                context.transport.timeSigNumerator = signature->numerator;
                context.transport.timeSigDenominator = signature->denominator;
            }
        }
    }

    for (size_t i = 0; i < numMacros; ++i)
        macroValues[i] = macroParameters[i]->getValue();

    {
        const juce::SpinLock::ScopedTryLockType lock (graphLock);

        if (lock.isLocked() && graph != nullptr)
        {
            // Where automation enters the patch. One atomic store per driven parameter,
            // stepped at block boundaries -- there is no signal here to zipper, and an
            // event is either before the change or after it.
            macroRouting.apply (macroValues.data());

            graph->process (context, inputEvents, outputEvents);

            if (graph->consumeOverflowFlag())
                bufferOverflowed.store (true, std::memory_order_relaxed);
        }
        else
        {
            // No graph, or the message thread is rebuilding one: pass MIDI through
            // rather than going silent.
            outputEvents.clear();
            outputEvents.append (inputEvents);
        }
    }

    for (const auto& event : outputEvents)
    {
        const uint8_t bytes[] = { event.status, event.data1, event.data2 };
        midiMessages.addEvent (bytes, messageLengthFor (event.status), event.sampleOffset);
        activityOut.push (event);
        soundingNotes.follow (event);
    }

    midiMessages.addEvents (passThrough, 0, -1, 0);
}

void MopsAudioProcessor::emitPanic (juce::MidiBuffer& midi, int sampleOffset)
{
    // What we know is sounding, ended the way it began. This is the half that survives
    // being recorded and the half a receiver cannot decline to understand.
    soundingNotes.releaseAll ([&midi, sampleOffset] (int channel, int note)
    {
        const uint8_t noteOff[] = { static_cast<uint8_t> (0x80 | (channel - 1)),
                                    static_cast<uint8_t> (note), 0 };
        midi.addEvent (noteOff, 3, sampleOffset);
    });

    // And the sweep, for what we cannot know: a note our output never carried because
    // the patch sent it before this table existed -- the graph having just been freed
    // is exactly the moment that happens -- or one a receiver is holding for a reason
    // of its own.
    for (int channel = 1; channel <= 16; ++channel)
    {
        const uint8_t allNotesOff[] = { static_cast<uint8_t> (0xB0 | (channel - 1)), 123, 0 };
        midi.addEvent (allNotesOff, 3, sampleOffset);
    }
}

//==============================================================================
juce::File MopsAudioProcessor::getUserScriptDirectory()
{
    const auto directory = userDataDirectory().getChildFile ("scripts");

    directory.createDirectory();
    return directory;
}

void MopsAudioProcessor::loadScripts()
{
    scripts = createDefaultScriptRegistry (getUserScriptDirectory().getFullPathName().toStdString());

    registry = NodeRegistry {};
    registerScripts (registry, scripts);

    // The one node type whose script is not in the library: the patch carries it.
    registerScriptNode (registry);
}

juce::var MopsAudioProcessor::getCatalog() const
{
    auto catalog = graphjson::catalogToVar (registry);

    if (auto* root = catalog.getDynamicObject())
    {
        root->setProperty ("scripts", graphjson::scriptsToVar (scripts));

        // Not configured, not in the UI at all. The editor reads this one flag and draws
        // no assistant anywhere.
        auto* ai = new juce::DynamicObject();
        ai->setProperty ("available", assistant.isAvailable());
        ai->setProperty ("patchScope", assistant.patchScopeEnabled());
        root->setProperty ("ai", juce::var (ai));
    }

    return catalog;
}

juce::var MopsAudioProcessor::rescanScripts()
{
    const auto before = libraryFingerprint (scripts);

    loadScripts();

    // Reading the folder again is not the same as the folder having said something new,
    // and the editor now rescans whenever its window comes back to the front. Rebuilding
    // the patch there would restart every Lua state in it -- a note held would be
    // dropped, and everything a script had counted would go back to zero -- so a library
    // that says exactly what it said before leaves the graph where it is.
    if (libraryFingerprint (scripts) == before)
        return getCatalog();

    // The patch has to be built again: a node type may have gained a control, lost one,
    // or stopped existing. What that recompile says travels back with the catalogue --
    // a rescan that leaves the patch uncompilable keeps the old graph playing, and the
    // user has to be told rather than left wondering why nothing changed.
    const auto applied = applyDocument (getDocument());

    auto catalog = getCatalog();

    if (auto* root = catalog.getDynamicObject())
        root->setProperty ("apply", applied);

    return catalog;
}

//==============================================================================
juce::var MopsAudioProcessor::afterLibraryChange (const LibraryChange& change)
{
    // A refusal has written nothing, so there is nothing to rescan and no reason to
    // rebuild the patch -- the catalogue as it stands is still the truth.
    auto catalog = change.ok ? rescanScripts() : getCatalog();

    auto* result = new juce::DynamicObject();
    result->setProperty ("ok", change.ok);
    result->setProperty ("error", juce::String (change.error));
    result->setProperty ("type", juce::String (change.type));
    result->setProperty ("name", juce::String (change.name));
    result->setProperty ("clash", change.clash);

    if (auto* root = catalog.getDynamicObject())
        root->setProperty ("library", juce::var (result));

    return catalog;
}

juce::var MopsAudioProcessor::saveScript (const juce::String& location, const juce::String& name,
                                          const juce::String& source, bool overwrite)
{
    return afterLibraryChange (scripts.save (location.toStdString(), name.toStdString(),
                                             source.toStdString(), overwrite));
}

juce::var MopsAudioProcessor::renameScript (const juce::String& type, const juce::String& name)
{
    const auto change = scripts.rename (type.toStdString(), name.toStdString());

    // A library script's conversation is keyed on its node type, so a rename that felt
    // cosmetic would otherwise orphan it.
    if (change.ok && change.type != type.toStdString())
        assistant.renameScriptChat (type, juce::String (change.type));

    return afterLibraryChange (change);
}

juce::var MopsAudioProcessor::deleteScript (const juce::String& type)
{
    return afterLibraryChange (scripts.remove (type.toStdString()));
}

juce::var MopsAudioProcessor::readScript (const juce::String& type) const
{
    auto* result = new juce::DynamicObject();
    const auto* entry = scripts.find (type.toStdString());

    result->setProperty ("type", type);
    result->setProperty ("source", entry != nullptr ? juce::String (entry->source) : juce::String());
    result->setProperty ("name", entry != nullptr ? juce::String (entry->name) : juce::String());
    result->setProperty ("editable", entry != nullptr && entry->editable);
    result->setProperty ("error", entry != nullptr ? juce::String (entry->node.error)
                                                  : "there is no script called '" + type + "'");

    return juce::var (result);
}

//==============================================================================
juce::var MopsAudioProcessor::getDocument() const
{
    const juce::ScopedLock lock (documentLock);
    return document.clone();
}

juce::var MopsAudioProcessor::applyDocument (const juce::var& newDocument)
{
    auto* result = new juce::DynamicObject();

    GraphSpec spec;
    juce::String error;

    if (! graphjson::documentToSpec (newDocument, spec, error))
    {
        result->setProperty ("ok", false);

        juce::Array<juce::var> errors;
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("nodeId", "");
        entry->setProperty ("message", error);
        errors.add (juce::var (entry));
        result->setProperty ("errors", errors);

        return juce::var (result);
    }

    {
        const juce::ScopedLock lock (documentLock);
        document = newDocument.clone();
        restoreChatId (document);
    }

    auto compiled = compileGraph (spec, registry);

    if (! compiled.ok())
    {
        // Keep running whatever is already installed; the UI shows what went wrong. The
        // macros are left alone for the same reason: they describe the graph that is
        // playing, and resolving them against it would prune every mapping the patch on
        // screen has just made.
        result->setProperty ("ok", false);
        result->setProperty ("errors", graphjson::errorsToVar (compiled.errors));
        return juce::var (result);
    }

    // A document that says nothing about macros is not a document that clears them: the
    // editor sends the whole patch on every structural edit, and mappings are changed
    // through setMacros rather than through here. Only a document that actually carries
    // a macro section -- a saved state, a preset -- replaces what is there.
    {
        std::vector<std::string> nodeIds;
        nodeIds.reserve (spec.nodes.size());

        for (const auto& node : spec.nodes)
            nodeIds.push_back (node.id);

        const juce::ScopedLock lock (documentLock);

        if (const auto* root = newDocument.getDynamicObject(); root != nullptr && root->hasProperty ("macros"))
            macros = graphjson::documentToMacros (newDocument);

        // This is the moment the patch of record changes, and so the only moment at which a
        // mapping can be said to have lost its target. Everywhere else the graph is merely
        // behind the editor, and pruning against it would delete mappings onto nodes that
        // have just been drawn.
        macros = pruneMacrosToNodes (macros, nodeIds);
    }

    installGraph (std::move (compiled.graph));

    result->setProperty ("ok", true);
    result->setProperty ("macros", getMacros());
    result->setProperty ("errors", juce::Array<juce::var> {});

    // A script node's controls and ports come from the script that was just compiled,
    // so the inspector and the canvas learn about them here rather than waiting for the
    // next status poll.
    result->setProperty ("interfaces", nodeInterfaces());

    return juce::var (result);
}

void MopsAudioProcessor::saveDocument (const juce::var& newDocument)
{
    if (newDocument.getDynamicObject() == nullptr)
        return;

    const juce::ScopedLock lock (documentLock);
    document = newDocument.clone();
    restoreChatId (document);
}

void MopsAudioProcessor::restoreChatId (juce::var& target) const
{
    // The editor rebuilds the document from its own state on every edit, so a field it
    // knows nothing about does not survive the round trip. Rather than teach the UI to
    // carry an id it has no use for, it is put back here -- the one place that always
    // sees both the document going out and the document coming in.
    if (auto* root = target.getDynamicObject())
        root->setProperty ("chatId", assistant.patchChatId());
}

juce::var MopsAudioProcessor::nodeInterfaces()
{
    const juce::SpinLock::ScopedLockType lock (graphLock);
    return graph != nullptr ? graphjson::declaredInterfacesToVar (*graph) : juce::var (juce::Array<juce::var> {});
}

void MopsAudioProcessor::installGraph (std::unique_ptr<CompiledGraph> newGraph)
{
    PrepareInfo info;
    {
        const juce::SpinLock::ScopedLockType lock (graphLock);
        info = prepareInfo;
    }

    newGraph->prepare (info);
    newGraph->reset();

    std::vector<MacroDefinition> current;
    {
        const juce::ScopedLock lock (documentLock);
        current = macros;
    }

    std::unique_ptr<CompiledGraph> old;

    {
        const juce::SpinLock::ScopedLockType lock (graphLock);

        // The routing table holds pointers into the nodes of the graph it was resolved
        // against, so it dies with that graph and is resolved against the new one inside
        // the same lock -- closing the window where the audio thread would see an unrouted
        // graph. The return value is discarded on purpose: `rebuildMacroRouting()` below
        // does the message-thread housekeeping (updating `macros`, `document`, and host
        // readouts) outside the lock.
        macroRouting.clear();

        old = std::move (graph);
        graph = std::move (newGraph);

        if (graph != nullptr)
            macroRouting.resolve (current, *graph);
    }

    // Freeing the old graph (and with it any script runtimes) happens here, on the
    // message thread and outside the lock.
    old.reset();

    rebuildMacroRouting();

    // Whatever was held down through the old patch is now unreachable, so clear up.
    panic();
}

//==============================================================================
std::vector<MacroDefinition> MopsAudioProcessor::currentMacros() const
{
    std::vector<MacroDefinition> result;

    {
        const juce::ScopedLock lock (documentLock);
        result = macros;
    }

    for (size_t i = 0; i < numMacros && i < result.size(); ++i)
        result[i].value = macroParameters[i]->getValue();

    return result;
}

void MopsAudioProcessor::rebuildMacroRouting()
{
    // What each macro drives, when it drives exactly one thing: that is the case where
    // the host's automation lane can read in semitones or note names rather than in per
    // cent, so it is looked up here while the graph is held.
    std::array<std::optional<ParamDescriptor>, numMacros> readouts;
    std::vector<MacroDefinition> resolved;

    {
        const juce::ScopedLock lock (documentLock);
        resolved = macros;
    }

    {
        const juce::SpinLock::ScopedLockType lock (graphLock);

        if (graph == nullptr)
        {
            macroRouting.clear();
        }
        else
        {
            resolved = macroRouting.resolve (resolved, *graph);

            for (size_t i = 0; i < numMacros && i < resolved.size(); ++i)
            {
                if (resolved[i].targets.size() != 1)
                    continue;

                const auto& target = resolved[i].targets.front();

                if (auto* node = graph->findNode (target.nodeId))
                    if (const auto index = node->parameters.indexOf (target.paramId); index >= 0)
                        readouts[i] = node->parameters.getDescriptors()[static_cast<size_t> (index)];
            }
        }
    }

    {
        const juce::ScopedLock lock (documentLock);
        macros = resolved;

        auto withValues = macros;

        for (size_t i = 0; i < numMacros && i < withValues.size(); ++i)
            withValues[i].value = macroParameters[i]->getValue();

        document = graphjson::withMacros (document, withValues);
    }

    auto infoChanged = false;

    for (size_t i = 0; i < numMacros && i < resolved.size(); ++i)
    {
        const auto* mapping = readouts[i].has_value() ? &resolved[i].targets.front() : nullptr;
        const auto* descriptor = readouts[i].has_value() ? &readouts[i].value() : nullptr;

        infoChanged = macroParameters[i]->setReadout (resolved[i].name, descriptor, mapping) || infoChanged;
    }

    // Cubase re-reads names and step counts when told; several hosts do not, and keep
    // showing "Macro 3". The id never changes, so nothing breaks either way.
    if (infoChanged)
        updateHostDisplay (juce::AudioProcessorListener::ChangeDetails {}.withParameterInfoChanged (true));
}

//==============================================================================
juce::var MopsAudioProcessor::getMacros() const
{
    return graphjson::macrosToVar (currentMacros());
}

juce::var MopsAudioProcessor::setMacros (const juce::var& newMacros)
{
    // Read through the same door the document uses, so a macro section from the editor
    // and one from a file are held to exactly the same rules.
    auto* wrapper = new juce::DynamicObject();
    wrapper->setProperty ("macros", newMacros);

    {
        const juce::ScopedLock lock (documentLock);
        macros = graphjson::documentToMacros (juce::var (wrapper));
    }

    rebuildMacroRouting();

    return getMacros();
}

void MopsAudioProcessor::setMacroValue (int index, double value)
{
    if (juce::isPositiveAndBelow (index, (int) numMacros))
        macroParameters[(size_t) index]->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (float) value));
}

void MopsAudioProcessor::beginMacroGesture (int index)
{
    if (juce::isPositiveAndBelow (index, (int) numMacros))
        macroParameters[(size_t) index]->beginChangeGesture();
}

void MopsAudioProcessor::endMacroGesture (int index)
{
    if (juce::isPositiveAndBelow (index, (int) numMacros))
        macroParameters[(size_t) index]->endChangeGesture();
}

void MopsAudioProcessor::setNodeParameter (const juce::String& nodeId, const juce::String& paramId, double value)
{
    if (! std::isfinite (value))
        return;

    auto storedValue = value;
    auto rejected = false;

    {
        const juce::SpinLock::ScopedLockType lock (graphLock);

        if (graph != nullptr)
        {
            if (auto* node = graph->findNode (nodeId.toStdString()))
            {
                const auto id = paramId.toStdString();

                if (node->parameters.indexOf (id) >= 0)
                    rejected = ! node->parameters.setById (id, value, &storedValue);
            }
        }
    }

    if (rejected)
        return;

    // Keep the saved document in step, so the change survives a reload.
    const juce::ScopedLock lock (documentLock);

    if (auto* root = document.getDynamicObject())
    {
        const auto& nodes = root->getProperty ("nodes");

        if (nodes.isArray())
        {
            for (const auto& nodeVar : *nodes.getArray())
            {
                auto* nodeObject = nodeVar.getDynamicObject();

                if (nodeObject == nullptr || nodeObject->getProperty ("id").toString() != nodeId)
                    continue;

                auto params = nodeObject->getProperty ("params");

                if (params.getDynamicObject() == nullptr)
                {
                    params = juce::var (new juce::DynamicObject());
                    nodeObject->setProperty ("params", params);
                }

                params.getDynamicObject()->setProperty (paramId, storedValue);
                break;
            }
        }
    }
}

juce::var MopsAudioProcessor::checkScript (const juce::String& source) const
{
    auto* result = new juce::DynamicObject();
    result->setProperty ("error", juce::String (checkScriptSyntax (source.toStdString())));

    return juce::var (result);
}

//==============================================================================
juce::var MopsAudioProcessor::getStatus()
{
    auto* status = new juce::DynamicObject();

    juce::Array<juce::var> scriptStates;
    juce::Array<juce::var> logs;
    juce::var interfaces;

    {
        const juce::SpinLock::ScopedLockType lock (graphLock);

        // What is actually installed, as opposed to what the editor is showing.
        auto* graphInfo = new juce::DynamicObject();
        graphInfo->setProperty ("nodes", graph != nullptr ? (int) graph->getNumNodes() : 0);
        graphInfo->setProperty ("connections", graph != nullptr ? (int) graph->getNumConnections() : 0);
        status->setProperty ("graph", juce::var (graphInfo));

        if (graph != nullptr)
        {
            interfaces = graphjson::declaredInterfacesToVar (*graph);

            graph->visitNodes ([&] (const std::string& id, Node& node)
            {
                auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (&node);

                if (diagnostics == nullptr)
                    return;

                auto* entry = new juce::DynamicObject();
                entry->setProperty ("nodeId", juce::String (id));
                entry->setProperty ("error", juce::String (diagnostics->getErrorMessage()));
                scriptStates.add (juce::var (entry));

                for (const auto& message : diagnostics->takeLogMessages())
                {
                    auto* logEntry = new juce::DynamicObject();
                    logEntry->setProperty ("nodeId", juce::String (id));
                    logEntry->setProperty ("message", juce::String (message));
                    logs.add (juce::var (logEntry));

                    // Kept as well as handed over: the queue empties as it is read, and
                    // the assistant asking would otherwise take the monitor's lines.
                    recentLogs.add (juce::String (id) + ": " + juce::String (message));
                }
            });
        }
    }

    juce::Array<juce::var> midi;
    MidiEvent event;

    while (activityIn.pop (event))
        midi.add (midiEventToVar (event, "in"));

    while (activityOut.pop (event))
        midi.add (midiEventToVar (event, "out"));

    // Where the macros stand, so the editor's knobs follow a lane the host is driving.
    juce::Array<juce::var> macroValuesVar;

    for (size_t i = 0; i < numMacros; ++i)
        macroValuesVar.add (static_cast<double> (macroParameters[i]->getValue()));

    status->setProperty ("macros", macroValuesVar);
    status->setProperty ("scripts", scriptStates);
    status->setProperty ("interfaces", interfaces);
    status->setProperty ("logs", logs);
    status->setProperty ("midi", midi);
    status->setProperty ("overflow", bufferOverflowed.exchange (false, std::memory_order_relaxed));

    // Bounded: this is a rolling window for the assistant, not a transcript.
    while (recentLogs.size() > 40)
        recentLogs.remove (0);

    return juce::var (status);
}

//==============================================================================
// The assistant's side of the processor. Everything here runs on the message thread.

juce::var MopsAudioProcessor::status()
{
    auto* result = new juce::DynamicObject();

    juce::Array<juce::var> scriptStates;

    {
        const juce::SpinLock::ScopedLockType lock (graphLock);

        if (graph != nullptr)
        {
            graph->visitNodes ([&] (const std::string& id, Node& node)
            {
                auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (&node);

                if (diagnostics == nullptr || diagnostics->getErrorMessage().empty())
                    return;

                auto* entry = new juce::DynamicObject();
                entry->setProperty ("nodeId", juce::String (id));
                entry->setProperty ("error", juce::String (diagnostics->getErrorMessage()));
                scriptStates.add (juce::var (entry));
            });
        }
    }

    juce::Array<juce::var> logs;

    for (const auto& line : recentLogs)
        logs.add (line);

    result->setProperty ("scripts", scriptStates);
    result->setProperty ("logs", logs);

    // A count rather than a list, because the list is the monitor's and reading it would
    // empty it. What the assistant needs from it is only whether anything is arriving.
    result->setProperty ("midiEvents", (int) juce::jmin<uint64_t> (midiEventsSeen.load (std::memory_order_relaxed),
                                                                   1000000));

    return juce::var (result);
}

const ParamDescriptor* MopsAudioProcessor::codeParameterFor (const juce::String& nodeType) const
{
    const auto* descriptor = registry.find (nodeType.toStdString());

    if (descriptor == nullptr)
        return nullptr;

    for (const auto& parameter : descriptor->parameters)
        if (parameter.type == ParamType::code)
            return &parameter;

    return nullptr;
}

juce::String MopsAudioProcessor::scriptSource (const juce::String& target, juce::String& error)
{
    // A node id first: inside a patch that is what "this script" means, and a node id
    // and a node type can never be confused for each other by accident because a node
    // id carries the number the canvas minted.
    const auto currentDocument = getDocument();

    if (auto* nodes = currentDocument.getProperty ("nodes", {}).getArray())
    {
        for (const auto& node : *nodes)
        {
            if (node.getProperty ("id", "").toString() != target)
                continue;

            const auto type = node.getProperty ("type", "").toString();
            const auto* parameter = codeParameterFor (type);

            if (parameter == nullptr)
            {
                error = "the node '" + target + "' is a " + type + ", which carries no script";
                return {};
            }

            return node.getProperty ("params", {}).getProperty (juce::String (parameter->id), "").toString();
        }
    }

    const auto* entry = scripts.find (target.toStdString());

    if (entry == nullptr)
    {
        error = "there is no node and no node type called '" + target + "'";
        return {};
    }

    return juce::String (entry->source);
}

juce::String MopsAudioProcessor::checkScriptSource (const juce::String& source)
{
    // `inspectScript`, not `checkScriptSyntax`. The editor's check is parse-only on
    // purpose -- it runs on somebody's keystrokes, and a half-written script must not be
    // executed -- but the assistant's is neither per-keystroke nor written by a person
    // watching the line numbers. Running the top level is what catches a `.range()` given
    // the wrong thing, a helper called before it exists, a table built wrong: the
    // mistakes a model makes, none of which are syntax.
    //
    // It still says nothing about what the script *does*. A script can load perfectly and
    // be inert, and no check short of playing a note into it would know.
    const auto interface = inspectScript (source.toStdString());
    return juce::String (interface.error);
}

juce::String MopsAudioProcessor::applyScript (const juce::String& target, const juce::String& source)
{
    auto updated = getDocument();
    auto found = false;

    if (auto* nodes = updated.getProperty ("nodes", {}).getArray())
    {
        for (auto& node : *nodes)
        {
            if (node.getProperty ("id", "").toString() != target)
                continue;

            const auto* parameter = codeParameterFor (node.getProperty ("type", "").toString());

            if (parameter == nullptr)
                return "the node '" + target + "' carries no script";

            auto params = node.getProperty ("params", {});

            if (params.getDynamicObject() == nullptr)
            {
                params = juce::var (new juce::DynamicObject());
                node.getDynamicObject()->setProperty ("params", params);
            }

            params.getDynamicObject()->setProperty (juce::String (parameter->id), source);
            found = true;
            break;
        }
    }

    if (found)
    {
        // Through the same door a person's edit goes through: this recompiles the patch
        // and swaps the graph, and a script that does not compile is reported exactly as
        // one somebody typed would be.
        const auto applied = applyDocument (updated);

        if (! static_cast<bool> (applied.getProperty ("ok", false)))
        {
            const auto* errors = applied.getProperty ("errors", {}).getArray();

            return errors != nullptr && ! errors->isEmpty()
                       ? errors->getReference (0).getProperty ("message", "").toString()
                       : "the patch would not compile";
        }

        tellEditorTheDocumentChanged();
        return {};
    }

    //==============================================================================
    // Not a node in the patch, so it is a script in the library. Same door again:
    // `saveScript` writes, rescans and recompiles in one call.
    const auto* entry = scripts.find (target.toStdString());

    if (entry == nullptr)
        return "there is no node and no node type called '" + target + "'";

    if (! entry->editable)
        return "'" + target + "' is a built-in node type, which is not yours to change. "
               "Save it into your own library under a new name instead.";

    const auto result = saveScript (juce::String (entry->location), juce::String (entry->name), source, true);
    const auto library = result.getProperty ("library", {});

    if (! static_cast<bool> (library.getProperty ("ok", false)))
        return library.getProperty ("error", "the script could not be saved").toString();

    // A node type just changed, so the palette and every node of that type on the canvas
    // are describing a script that is no longer the one running.
    tellEditorTheDocumentChanged();
    return {};
}

juce::String MopsAudioProcessor::applyPatch (const juce::var& newDocument)
{
    const auto applied = applyDocument (newDocument);

    if (static_cast<bool> (applied.getProperty ("ok", false)))
    {
        tellEditorTheDocumentChanged();
        return {};
    }

    const auto* errors = applied.getProperty ("errors", {}).getArray();

    return errors != nullptr && ! errors->isEmpty()
               ? errors->getReference (0).getProperty ("message", "").toString()
               : "the patch would not compile";
}

/** The editor is looking at the patch it last sent, which is no longer the patch.

    Every accepted proposal goes through here. Without it the engine runs the new script
    and the code editor shows the old one, which is the disagreement `AGENTS.md` says to
    watch for -- and the assistant is the only thing in mops that can change a script
    without the editor having been the one to do it. */
void MopsAudioProcessor::tellEditorTheDocumentChanged()
{
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        if (auto* editor = dynamic_cast<MopsAudioProcessorEditor*> (getActiveEditor()))
            editor->documentChangedExternally();

        return;
    }

    // Hosts may call `setStateInformation()` off the message thread, and `getActiveEditor()`
    // is message-thread-only. Post with our lifetime token so we look up the editor there.
    const auto token = alive;
    juce::MessageManager::callAsync ([this, token]
    {
        if (! token->load (std::memory_order_acquire))
            return;

        if (auto* editor = dynamic_cast<MopsAudioProcessorEditor*> (getActiveEditor()))
            editor->documentChangedExternally();
    });
}

//==============================================================================
juce::var MopsAudioProcessor::setAiConfig (const juce::var& config, const juce::String& key, bool keyProvided)
{
    assistant.setConfig (config, key, keyProvided);
    assistant.rescanReference();
    return assistant.configToVar();
}

juce::var MopsAudioProcessor::getAiChat (const juce::String& scopeKey)
{
    return assistant.chatToVar (ai::Scope::fromKey (scopeKey));
}

juce::var MopsAudioProcessor::sendAiMessage (const juce::String& scopeKey, const juce::String& text,
                                             const juce::String& selection)
{
    const auto scope = ai::Scope::fromKey (scopeKey);
    assistant.send (scope, text, selection);
    return assistant.chatToVar (scope);
}

juce::var MopsAudioProcessor::clearAiChat (const juce::String& scopeKey)
{
    const auto scope = ai::Scope::fromKey (scopeKey);
    assistant.clearChat (scope);
    return assistant.chatToVar (scope);
}

juce::var MopsAudioProcessor::acceptAiProposal (const juce::String& scopeKey, const juce::String& proposalId)
{
    return assistant.acceptProposal (ai::Scope::fromKey (scopeKey), proposalId);
}

juce::var MopsAudioProcessor::discardAiProposal (const juce::String& scopeKey, const juce::String& proposalId)
{
    return assistant.discardProposal (ai::Scope::fromKey (scopeKey), proposalId);
}

juce::var MopsAudioProcessor::undoAiProposal (const juce::String& scopeKey, const juce::String& proposalId)
{
    return assistant.undoProposal (ai::Scope::fromKey (scopeKey), proposalId);
}

juce::var MopsAudioProcessor::deleteAiChat (const juce::String& id)
{
    assistant.deleteChat (id);
    return assistant.listChats();
}

//==============================================================================
void MopsAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // The macro values are written down as they stand rather than as the document last
    // saw them, because the host has been moving them since.
    const auto json = juce::JSON::toString (graphjson::withMacros (getDocument(), currentMacros()), false);
    destData.replaceAll (json.toRawUTF8(), json.getNumBytesAsUTF8());
}

void MopsAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    const auto json = juce::String::fromUTF8 (static_cast<const char*> (data), sizeInBytes);
    const auto parsed = juce::JSON::parse (json);

    if (parsed.getDynamicObject() == nullptr)
        return;

    // Before the document is applied, because applying it writes the id back into what
    // is stored -- and an instance duplicated in the DAW arrives here holding the same
    // id as the one it was copied from, which is where that gets forked.
    assistant.adoptPatchChatId (parsed.getProperty ("chatId", "").toString());

    applyDocument (parsed);

    // The saved values are a fallback, not an authority: a lane with automation on it
    // overwrites them on the first block, which is right -- the lane is what the user
    // drew. Restoring them is for every other case, where nothing else would.
    // setValue() rather than setValueNotifyingHost(), so loading a state does not mark
    // the host project dirty or record an automation jump.
    const auto saved = graphjson::documentToMacros (parsed);

    for (size_t i = 0; i < numMacros && i < saved.size(); ++i)
    {
        const auto clamped = juce::jlimit (0.0f, 1.0f, (float) saved[i].value);
        macroParameters[i]->setValue (clamped);
        macroParameters[i]->sendValueChangedMessageToListeners (clamped);
    }

    tellEditorTheDocumentChanged();
}

//==============================================================================
juce::AudioProcessorEditor* MopsAudioProcessor::createEditor()
{
    return new MopsAudioProcessorEditor (*this);
}

} // namespace mops

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new mops::MopsAudioProcessor();
}
