#include "PatchDiff.h"

#include <map>

namespace mops::ai
{

namespace
{

struct NodeSummary
{
    juce::String type;
    juce::var params;
    juce::var position;
};

std::map<juce::String, NodeSummary> nodesOf (const juce::var& document)
{
    std::map<juce::String, NodeSummary> result;

    if (auto* nodes = document.getProperty ("nodes", {}).getArray())
    {
        for (const auto& node : *nodes)
        {
            const auto id = node.getProperty ("id", "").toString();

            if (id.isNotEmpty())
                result[id] = { node.getProperty ("type", "").toString(),
                               node.getProperty ("params", {}),
                               node.getProperty ("position", {}) };
        }
    }

    return result;
}

juce::String cableName (const juce::var& connection)
{
    const auto kind = connection.getProperty ("kind", "").toString();
    const auto fromPort = static_cast<int> (connection.getProperty ("fromPort", 0));
    const auto toPort = static_cast<int> (connection.getProperty ("toPort", 0));

    auto from = connection.getProperty ("from", "").toString();
    auto to = connection.getProperty ("to", "").toString();

    if (fromPort != 0)
        from << ":" << fromPort;

    if (toPort != 0)
        to << ":" << toPort;

    return from + (kind == "signal" ? " ⇢ " : " → ") + to;
}

juce::StringArray cablesOf (const juce::var& document)
{
    juce::StringArray result;

    if (auto* connections = document.getProperty ("connections", {}).getArray())
        for (const auto& connection : *connections)
            result.add (cableName (connection));

    return result;
}

/** Values as a person reads them. A script body is the one parameter whose value is not
    worth printing -- it is the whole point of a different card. */
juce::String valueText (const juce::var& value)
{
    if (value.isString())
    {
        const auto text = value.toString();
        return text.length() > 40 ? "a new text" : "\"" + text + "\"";
    }

    if (value.isBool())
        return static_cast<bool> (value) ? "on" : "off";

    if (value.isDouble())
    {
        const auto number = static_cast<double> (value);
        return juce::String (number, juce::exactlyEqual (number, std::floor (number)) ? 0 : 3);
    }

    return value.toString();
}

void describeParameters (const juce::String& id, const NodeSummary& before, const NodeSummary& after,
                         juce::StringArray& lines)
{
    auto* beforeParams = before.params.getDynamicObject();
    auto* afterParams = after.params.getDynamicObject();

    if (afterParams != nullptr)
    {
        for (const auto& property : afterParams->getProperties())
        {
            const auto was = before.params.getProperty (property.name, {});

            if (was.equals (property.value))
                continue;

            // A script body changing is the interesting case and the one a value cannot
            // describe, so it is said as itself.
            if (property.value.isString() && property.value.toString().length() > 40)
            {
                lines.add ("rewrites " + id + "'s " + property.name.toString());
                continue;
            }

            lines.add ("sets " + id + "'s " + property.name.toString() + " to " + valueText (property.value));
        }
    }

    if (beforeParams != nullptr)
    {
        for (const auto& property : beforeParams->getProperties())
        {
            if (afterParams != nullptr && afterParams->hasProperty (property.name))
                continue;

            lines.add ("resets " + id + "'s " + property.name.toString());
        }
    }
}

} // anonymous namespace

//==============================================================================
juce::String describePatchChange (const juce::var& before, const juce::var& after)
{
    juce::StringArray lines;

    const auto oldNodes = nodesOf (before);
    const auto newNodes = nodesOf (after);

    for (const auto& [id, node] : newNodes)
    {
        const auto existing = oldNodes.find (id);

        if (existing == oldNodes.end())
        {
            lines.add ("adds a " + node.type + " node (" + id + ")");
            continue;
        }

        if (existing->second.type != node.type)
            lines.add ("changes " + id + " from " + existing->second.type + " to " + node.type);

        describeParameters (id, existing->second, node, lines);
    }

    for (const auto& [id, node] : oldNodes)
        if (newNodes.find (id) == newNodes.end())
            lines.add ("removes the " + node.type + " node (" + id + ")");

    const auto oldCables = cablesOf (before);
    const auto newCables = cablesOf (after);

    for (const auto& cable : newCables)
        if (! oldCables.contains (cable))
            lines.add ("connects " + cable);

    for (const auto& cable : oldCables)
        if (! newCables.contains (cable))
            lines.add ("disconnects " + cable);

    // Positions move on their own every time a node is dragged, so they are never worth
    // a sentence -- but a patch where *only* positions changed should not read as no
    // change at all, or an accepted proposal would look like it did nothing.
    if (lines.isEmpty() && juce::JSON::toString (before, true) != juce::JSON::toString (after, true))
        lines.add ("moves nodes around without changing what the patch does");

    return lines.joinIntoString ("\n");
}

juce::String describeScriptChange (const juce::String& before, const juce::String& after)
{
    if (before == after)
        return {};

    const auto oldLines = juce::StringArray::fromLines (before);
    const auto newLines = juce::StringArray::fromLines (after);

    if (before.trim().isEmpty())
        return "writes " + juce::String (newLines.size()) + " lines";

    auto firstDifference = 0;

    while (firstDifference < oldLines.size() && firstDifference < newLines.size()
           && oldLines[firstDifference] == newLines[firstDifference])
        ++firstDifference;

    const auto change = newLines.size() - oldLines.size();

    juce::String result;
    result << "changes the script from " << oldLines.size() << " lines to " << newLines.size();

    if (change != 0)
        result << " (" << (change > 0 ? "+" : "") << change << ")";

    result << ", first difference at line " << (firstDifference + 1);

    return result;
}

} // namespace mops::ai
