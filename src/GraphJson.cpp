#include "GraphJson.h"

#include <algorithm>

namespace mops::graphjson
{

namespace
{

const char* paramTypeName (ParamType type)
{
    switch (type)
    {
        case ParamType::number:  return "number";
        case ParamType::integer: return "integer";
        case ParamType::toggle:  return "toggle";
        case ParamType::choice:  return "choice";
        case ParamType::note:    return "note";
        case ParamType::channel: return "channel";
        case ParamType::cc:      return "cc";
        case ParamType::text:    return "text";
        case ParamType::textarea: return "textarea";
        case ParamType::code:    return "code";
    }

    return "number";
}

const char* roleName (NodeRole role)
{
    switch (role)
    {
        case NodeRole::source: return "source";
        case NodeRole::sink:   return "sink";
        case NodeRole::normal: break;
    }

    return "normal";
}

juce::var portsToVar (const std::vector<PortDescriptor>& ports)
{
    juce::Array<juce::var> result;

    for (const auto& port : ports)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("name", juce::String (port.name));

        if (! port.description.empty())
            object->setProperty ("description", juce::String (port.description));

        result.add (juce::var (object));
    }

    return result;
}

juce::var parametersToVar (const std::vector<ParamDescriptor>& parameters)
{
    juce::Array<juce::var> result;

    for (const auto& p : parameters)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", juce::String (p.id));
        object->setProperty ("name", juce::String (p.name));
        object->setProperty ("type", juce::String (paramTypeName (p.type)));

        if (p.isTextual())
        {
            object->setProperty ("defaultText", juce::String (p.defaultText));
        }
        else
        {
            object->setProperty ("min", p.minValue);
            object->setProperty ("max", p.maxValue);
            object->setProperty ("step", p.step);
            object->setProperty ("default", p.defaultValue);
        }

        if (! p.choices.empty())
        {
            juce::Array<juce::var> choices;

            for (const auto& choice : p.choices)
                choices.add (juce::String (choice));

            object->setProperty ("choices", choices);
        }

        if (! p.unit.empty())
            object->setProperty ("unit", juce::String (p.unit));

        if (! p.description.empty())
            object->setProperty ("description", juce::String (p.description));

        result.add (juce::var (object));
    }

    return result;
}

} // anonymous namespace

//==============================================================================
juce::var declaredInterfacesToVar (CompiledGraph& graph)
{
    juce::Array<juce::var> result;

    graph.visitNodes ([&result] (const std::string& id, Node& node)
    {
        const auto* parameters = node.declaredParameters();
        const auto* ports = node.declaredNode();

        // A script with an outlet and no controls has something to say here too, so it
        // is either of the two that puts a node in this list rather than both.
        if (parameters == nullptr && ports == nullptr)
            return;

        auto* entry = new juce::DynamicObject();
        entry->setProperty ("nodeId", juce::String (id));

        if (parameters != nullptr)
            entry->setProperty ("parameters", parametersToVar (*parameters));

        if (ports != nullptr)
        {
            entry->setProperty ("inputs", portsToVar (ports->inputs));
            entry->setProperty ("outputs", portsToVar (ports->outputs));
            entry->setProperty ("inlets", portsToVar (ports->inlets));
            entry->setProperty ("outlets", portsToVar (ports->outlets));

            // Said only when the node said it: an empty name is not a node called
            // nothing, it is a node happy with the one its type has.
            if (! ports->name.empty())
                entry->setProperty ("name", juce::String (ports->name));

            if (! ports->category.empty())
                entry->setProperty ("category", juce::String (ports->category));

            if (! ports->description.empty())
                entry->setProperty ("description", juce::String (ports->description));
        }

        result.add (juce::var (entry));
    });

    return result;
}

//==============================================================================
juce::var catalogToVar (const NodeRegistry& registry)
{
    juce::Array<juce::var> types;

    for (const auto& descriptor : registry.all())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("type", juce::String (descriptor.type));
        object->setProperty ("name", juce::String (descriptor.name));
        object->setProperty ("category", juce::String (descriptor.category));
        object->setProperty ("description", juce::String (descriptor.description));
        object->setProperty ("role", juce::String (roleName (descriptor.role)));

        // Where the type comes from, for the types a script defines. Everything the
        // UI needs to say "this one is yours to edit" and "this one ships with mops".
        if (! descriptor.scriptLocation.empty())
        {
            auto* script = new juce::DynamicObject();
            script->setProperty ("location", juce::String (descriptor.scriptLocation));
            script->setProperty ("editable", descriptor.editable);
            object->setProperty ("script", juce::var (script));
        }

        object->setProperty ("inputs", portsToVar (descriptor.inputs));
        object->setProperty ("outputs", portsToVar (descriptor.outputs));

        // The signal ports are published even when there are none, so the editor can
        // tell a node type that has nothing to announce from one it has not read yet.
        object->setProperty ("inlets", portsToVar (descriptor.inlets));
        object->setProperty ("outlets", portsToVar (descriptor.outlets));
        object->setProperty ("parameters", parametersToVar (descriptor.parameters));

        types.add (juce::var (object));
    }

    auto* root = new juce::DynamicObject();
    root->setProperty ("nodeTypes", types);
    return juce::var (root);
}

