#pragma once

#include "NodeRegistry.h"

#include <memory>
#include <string>
#include <vector>

namespace mops
{

/**
    What a script node can tell the UI about itself.

    The processor reaches nodes through the graph and asks for this interface, so the
    editor can show compile errors, runtime errors and console output without knowing
    anything about Lua.
*/
class ScriptDiagnostics
{
public:
    virtual ~ScriptDiagnostics() = default;

    /** Empty while the script is healthy. */
    virtual std::string getErrorMessage() const = 0;

    /** Drains whatever the script logged since the last call. */
    virtual std::vector<std::string> takeLogMessages() = 0;
};

/**
    What a script says it is.

    A script in the library is a node type, so a registry can ask it for the same
    things a C++ node type declares: its name, where it belongs in the palette, its
    ports, and the controls the inspector draws. Everything but `parameters` comes
    from the script's `node` table; the parameters come from its `params`.
*/
struct ScriptInterface
{
    std::string name;
    std::string category;
    std::string description;
    NodeRole role = NodeRole::normal;

    std::vector<PortDescriptor> inputs;
    std::vector<PortDescriptor> outputs;
    std::vector<PortDescriptor> inlets;
    std::vector<PortDescriptor> outlets;
    std::vector<ParamDescriptor> parameters;

    std::string error;   ///< empty when the script compiled

    bool ok() const noexcept { return error.empty(); }
};

/** Parses a script without running it. Empty when it parses; otherwise the message Lua
    gives, "script:12: ..." like every other one, so the editor can point at the line
    while the script is being typed rather than only once it is applied.

    Narrower than inspectScript on purpose: nothing the script's top level would declare
    is known here, because nothing of it runs. */
std::string checkScriptSyntax (const std::string& source);

/** Compiles a script far enough to learn what node type it describes, and throws the
    runtime away again. Message thread: it builds a whole Lua state to ask. */
ScriptInterface inspectScript (const std::string& source);

/** A node running a script the library owns rather than one the patch carries. The
    code is not a parameter of the node, so nothing in the patch can change it. */
std::unique_ptr<Node> makeScriptNode (const NodeConfig& config, const std::string& source);

/** Registers the one node type whose script lives in the patch itself. */
void registerScriptNode (NodeRegistry& registry);

/** The script a new script node starts out with. */
extern const char* const defaultScriptSource;

} // namespace mops
