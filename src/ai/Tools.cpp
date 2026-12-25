#include "Tools.h"

#include "PatchDiff.h"

namespace mops::ai
{

namespace
{

juce::var schemaObject (const juce::var& properties, const juce::StringArray& required)
{
    auto* schema = new juce::DynamicObject();
    schema->setProperty ("type", "object");
    schema->setProperty ("properties", properties);

    juce::Array<juce::var> requiredNames;

    for (const auto& name : required)
        requiredNames.add (name);

    schema->setProperty ("required", requiredNames);
    return juce::var (schema);
}

juce::var stringProperty (const juce::String& description)
{
    auto* property = new juce::DynamicObject();
    property->setProperty ("type", "string");
    property->setProperty ("description", description);
    return juce::var (property);
}

juce::var tool (const juce::String& name, const juce::String& description, const juce::var& schema)
{
    auto* entry = new juce::DynamicObject();
    entry->setProperty ("name", name);
    entry->setProperty ("description", description);
    entry->setProperty ("parameters", schema);
    return juce::var (entry);
}

juce::var noArguments()
{
    return schemaObject (juce::var (new juce::DynamicObject()), {});
}

//==============================================================================
/** The catalogue is the biggest thing the model can ask for, and most of it is of no
    use to it -- default values, ranges of controls it is not touching. This keeps the
    shape of every node type and drops the detail, which is the difference between
    fitting in a small window and not. */
juce::var condensedCatalogue (const juce::var& catalogue)
{
    juce::Array<juce::var> types;

    if (auto* nodeTypes = catalogue.getProperty ("nodeTypes", {}).getArray())
    {
        for (const auto& nodeType : *nodeTypes)
        {
            auto* entry = new juce::DynamicObject();
            entry->setProperty ("type", nodeType.getProperty ("type", ""));
            entry->setProperty ("name", nodeType.getProperty ("name", ""));
            entry->setProperty ("category", nodeType.getProperty ("category", ""));
            entry->setProperty ("about", nodeType.getProperty ("description", ""));
            entry->setProperty ("role", nodeType.getProperty ("role", ""));

            const auto portNames = [] (const juce::var& ports)
            {
                juce::StringArray names;

                if (auto* list = ports.getArray())
                    for (const auto& port : *list)
                        names.add (port.getProperty ("name", "").toString());

                return names.joinIntoString (", ");
            };

            entry->setProperty ("inputs", portNames (nodeType.getProperty ("inputs", {})));
            entry->setProperty ("outputs", portNames (nodeType.getProperty ("outputs", {})));

            if (const auto inlets = portNames (nodeType.getProperty ("inlets", {})); inlets.isNotEmpty())
                entry->setProperty ("inlets", inlets);

            if (const auto outlets = portNames (nodeType.getProperty ("outlets", {})); outlets.isNotEmpty())
                entry->setProperty ("outlets", outlets);

            juce::Array<juce::var> parameters;

            if (auto* list = nodeType.getProperty ("parameters", {}).getArray())
            {
                for (const auto& parameter : *list)
                {
                    auto* condensed = new juce::DynamicObject();
                    condensed->setProperty ("id", parameter.getProperty ("id", ""));
                    condensed->setProperty ("name", parameter.getProperty ("name", ""));
                    condensed->setProperty ("type", parameter.getProperty ("type", ""));

                    if (const auto min = parameter.getProperty ("min", {}); ! min.isVoid())
                        condensed->setProperty ("min", min);

                    if (const auto max = parameter.getProperty ("max", {}); ! max.isVoid())
                        condensed->setProperty ("max", max);

                    if (const auto choices = parameter.getProperty ("choices", {});
                        choices.isArray() && ! choices.getArray()->isEmpty())
                        condensed->setProperty ("choices", choices);

                    parameters.add (juce::var (condensed));
                }
            }

            entry->setProperty ("parameters", parameters);
            types.add (juce::var (entry));
        }
    }

    return types;
}

juce::var argumentsOf (const ToolCall& call, juce::String& error)
{
    if (call.arguments.trim().isEmpty())
        return juce::var (new juce::DynamicObject());

    const auto parsed = juce::JSON::parse (call.arguments);

    if (parsed.getDynamicObject() == nullptr)
    {
        error = "the arguments were not a JSON object: " + call.arguments.substring (0, 200);
        return {};
    }

    return parsed;
}

ToolResult failure (const juce::String& why)
{
    return { "error: " + why, {}, why };
}

} // anonymous namespace

//==============================================================================
juce::var toolSchemas (const ToolContext& context)
{
    juce::Array<juce::var> tools;

    const auto patchScope = context.scope.kind == ScopeKind::patch;

    tools.add (tool ("check_script",
                     "Load a mops Lua script and find out whether it compiles and runs its top "
                     "level -- which is where its controls and its ports are declared. Changes "
                     "nothing in the patch. Always check a script this way before proposing it. "
                     "It says nothing about what the script does with an event: a script that "
                     "loads can still be inert, so read your own handlers for whether the first "
                     "thing they do is return.",
                     schemaObject ([]
                     {
                         auto* properties = new juce::DynamicObject();
                         properties->setProperty ("source", stringProperty ("the whole script"));
                         return juce::var (properties);
                     }(), { "source" })));

    tools.add (tool ("read_reference",
                     "Read the Lua of one node type mops ships with, or one of the user's own "
                     "notes. Use the names from the index in the system prompt. The API is "
                     "already stated there in full -- this is for seeing how something was "
                     "actually written.",
                     schemaObject ([]
                     {
                         auto* properties = new juce::DynamicObject();
                         properties->setProperty ("name", stringProperty ("for example node/delay"));
                         return juce::var (properties);
                     }(), { "name" })));

    tools.add (tool ("get_script",
                     patchScope ? "Read the Lua of a script node in the patch, by node id, or of a "
                                  "node type in the library, by type."
                                : "Read the script this conversation is about. Takes no arguments "
                                  "unless you want a different one.",
                     schemaObject ([]
                     {
                         auto* properties = new juce::DynamicObject();
                         properties->setProperty ("target", stringProperty ("a node id or a node type; "
                                                                            "empty means the one in scope"));
                         return juce::var (properties);
                     }(), {})));

    tools.add (tool ("get_status",
                     "What the running patch is doing right now: script errors, what log() said, "
                     "and how many MIDI events have reached the plugin. A midiEvents count of zero "
                     "means no MIDI is arriving at all, which is a host routing problem rather than "
                     "a patch problem.",
                     noArguments()));

    tools.add (tool ("propose_script",
                     "Offer a new version of a script. This does not apply anything: the person "
                     "sees a diff and decides. Check it compiles first.",
                     schemaObject ([&]
                     {
                         auto* properties = new juce::DynamicObject();
                         properties->setProperty ("source", stringProperty ("the whole script, not a fragment"));
                         properties->setProperty ("target", stringProperty ("a node id or node type; "
                                                                            "empty means the one in scope"));
                         return juce::var (properties);
                     }(), { "source" })));

    if (patchScope)
    {
        tools.add (tool ("get_patch",
                         "The whole patch: its nodes, their parameters, and the cables between them.",
                         noArguments()));

        tools.add (tool ("get_catalog",
                         "Every node type available, with its ports and its parameters.",
                         noArguments()));

        tools.add (tool ("propose_patch",
                         "Offer a new version of the whole patch document. Same shape as get_patch "
                         "returns. This does not apply anything: the person sees what it changes "
                         "and decides.",
                         schemaObject ([]
                         {
                             auto* properties = new juce::DynamicObject();

                             auto* document = new juce::DynamicObject();
                             document->setProperty ("type", "object");
                             document->setProperty ("description", "the complete document, with version, nodes and connections");
                             properties->setProperty ("document", juce::var (document));

                             return juce::var (properties);
                         }(), { "document" })));
    }

    return tools;
}

//==============================================================================
ToolResult dispatchTool (const ToolCall& call, const ToolContext& context)
{
    if (context.host == nullptr)
        return failure ("there is nothing to ask");

    juce::String error;
    const auto arguments = argumentsOf (call, error);

    if (error.isNotEmpty())
        return failure (error);

    const auto patchScope = context.scope.kind == ScopeKind::patch;

    //==============================================================================
    if (call.name == "check_script")
    {
        const auto source = arguments.getProperty ("source", "").toString();

        if (source.trim().isEmpty())
            return failure ("check_script needs the script in `source`");

        const auto problem = context.host->checkScriptSource (source);

        return { problem.isEmpty()
                     ? "ok: it loads, and its controls and ports are declared. This says nothing "
                       "about what it does with an event."
                     : "does not load: " + problem,
                 {},
                 problem.isEmpty() ? "checked the script — it loads" : "checked the script — " + problem };
    }

    //==============================================================================
    if (call.name == "read_reference")
    {
        if (context.reference == nullptr)
            return failure ("there is no reference material in this build");

        const auto name = arguments.getProperty ("name", "").toString();
        const auto* entry = context.reference->find (name);

        if (entry == nullptr)
            return failure ("there is nothing called '" + name + "'. The names are in the index above.");

        return { entry->text, {}, "read " + entry->name };
    }

    //==============================================================================
    if (call.name == "get_script")
    {
        auto target = arguments.getProperty ("target", "").toString().trim();

        if (target.isEmpty())
            target = context.scope.target;

        if (target.isEmpty())
            return failure ("get_script needs a node id or a node type in `target`");

        juce::String problem;
        const auto source = context.host->scriptSource (target, problem);

        if (problem.isNotEmpty())
            return failure (problem);

        return { source, {}, "read the script of " + target };
    }

    //==============================================================================
    if (call.name == "get_status")
        return { juce::JSON::toString (context.host->status(), true), {}, "looked at what the patch is doing" };

    if (call.name == "get_patch")
    {
        if (! patchScope)
            return failure ("this conversation is about one script, not the patch");

        return { juce::JSON::toString (context.host->patchDocument(), true), {}, "read the patch" };
    }

    if (call.name == "get_catalog")
    {
        if (! patchScope)
            return failure ("this conversation is about one script, not the patch");

        return { juce::JSON::toString (condensedCatalogue (context.host->catalogue()), true),
                 {},
                 "read the node catalogue" };
    }

    //==============================================================================
    if (call.name == "propose_script")
    {
        const auto source = arguments.getProperty ("source", "").toString();

        if (source.trim().isEmpty())
            return failure ("propose_script needs the whole script in `source`");

        auto target = arguments.getProperty ("target", "").toString().trim();

        if (target.isEmpty())
            target = context.scope.target;

        if (target.isEmpty())
            return failure ("propose_script needs a node id or a node type in `target`");

        // Refused rather than proposed: a script that does not compile is not a thing to
        // ask somebody to read a diff of, and the model has check_script to find out.
        if (const auto problem = context.host->checkScriptSource (source); problem.isNotEmpty())
            return failure ("that script does not compile, so it was not offered: " + problem);

        if (context.offered != nullptr)
            for (const auto& already : *context.offered)
                if (already.kind == Proposal::Kind::script && already.target == target
                    && already.source == source && ! already.discarded)
                    return failure ("you have already offered exactly this script. It is on "
                                    "screen waiting for the person to accept or discard it. "
                                    "Do not offer it again -- either say what you are waiting "
                                    "for, or do something different.");

        juce::String problem;
        const auto previous = context.host->scriptSource (target, problem);

        Proposal proposal;
        proposal.kind = Proposal::Kind::script;
        proposal.target = target;
        proposal.source = source;
        proposal.previousSource = previous;
        proposal.hadPrevious = problem.isEmpty();
        proposal.summary = describeScriptChange (previous, source);

        if (proposal.summary.isEmpty())
            proposal.summary = "the script is already exactly this";

        return { "offered. The person sees a diff and decides; do not offer the same script again.",
                 proposal,
                 "offered a new script for " + target };
    }

    //==============================================================================
    if (call.name == "propose_patch")
    {
        if (! patchScope)
            return failure ("this conversation is about one script, not the patch");

        const auto document = arguments.getProperty ("document", {});

        if (document.getDynamicObject() == nullptr)
            return failure ("propose_patch needs the whole document object in `document`");

        if (document.getProperty ("nodes", {}).getArray() == nullptr)
            return failure ("that document has no `nodes` array");

        if (context.offered != nullptr)
            for (const auto& already : *context.offered)
                if (already.kind == Proposal::Kind::patch && ! already.discarded
                    && juce::JSON::toString (already.document, true) == juce::JSON::toString (document, true))
                    return failure ("you have already offered exactly this patch. It is on "
                                    "screen waiting for the person to decide. Do not offer it "
                                    "again.");

        const auto previous = context.host->patchDocument();

        Proposal proposal;
        proposal.kind = Proposal::Kind::patch;
        proposal.document = document;
        proposal.previousDocument = previous;
        proposal.hadPrevious = true;
        proposal.summary = describePatchChange (previous, document);

        if (proposal.summary.isEmpty())
            return failure ("that document is the patch as it already is");

        return { "offered. The person sees what it changes and decides.", proposal, "offered a patch" };
    }

    return failure ("there is no tool called '" + call.name + "'");
}

//==============================================================================
juce::String extractFencedCode (const juce::String& text)
{
    auto start = text.indexOf ("```");

    if (start < 0)
        return {};

    // Whatever follows the fence on that line is a language tag, not code.
    const auto afterFence = text.indexOfChar (start, '\n');

    if (afterFence < 0)
        return {};

    const auto end = text.indexOf (afterFence, "```");

    if (end < 0)
        return {};

    return text.substring (afterFence + 1, end).trimCharactersAtEnd ("\n ");
}

} // namespace mops::ai
