#pragma once

#include "Node.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace mops
{

/** Everything the compiler needs to build one node instance. */
struct NodeConfig
{
    std::string id;
    std::map<std::string, double> params;
    std::map<std::string, std::string> textParams;

    double param (const std::string& key, double fallback = 0.0) const
    {
        const auto it = params.find (key);
        return it != params.end() ? it->second : fallback;
    }

    std::string text (const std::string& key, const std::string& fallback = {}) const
    {
        const auto it = textParams.find (key);
        return it != textParams.end() ? it->second : fallback;
    }
};

/**
    The self-description of a node type.

    This is the single source of truth: the engine builds nodes from it, and the web UI
    builds its palette and inspector from a JSON dump of it. Adding a node type means
    adding one descriptor -- no UI changes required.

    Almost every descriptor is built from a script rather than written out in C++: see
    ScriptRegistry, which turns each script in the library into one of these.
*/
struct NodeDescriptor
{
    std::string type;         ///< stable id, e.g. "transpose"
    std::string name;         ///< display name
    std::string category;     ///< groups the palette, e.g. "Pitch"
    std::string description;
    NodeRole role = NodeRole::normal;

    /** Which script location this type came from, empty when it is not a script's.
        `editable` says whether that location is the user's to change. */
    std::string scriptLocation;
    bool editable = false;

    std::vector<PortDescriptor> inputs;
    std::vector<PortDescriptor> outputs;

    /** The signal ports: what this node listens for, and what it announces. Separate
        from the MIDI ports above because they carry values rather than music, take
        their own cables, and have their own index space. */
    std::vector<PortDescriptor> inlets;
    std::vector<PortDescriptor> outlets;

    std::vector<ParamDescriptor> parameters;

    std::function<std::unique_ptr<Node> (const NodeConfig&)> factory;
};

} // namespace mops