//==============================================================================
juce::var scriptsToVar (const ScriptRegistry& scripts)
{
    juce::Array<juce::var> locations;

    for (const auto& location : scripts.locations())
    {
        juce::Array<juce::var> members;

        for (const auto& entry : scripts.all())
        {
            if (entry.location != location.id)
                continue;

            // Both names: the file is what a rename changes and the library list shows,
            // the declared one is what the palette writes on the node. A script that
            // does not compile has only the first, and its error is why.
            auto* script = new juce::DynamicObject();
            script->setProperty ("type", juce::String (entry.type));
            script->setProperty ("name", juce::String (entry.name));
            script->setProperty ("label", juce::String (entry.node.name));
            script->setProperty ("error", juce::String (entry.node.error));
            members.add (juce::var (script));
        }

        auto* object = new juce::DynamicObject();
        object->setProperty ("id", juce::String (location.id));
        object->setProperty ("name", juce::String (location.name));
        object->setProperty ("directory", juce::String (location.directory));
        object->setProperty ("editable", location.editable);
        object->setProperty ("scripts", members);
        locations.add (juce::var (object));
    }

    juce::Array<juce::var> problems;

    for (const auto& problem : scripts.problems())
        problems.add (juce::String (problem));

    auto* root = new juce::DynamicObject();
    root->setProperty ("locations", locations);
    root->setProperty ("problems", problems);

    return juce::var (root);
}

//==============================================================================
bool documentToSpec (const juce::var& document, GraphSpec& spec, juce::String& error)
{
    const auto* root = document.getDynamicObject();

    if (root == nullptr)
    {
        error = "the document is not a JSON object";
        return false;
    }

    const auto& nodes = root->getProperty ("nodes");

    if (! nodes.isArray())
    {
        error = "the document has no 'nodes' array";
        return false;
    }

    for (const auto& nodeVar : *nodes.getArray())
    {
        const auto* nodeObject = nodeVar.getDynamicObject();

        if (nodeObject == nullptr)
        {
            error = "a node entry is not an object";
            return false;
        }

        NodeSpec node;
        node.id = nodeObject->getProperty ("id").toString().toStdString();
        node.type = nodeObject->getProperty ("type").toString().toStdString();

        if (node.id.empty() || node.type.empty())
        {
            error = "a node is missing its id or type";
            return false;
        }

        if (const auto* params = nodeObject->getProperty ("params").getDynamicObject())
        {
            for (const auto& property : params->getProperties())
            {
                const auto key = property.name.toString().toStdString();

                // Strings become text parameters (a script body, say); everything else
                // is a live numeric parameter.
                if (property.value.isString())
                    node.textParams[key] = property.value.toString().toStdString();
                else if (property.value.isBool())
                    node.params[key] = static_cast<bool> (property.value) ? 1.0 : 0.0;
                else if (property.value.isDouble() || property.value.isInt() || property.value.isInt64())
                    node.params[key] = static_cast<double> (property.value);
            }
        }

        spec.nodes.push_back (std::move (node));
    }

    const auto& connections = root->getProperty ("connections");

    if (connections.isArray())
    {
        for (const auto& connectionVar : *connections.getArray())
        {
            const auto* object = connectionVar.getDynamicObject();

            if (object == nullptr)
                continue;

            ConnectionSpec connection;
            connection.fromNode = object->getProperty ("from").toString().toStdString();
            connection.toNode = object->getProperty ("to").toString().toStdString();
            connection.fromPort = static_cast<int> (object->getProperty ("fromPort"));
            connection.toPort = static_cast<int> (object->getProperty ("toPort"));

            // Absent means MIDI, which is what every patch written before signals
            // existed says by saying nothing.
            if (object->getProperty ("kind").toString() == "signal")
                connection.kind = ConnectionKind::signal;

            if (connection.fromNode.empty() || connection.toNode.empty())
            {
                error = "a connection is missing its endpoints";
                return false;
            }

            spec.connections.push_back (std::move (connection));
        }
    }

    return true;
}

