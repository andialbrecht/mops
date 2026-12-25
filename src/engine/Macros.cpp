#include "Macros.h"
#include "ScriptNode.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace mops
{

namespace
{

double clampTo (double value, double lowest, double highest) noexcept
{
    return std::min (std::max (value, lowest), highest);
}

/** The one piece of arithmetic in this file, so that what the automation lane reads and
    what the node is given cannot drift apart: they are the same sum, reached either from
    a descriptor (the editor and the host's readout) or from a resolved route (the audio
    thread, which must not look a descriptor up). */
double mapped (double normalised, double low, double high, double step,
               double lowest, double highest) noexcept
{
    auto value = low + clampTo (normalised, 0.0, 1.0) * (high - low);

    // Snapped from the low end of the mapping so that a Choice mapped across its whole
    // range lands on option 0 at the bottom of the macro's travel and on the last one at
    // the top, rather than spending half its travel between two options.
    if (step > 0.0)
        value = low + std::round ((value - low) / step) * step;

    return clampTo (value, lowest, highest);
}

/** Whether this node can currently say what its parameters are.

    A script that failed to compile never ran the lines that declare its controls, so
    it falls back to the parameters of its node type. Reading that as "the parameter
    you mapped is gone" would delete a mapping every time somebody mistypes a line, so
    a node in that state is asked nothing and its mappings are left alone. */
bool canSpeakForItsParameters (Node& node)
{
    if (auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (&node))
        return diagnostics->getErrorMessage().empty();

    return true;
}

} // anonymous namespace

//==============================================================================
double parameterStep (const ParamDescriptor& parameter) noexcept
{
    if (parameter.step > 0.0)
        return parameter.step;

    switch (parameter.type)
    {
        case ParamType::number:
        case ParamType::text:
        case ParamType::textarea:
        case ParamType::code:
            return 0.0;

        case ParamType::integer:
        case ParamType::toggle:
        case ParamType::choice:
        case ParamType::note:
        case ParamType::channel:
        case ParamType::cc:
            break;
    }

    return 1.0;
}

double macroTargetValue (const ParamDescriptor& parameter, const MacroTarget& target,
                         double normalised) noexcept
{
    return mapped (normalised,
                   target.hasRange() ? target.min : parameter.minValue,
                   target.hasRange() ? target.max : parameter.maxValue,
                   parameterStep (parameter),
                   std::min (parameter.minValue, parameter.maxValue),
                   std::max (parameter.minValue, parameter.maxValue));
}

//==============================================================================
std::vector<MacroDefinition> MacroRouting::resolve (const std::vector<MacroDefinition>& definitions,
                                                    CompiledGraph& graph)
{
    routes.clear();

    auto kept = definitions;

    // One parameter is driven by one macro. The first claim wins, so a document that
    // arrived from a file with two macros on one parameter behaves the same way twice.
    std::set<std::pair<std::string, std::string>> claimed;

    for (size_t macro = 0; macro < kept.size(); ++macro)
    {
        std::vector<MacroTarget> survivors;

        for (auto target : kept[macro].targets)
        {
            auto* node = graph.findNode (target.nodeId);

            // Absent from the graph is not absent from the patch: the graph lags an edit
            // by a rebuild, and lags a patch that does not compile indefinitely. Whether
            // the node still exists is pruneMacrosToNodes' question, not this one.
            if (node == nullptr || ! canSpeakForItsParameters (*node))
            {
                survivors.push_back (std::move (target));
                continue;
            }

            const auto index = node->parameters.indexOf (target.paramId);

            if (index < 0)
                continue;

            const auto& parameter = node->parameters.getDescriptors()[static_cast<size_t> (index)];

            if (parameter.isTextual())
                continue;

            if (! claimed.insert ({ target.nodeId, target.paramId }).second)
                continue;

            const auto lowest = std::min (parameter.minValue, parameter.maxValue);
            const auto highest = std::max (parameter.minValue, parameter.maxValue);

            // An unset bound becomes the parameter's own, and a bound from a hand-edited
            // patch is held to what the parameter permits.
            if (! target.hasRange())
            {
                target.min = parameter.minValue;
                target.max = parameter.maxValue;
            }
            else
            {
                target.min = clampTo (target.min, lowest, highest);
                target.max = clampTo (target.max, lowest, highest);
            }

            routes.push_back ({ macro,
                                &node->parameters,
                                static_cast<size_t> (index),
                                target.min,
                                target.max,
                                parameterStep (parameter),
                                lowest,
                                highest });

            survivors.push_back (std::move (target));
        }

        kept[macro].targets = std::move (survivors);
    }

    return kept;
}

std::vector<MacroDefinition> pruneMacrosToNodes (const std::vector<MacroDefinition>& definitions,
                                                 const std::vector<std::string>& nodeIds)
{
    const std::set<std::string> present (nodeIds.begin(), nodeIds.end());

    auto kept = definitions;

    for (auto& macro : kept)
    {
        std::vector<MacroTarget> survivors;

        for (auto& target : macro.targets)
            if (present.count (target.nodeId) != 0)
                survivors.push_back (std::move (target));

        macro.targets = std::move (survivors);
    }

    return kept;
}

void MacroRouting::apply (const double* macroValues) const noexcept
{
    for (const auto& route : routes)
        route.parameters->set (route.index, mapped (macroValues[route.macro],
                                                    route.min, route.max, route.step,
                                                    route.lowest, route.highest));
}

} // namespace mops
