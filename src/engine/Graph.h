#pragma once

#include "NodeRegistry.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace mops
{

//==============================================================================
/** The declarative description of a pipeline, as it comes in from the UI. */
struct NodeSpec
{
    std::string id;
    std::string type;
    std::map<std::string, double> params;
    std::map<std::string, std::string> textParams;
};

/** Which of the two kinds of cable this is. MIDI unless the document says otherwise,
    so every patch written before signals existed reads as the patch it was. */
enum class ConnectionKind
{
    midi,
    signal
};

struct ConnectionSpec
{
    std::string fromNode;
    int fromPort = 0;
    std::string toNode;
    int toPort = 0;
    ConnectionKind kind = ConnectionKind::midi;
};

struct GraphSpec
{
    std::vector<NodeSpec> nodes;
    std::vector<ConnectionSpec> connections;
};

struct GraphError
{
    std::string nodeId;  ///< empty when the problem is with the graph as a whole
    std::string message;
};

//==============================================================================
/**
    A pipeline ready to run on the audio thread.

    Built on the message thread by compileGraph(), then handed over as a whole.
    Nodes run in topological order; every port owns a fixed buffer, and events a node
    schedules past the end of the block are parked and released in a later one.
*/
class CompiledGraph
{
public:
    CompiledGraph() = default;

    CompiledGraph (const CompiledGraph&) = delete;
    CompiledGraph& operator= (const CompiledGraph&) = delete;

    void prepare (const PrepareInfo& info);
    void reset();

    /** Audio thread. `input` is what the host gave us, `output` is what it gets back. */
    void process (const ProcessContext& ctx, const EventBuffer& input, EventBuffer& output);

    /** Message thread. Used to push single parameter changes without a rebuild. */
    Node* findNode (const std::string& nodeId);

    /** Message thread. Visits every node, e.g. to collect script diagnostics. */
    void visitNodes (const std::function<void (const std::string&, Node&)>& fn);

    /** True if any port buffer overflowed since the last call. Cheap to poll from the UI. */
    bool consumeOverflowFlag() noexcept;

    size_t getNumNodes() const noexcept { return nodes.size(); }

    /** How many cables the running graph actually has. Shown in the UI so it is always
        obvious whether the patch on screen is the patch being played. */
    size_t getNumConnections() const noexcept;

private:
    friend struct GraphCompiler;

    struct Incoming
    {
        size_t sourceNode = 0;
        size_t sourcePort = 0;
    };

    struct CompiledNode
    {
        std::string id;

        /** What this node is called and what its outlets are called: its own when its
            script gave it them, its type's otherwise. What a signal's `from` and `outlet`
            read as on the other end of a cable. */
        NodeInGraph naming;

        std::unique_ptr<Node> node;
        NodeRole role = NodeRole::normal;

        std::vector<EventBuffer> inputs;
        std::vector<EventBuffer> outputs;
        std::vector<EventBuffer> pending;  ///< one per output port, events for future blocks

        /** How many MIDI ports the node actually has, which is not how many buffers it
            got: the vectors above never go below one on either side, because `io.out(0)`
            has to land somewhere even on a node that declared no outputs -- nothing reads
            that buffer, which is the whole of what "no outputs" means. A cable is checked
            against these instead, or a node drawn with no handles would still take one. */
        size_t numInputs = 1;
        size_t numOutputs = 1;

        /** For each input port, the (node, port) pairs feeding it. Several sources on
            one port merge implicitly, which is what people expect when they drag a
            second cable onto an input. */
        std::vector<std::vector<Incoming>> incoming;

        /** The signal ports, in the same four shapes. Empty for most nodes, since a
            node only has these if its script declared them. */
        std::vector<SignalBuffer> inlets;
        std::vector<SignalBuffer> outlets;
        std::vector<SignalBuffer> outletPending;
        std::vector<std::vector<Incoming>> signalIncoming;
    };

    std::vector<CompiledNode> nodes;      ///< already in execution order
    std::map<std::string, size_t> nodeIndexById;
    std::vector<size_t> sourceNodes;
    std::vector<size_t> sinkNodes;
    bool overflowed = false;
};

//==============================================================================
struct CompileResult
{
    std::unique_ptr<CompiledGraph> graph;
    std::vector<GraphError> errors;

    bool ok() const noexcept { return graph != nullptr; }
};

/** Turns a spec into something runnable, or explains why it cannot. */
CompileResult compileGraph (const GraphSpec& spec, const NodeRegistry& registry);

} // namespace mops