//==============================================================================
std::vector<MacroDefinition> documentToMacros (const juce::var& document)
{
    std::vector<MacroDefinition> macros (numMacros);

    const auto* root = document.getDynamicObject();

    if (root == nullptr)
        return macros;

    const auto& entries = root->getProperty ("macros");

    if (! entries.isArray())
        return macros;

    // Fewer entries than we have macros leaves the rest empty; more than we have is a
    // patch from a version that is not this one, and the extras are simply not ours.
    const auto count = std::min (static_cast<size_t> (entries.getArray()->size()), numMacros);

    for (size_t i = 0; i < count; ++i)
    {
        const auto* entry = (*entries.getArray())[static_cast<int> (i)].getDynamicObject();

        if (entry == nullptr)
            continue;

        auto& macro = macros[i];
        macro.name = entry->getProperty ("name").toString().toStdString();
        macro.value = std::clamp (static_cast<double> (entry->getProperty ("value")), 0.0, 1.0);

        const auto& targets = entry->getProperty ("targets");

        if (! targets.isArray())
            continue;

        for (const auto& targetVar : *targets.getArray())
        {
            const auto* object = targetVar.getDynamicObject();

            if (object == nullptr)
                continue;

            MacroTarget target;
            target.nodeId = object->getProperty ("node").toString().toStdString();
            target.paramId = object->getProperty ("param").toString().toStdString();

            if (target.nodeId.empty() || target.paramId.empty())
                continue;

            // A range is either written out in full or left to the parameter itself;
            // half a range would mean guessing which half.
            if (object->hasProperty ("min") && object->hasProperty ("max"))
            {
                target.min = static_cast<double> (object->getProperty ("min"));
                target.max = static_cast<double> (object->getProperty ("max"));
            }

            macro.targets.push_back (std::move (target));
        }
    }

    return macros;
}

juce::var macrosToVar (const std::vector<MacroDefinition>& macros)
{
    juce::Array<juce::var> result;

    for (const auto& macro : macros)
    {
        juce::Array<juce::var> targets;

        for (const auto& target : macro.targets)
        {
            auto* object = new juce::DynamicObject();
            object->setProperty ("node", juce::String (target.nodeId));
            object->setProperty ("param", juce::String (target.paramId));

            if (target.hasRange())
            {
                object->setProperty ("min", target.min);
                object->setProperty ("max", target.max);
            }

            targets.add (juce::var (object));
        }

        auto* entry = new juce::DynamicObject();
        entry->setProperty ("name", juce::String (macro.name));
        entry->setProperty ("value", macro.value);
        entry->setProperty ("targets", targets);

        result.add (juce::var (entry));
    }

    return result;
}

juce::var withMacros (const juce::var& document, const std::vector<MacroDefinition>& macros)
{
    auto updated = document.clone();

    if (auto* root = updated.getDynamicObject())
        root->setProperty ("macros", macrosToVar (macros));

    return updated;
}

//==============================================================================
juce::var errorsToVar (const std::vector<GraphError>& errors)
{
    juce::Array<juce::var> result;

    for (const auto& e : errors)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("nodeId", juce::String (e.nodeId));
        object->setProperty ("message", juce::String (e.message));
        result.add (juce::var (object));
    }

    return result;
}

//==============================================================================
juce::var makeDefaultDocument()
{
    const auto makeNode = [] (const char* id, const char* type, int x, int y)
    {
        auto* position = new juce::DynamicObject();
        position->setProperty ("x", x);
        position->setProperty ("y", y);

        auto* node = new juce::DynamicObject();
        node->setProperty ("id", id);
        node->setProperty ("type", type);
        node->setProperty ("position", juce::var (position));
        node->setProperty ("params", juce::var (new juce::DynamicObject()));

        return juce::var (node);
    };

    juce::Array<juce::var> nodes;
    nodes.add (makeNode ("in", "midi.in", 80, 200));
    nodes.add (makeNode ("out", "midi.out", 620, 200));

    auto* connection = new juce::DynamicObject();
    connection->setProperty ("from", "in");
    connection->setProperty ("fromPort", 0);
    connection->setProperty ("to", "out");
    connection->setProperty ("toPort", 0);

    juce::Array<juce::var> connections;
    connections.add (juce::var (connection));

    auto* root = new juce::DynamicObject();
    root->setProperty ("version", 1);
    root->setProperty ("nodes", nodes);
    root->setProperty ("connections", connections);

    return juce::var (root);
}

} // namespace mops::graphjson
