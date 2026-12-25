#pragma once

#include "Graph.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace mops
{

/** How many macros a mops instance has, for good.

    It is a constant rather than a setting because the host caches the parameter list
    when it instantiates the plugin: a bank that grew with the patch would mean adding
    host parameters at runtime, which is the thing macros exist to avoid. */
inline constexpr size_t numMacros = 16;

/** One node parameter a macro drives, and how much of it.

    `min` and `max` are in the target parameter's own units -- semitones, note numbers,
    the index into a choice -- rather than normalised, so the numbers in a saved patch
    mean something when you read them. `min` greater than `max` inverts; there is no
    separate flag, because a range written 12 … -12 already says so. */
struct MacroTarget
{
    std::string nodeId;
    std::string paramId;

    /** Both NaN until they are resolved, at which point an unset bound becomes the
        target parameter's own. A fresh mapping therefore sweeps the whole control. */
    double min = std::numeric_limits<double>::quiet_NaN();
    double max = std::numeric_limits<double>::quiet_NaN();

    bool hasRange() const noexcept { return ! std::isnan (min) && ! std::isnan (max); }
};

struct MacroDefinition
{
    std::string name;   ///< empty means the editor and the host both say "Macro n"
    double value = 0.0; ///< 0…1; the fallback for when no automation is driving it
    std::vector<MacroTarget> targets;
};

/**
    The macro mappings resolved against one compiled graph.

    Rebuilt whenever a graph is installed or the mappings change, and swapped under the
    same lock as the graph: it holds pointers into the nodes of that graph and means
    nothing once the graph is gone.
*/
class MacroRouting
{
public:
    /**
        Message thread. Points every mapping at the parameter it drives, and hands back
        the definitions with the dead ones removed -- that pruned copy is what the caller
        writes to the document, so a mapping whose target has gone is gone from the saved
        patch too.

        What is decided here is what a *node* can testify to: a target is dropped when its
        node has no parameter by that id -- a script that renamed one -- or when it names a
        parameter that was never automatable. Two cases look like that and are not, and in
        both the mapping stands:

        - a script that does not currently compile publishes the parameters of its *type*
          rather than its own, so it cannot say that anything was renamed. This is what
          stops a half-typed rename from quietly throwing away the automation around it;
        - a node that is not in this graph at all. The graph is what is *playing*, and it
          lags the patch by a rebuild -- during the editor's debounce, and for as long as a
          patch does not compile. Whether a node still exists is a question about the
          patch, and `pruneMacrosToNodes` is where it is answered.
    */
    std::vector<MacroDefinition> resolve (const std::vector<MacroDefinition>& definitions,
                                          CompiledGraph& graph);

    /** Audio thread. Writes each macro's value into every parameter it drives.
        `macroValues` is `numMacros` values in 0…1. No allocation, no locks. */
    void apply (const double* macroValues) const noexcept;

    void clear() noexcept { routes.clear(); }

    /** How many parameters are actually being driven. */
    size_t size() const noexcept { return routes.size(); }

private:
    struct Route
    {
        size_t macro = 0;
        ParameterSet* parameters = nullptr;
        size_t index = 0;

        double min = 0.0, max = 1.0;   ///< the mapped range, in the target's units
        double step = 0.0;             ///< the grid it snaps to; zero means continuous
        double lowest = 0.0, highest = 1.0;   ///< what the parameter itself permits
    };

    std::vector<Route> routes;
};

/** Message thread. Drops every target whose node is not among `nodeIds`.

    A mapping dies when its target leaves the *patch*, which is not the same moment as
    leaving the running graph: the graph is only ever the last patch that compiled. Call
    this with the nodes of the patch being installed, and nowhere else -- calling it with
    a stale list would delete mappings onto nodes the user has just drawn. */
std::vector<MacroDefinition> pruneMacrosToNodes (const std::vector<MacroDefinition>& definitions,
                                                 const std::vector<std::string>& nodeIds);

/** The value a target lands on for a macro at `normalised`. Shared with the editor and
    with the host's value readout, so the number in the automation lane and the number
    the node sees are worked out in one place. */
double macroTargetValue (const ParamDescriptor& parameter, const MacroTarget& target,
                         double normalised) noexcept;

/** The grid a parameter snaps to, zero meaning continuous. The integral types carry a
    step of their own only when a script said so, and a macro sweeping a Choice has to
    land on the options either way. */
double parameterStep (const ParamDescriptor& parameter) noexcept;

} // namespace mops
