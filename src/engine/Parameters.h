#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace mops
{

/** How the UI should present a parameter, and how the engine interprets it. */
enum class ParamType
{
    number,   ///< continuous slider
    integer,  ///< stepped slider
    toggle,   ///< checkbox
    choice,   ///< dropdown, value is the index into `choices`
    note,     ///< 0..127, displayed as C-2..G8
    channel,  ///< 1..16, 0 meaning "all"
    cc,       ///< 0..127, displayed by controller name
    text,     ///< single-line string, not automatable
    textarea, ///< multi-line string, not automatable
    code      ///< multi-line source, not automatable
};

struct ParamDescriptor
{
    std::string id;
    std::string name;
    ParamType type = ParamType::number;
    double minValue = 0.0;
    double maxValue = 1.0;
    double step = 0.0;
    double defaultValue = 0.0;
    std::vector<std::string> choices;
    std::string defaultText;
    std::string unit;
    std::string description;

    bool isTextual() const noexcept
    {
        return type == ParamType::text || type == ParamType::textarea || type == ParamType::code;
    }
};

/**
    The live, numeric parameters of a node.

    Values are plain atomics: the UI thread writes them while the audio thread reads
    them, so turning a knob never rebuilds the graph and never blocks the audio
    thread. Text parameters (a script body, for example) are not in here -- changing
    those recompiles the node.

    Nodes address their parameters by index. The index is the position in the node's
    descriptor, which is declared right next to the node's parameter enum so the two
    stay in sync.
*/
class ParameterSet
{
public:
    ParameterSet() = default;

    ParameterSet (const ParameterSet&) = delete;
    ParameterSet& operator= (const ParameterSet&) = delete;

    /** Called once when the node is built, before it can be reached by the audio thread.

        The descriptors come from the node itself when it declares its own -- a script --
        and from its type otherwise. Either way the node ends up knowing what its
        parameters *are* rather than only what they are called, which is what lets a macro
        mapping be resolved against it without going back to the registry. */
    void initialise (std::vector<ParamDescriptor> parameterDescriptors)
    {
        descriptors = std::move (parameterDescriptors);
        values = std::vector<std::atomic<double>> (descriptors.size());

        for (size_t i = 0; i < descriptors.size(); ++i)
            values[i].store (descriptors[i].defaultValue, std::memory_order_relaxed);
    }

    /** Audio thread. */
    double get (size_t index) const noexcept
    {
        return index < values.size() ? values[index].load (std::memory_order_relaxed) : 0.0;
    }

    int getInt (size_t index) const noexcept { return static_cast<int> (get (index)); }
    bool getBool (size_t index) const noexcept { return get (index) >= 0.5; }

    /** Message thread. */
    void set (size_t index, double value) noexcept
    {
        if (index < values.size())
            values[index].store (value, std::memory_order_relaxed);
    }

    /** Message thread. -1 when this node has no parameter by that id. */
    int indexOf (const std::string& id) const noexcept
    {
        for (size_t i = 0; i < descriptors.size(); ++i)
            if (descriptors[i].id == id)
                return static_cast<int> (i);

        return -1;
    }

    /** Message thread. Returns false if the id is unknown, textual, or non-finite.
        When `stored` is non-null, writes back the clamped value actually applied. */
    bool setById (const std::string& id, double value, double* stored = nullptr) noexcept
    {
        if (! std::isfinite (value))
            return false;

        const auto index = indexOf (id);

        if (index < 0)
            return false;

        const auto& d = descriptors[static_cast<size_t> (index)];

        if (d.isTextual())
            return false;

        const auto lo = std::min (d.minValue, d.maxValue);
        const auto hi = std::max (d.minValue, d.maxValue);
        const auto clamped = std::clamp (value, lo, hi);

        values[static_cast<size_t> (index)].store (clamped, std::memory_order_relaxed);

        if (stored != nullptr)
            *stored = clamped;

        return true;
    }

    size_t size() const noexcept { return values.size(); }

    /** What this node's parameters are, in the order the inspector shows them. */
    const std::vector<ParamDescriptor>& getDescriptors() const noexcept { return descriptors; }

private:
    std::vector<ParamDescriptor> descriptors;
    std::vector<std::atomic<double>> values;
};

} // namespace mops
