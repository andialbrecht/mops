#include "Graph.h"
#include "ScriptNode.h"

#include <algorithm>
#include <limits>
#include <queue>
#include <set>

namespace mops
{

//==============================================================================
void CompiledGraph::prepare (const PrepareInfo& info)
{
    for (auto& n : nodes)
        n.node->prepare (info);
}

void CompiledGraph::reset()
{
    for (auto& n : nodes)
    {
        n.node->reset();

        for (auto& p : n.pending)
            p.clear();

        for (auto& p : n.outletPending)
            p.clear();
    }
}

Node* CompiledGraph::findNode (const std::string& nodeId)
{
    const auto it = nodeIndexById.find (nodeId);
    return it != nodeIndexById.end() ? nodes[it->second].node.get() : nullptr;
}

size_t CompiledGraph::getNumConnections() const noexcept
{
    size_t total = 0;

    for (const auto& n : nodes)
    {
        for (const auto& port : n.incoming)
            total += port.size();

        // Signal cables are cables: the badge that says whether the patch on screen is
        // the patch being played has to count them, or drawing one makes it disagree.
        for (const auto& port : n.signalIncoming)
            total += port.size();
    }

    return total;
}

void CompiledGraph::visitNodes (const std::function<void (const std::string&, Node&)>& fn)
{
    for (auto& n : nodes)
        fn (n.id, *n.node);
}

bool CompiledGraph::consumeOverflowFlag() noexcept
{
    const auto result = overflowed;
    overflowed = false;
    return result;
}

void CompiledGraph::process (const ProcessContext& ctx, const EventBuffer& input, EventBuffer& output)
{
    const auto numSamples = ctx.numSamples;

    // A host may call a MIDI effect with an empty audio buffer. Nothing can be scheduled
    // into a zero-length window, so in that case everything leaves now instead of being
    // deferred to a block that would defer it again, forever.
    const auto deferPast = numSamples > 0 ? numSamples : std::numeric_limits<int>::max();

    for (auto& n : nodes)
    {
        // Gather this node's inputs from whatever feeds them.
        for (size_t port = 0; port < n.inputs.size(); ++port)
        {
            auto& buffer = n.inputs[port];
            buffer.clear();

            for (const auto& incoming : n.incoming[port])
                buffer.append (nodes[incoming.sourceNode].outputs[incoming.sourcePort]);
        }

        // Entry points receive what the host sent us. The hidden input port is the last one.
        if (n.role == NodeRole::source && ! n.inputs.empty())
            n.inputs.back().append (input);

        // The signal ports are gathered the same way, and separately: a decision and the
        // music it is about travel on their own cables.
        for (size_t port = 0; port < n.inlets.size(); ++port)
        {
            auto& buffer = n.inlets[port];
            buffer.clear();

            for (const auto& incoming : n.signalIncoming[port])
                buffer.append (nodes[incoming.sourceNode].outlets[incoming.sourcePort],
                               port, incoming.sourceNode);
        }

        for (size_t port = 0; port < n.outlets.size(); ++port)
        {
            auto& out = n.outlets[port];
            auto& pending = n.outletPending[port];
            out.clear();

            if (! pending.isEmpty())
            {
                for (const auto& s : pending)
                    if (s.sampleOffset < deferPast)
                        out.add (s);

                pending.removeIf ([deferPast] (const SignalEvent& s) { return s.sampleOffset < deferPast; });

                for (auto& s : pending)
                    s.sampleOffset -= numSamples;
            }
        }

        // Clear outputs and release anything that was parked for this block.
        for (size_t port = 0; port < n.outputs.size(); ++port)
        {
            auto& out = n.outputs[port];
            auto& pending = n.pending[port];
            out.clear();

            if (! pending.isEmpty())
            {
                for (const auto& e : pending)
                    if (e.sampleOffset < deferPast)
                        out.add (e);

                // Released and shifted have to happen in that order. Doing both in one
                // pass loses any event that the shift moves below the threshold: it is
                // not due yet when it is tested, and looks released when it is dropped.
                pending.removeIf ([deferPast] (const MidiEvent& e) { return e.sampleOffset < deferPast; });

                for (auto& e : pending)
                    e.sampleOffset -= numSamples;
            }
        }

        NodeIO io { n.inputs.data(), n.inputs.size(), n.outputs.data(), n.outputs.size() };
        io.setSignalPorts (n.inlets.data(), n.inlets.size(), n.outlets.data(), n.outlets.size());
        n.node->process (ctx, io);

        // Park signals scheduled beyond this block, exactly as events are parked below:
        // a signal emitted from inside a line, after a rest, is due when the line is.
        for (size_t port = 0; port < n.outlets.size(); ++port)
        {
            auto& out = n.outlets[port];
            auto& pending = n.outletPending[port];

            for (const auto& s : out)
            {
                if (s.sampleOffset >= deferPast)
                {
                    auto deferred = s;
                    deferred.sampleOffset -= numSamples;
                    pending.add (deferred);
                }
            }

            out.removeIf ([deferPast] (const SignalEvent& s) { return s.sampleOffset >= deferPast; });

            if (out.didOverflow() || pending.didOverflow())
                overflowed = true;
        }

        for (const auto& buffer : n.inlets)
            if (buffer.didOverflow())
                overflowed = true;

        // Park events scheduled beyond this block; their offsets become relative to the next one.
        for (size_t port = 0; port < n.outputs.size(); ++port)
        {
            auto& out = n.outputs[port];
            auto& pending = n.pending[port];

            for (const auto& e : out)
            {
                if (e.sampleOffset >= deferPast)
                {
                    auto deferred = e;
                    deferred.sampleOffset -= numSamples;
                    pending.add (deferred);
                }
            }

            out.removeIf ([deferPast] (const MidiEvent& e) { return e.sampleOffset >= deferPast; });

            if (out.didOverflow() || pending.didOverflow())
                overflowed = true;
        }

        for (const auto& buffer : n.inputs)
            if (buffer.didOverflow())
                overflowed = true;
    }

    // Collect the exit points.
    output.clear();

    for (const auto sinkIndex : sinkNodes)
    {
        auto& sink = nodes[sinkIndex];

        if (! sink.outputs.empty())
            output.append (sink.outputs.back());
    }

    for (auto& e : output)
        e.sampleOffset = std::clamp (e.sampleOffset, 0, numSamples > 0 ? numSamples - 1 : 0);

    output.sortByTime();

    if (output.didOverflow())
        overflowed = true;
}

//==============================================================================
struct GraphCompiler
{
    const GraphSpec& spec;
    const NodeRegistry& registry;
    std::vector<GraphError> errors;

    void error (std::string nodeId, std::string message)
    {
        errors.push_back ({ std::move (nodeId), std::move (message) });
    }

    /** A cable to a port that is not there.

        On a node whose script did not compile that is the symptom rather than the fault:
        the ports the cable was drawn against are the ones the script would have declared,
        and it never got that far. Report what actually went wrong, or the first thing you
        hear about a typo is a complaint about a cable you did not touch. */
    void portError (CompiledGraph& graph, size_t nodeIndex, const std::string& nodeId,
                    const char* what, size_t port, size_t count)
    {
        if (auto* diagnostics = dynamic_cast<ScriptDiagnostics*> (graph.nodes[nodeIndex].node.get()))
        {
            const auto message = diagnostics->getErrorMessage();

            if (! message.empty())
            {
                error (nodeId, message);
                return;
            }
        }

        error (nodeId, "there is no " + std::string (what) + " " + std::to_string (port)
                       + " on this node; it has " + std::to_string (count));
    }

    std::unique_ptr<CompiledGraph> run()
    {
        auto graph = std::make_unique<CompiledGraph>();

        // ---- build the nodes -------------------------------------------------
        std::vector<const NodeDescriptor*> descriptors;

        for (const auto& nodeSpec : spec.nodes)
        {
            if (graph->nodeIndexById.count (nodeSpec.id) > 0)
            {
                error (nodeSpec.id, "duplicate node id");
                return nullptr;
            }

            const auto* descriptor = registry.find (nodeSpec.type);

            if (descriptor == nullptr)
            {
                error (nodeSpec.id, "unknown node type '" + nodeSpec.type + "'");
                return nullptr;
            }

            NodeConfig config;
            config.id = nodeSpec.id;
            config.params = nodeSpec.params;
            config.textParams = nodeSpec.textParams;

            auto node = descriptor->factory (config);

            if (node == nullptr)
            {
                error (nodeSpec.id, "node '" + nodeSpec.type + "' failed to build");
                return nullptr;
            }

            // A script node's parameters come from the script it was handed, so ask the
            // instance first and fall back to what the node type declares.
            const auto* declared = node->declaredParameters();
            node->parameters.initialise (declared != nullptr ? *declared : descriptor->parameters);

            // Its ports are the same question about the rest of the node.
            const auto* ports = node->declaredNode();
            const auto& inputs  = ports != nullptr ? ports->inputs  : descriptor->inputs;
            const auto& outputs = ports != nullptr ? ports->outputs : descriptor->outputs;
            const auto& inlets  = ports != nullptr ? ports->inlets  : descriptor->inlets;
            const auto& outlets = ports != nullptr ? ports->outlets : descriptor->outlets;

            for (const auto& [key, value] : nodeSpec.params)
                node->parameters.setById (key, value);

            CompiledGraph::CompiledNode compiled;
            compiled.id = nodeSpec.id;
            compiled.naming.name = ports != nullptr && ! ports->name.empty() ? ports->name
                                                                              : descriptor->name;

            for (const auto& outlet : outlets)
                compiled.naming.outlets.push_back (outlet.name);

            compiled.node = std::move (node);
            compiled.role = descriptor->role;

            // Visible ports are what cables may attach to; entry/exit points also get
            // one hidden buffer on the host's side, always last.
            const auto numInputBuffers  = inputs.size()  + (descriptor->role == NodeRole::source ? 1u : 0u);
            const auto numOutputBuffers = outputs.size() + (descriptor->role == NodeRole::sink   ? 1u : 0u);

            compiled.numInputs = inputs.size();
            compiled.numOutputs = outputs.size();

            compiled.inputs.resize (std::max<size_t> (numInputBuffers, 1));
            compiled.outputs.resize (std::max<size_t> (numOutputBuffers, 1));
            compiled.pending.resize (compiled.outputs.size());
            compiled.incoming.resize (compiled.inputs.size());

            // No minimum of one here, unlike the MIDI ports above: a node has signal
            // ports only if it said so, and most nodes say nothing.
            compiled.inlets.resize (inlets.size());
            compiled.outlets.resize (outlets.size());
            compiled.outletPending.resize (compiled.outlets.size());
            compiled.signalIncoming.resize (compiled.inlets.size());

            graph->nodeIndexById[nodeSpec.id] = graph->nodes.size();
            graph->nodes.push_back (std::move (compiled));
            descriptors.push_back (descriptor);

            if (descriptor->role == NodeRole::source)
                graph->sourceNodes.push_back (graph->nodes.size() - 1);
            else if (descriptor->role == NodeRole::sink)
                graph->sinkNodes.push_back (graph->nodes.size() - 1);
        }

        // ---- wire them up ----------------------------------------------------
        std::vector<std::vector<size_t>> successors (graph->nodes.size());
        std::vector<int> inDegree (graph->nodes.size(), 0);

        for (const auto& connection : spec.connections)
        {
            const auto fromIt = graph->nodeIndexById.find (connection.fromNode);
            const auto toIt   = graph->nodeIndexById.find (connection.toNode);

            if (fromIt == graph->nodeIndexById.end() || toIt == graph->nodeIndexById.end())
            {
                error ({}, "connection references a node that does not exist");
                return nullptr;
            }

            const auto from = fromIt->second;
            const auto to   = toIt->second;

            if (connection.fromPort < 0)
            {
                error (connection.fromNode, "connection has a negative source port");
                return nullptr;
            }

            if (connection.toPort < 0)
            {
                error (connection.toNode, "connection has a negative destination port");
                return nullptr;
            }

            const auto fromPort = static_cast<size_t> (connection.fromPort);
            const auto toPort   = static_cast<size_t> (connection.toPort);

            // A signal cable is an ordinary edge -- it orders the two nodes and is
            // refused when it closes a loop -- and it lands in the other set of buffers.
            if (connection.kind == ConnectionKind::signal)
            {
                if (fromPort >= graph->nodes[from].outlets.size())
                {
                    portError (*graph, from, connection.fromNode, "outlet", fromPort,
                               graph->nodes[from].outlets.size());
                    return nullptr;
                }

                if (toPort >= graph->nodes[to].inlets.size())
                {
                    portError (*graph, to, connection.toNode, "inlet", toPort,
                               graph->nodes[to].inlets.size());
                    return nullptr;
                }

                graph->nodes[to].signalIncoming[toPort].push_back ({ from, fromPort });
                successors[from].push_back (to);
                ++inDegree[to];
                continue;
            }

            if (fromPort >= graph->nodes[from].numOutputs)
            {
                portError (*graph, from, connection.fromNode, "output", fromPort,
                           graph->nodes[from].numOutputs);
                return nullptr;
            }

            if (toPort >= graph->nodes[to].numInputs)
            {
                portError (*graph, to, connection.toNode, "input", toPort,
                           graph->nodes[to].numInputs);
                return nullptr;
            }

            graph->nodes[to].incoming[toPort].push_back ({ from, fromPort });
            successors[from].push_back (to);
            ++inDegree[to];
        }

        // ---- topological order ------------------------------------------------
        std::vector<size_t> order;
        order.reserve (graph->nodes.size());

        std::queue<size_t> ready;

        for (size_t i = 0; i < graph->nodes.size(); ++i)
            if (inDegree[i] == 0)
                ready.push (i);

        while (! ready.empty())
        {
            const auto index = ready.front();
            ready.pop();
            order.push_back (index);

            for (const auto next : successors[index])
                if (--inDegree[next] == 0)
                    ready.push (next);
        }

        if (order.size() != graph->nodes.size())
        {
            error ({}, "the pipeline contains a feedback loop, which is not supported yet");
            return nullptr;
        }

        // Reorder into execution order, fixing up the indices we stored while wiring.
        std::vector<size_t> newIndexOf (graph->nodes.size());

        for (size_t position = 0; position < order.size(); ++position)
            newIndexOf[order[position]] = position;

        std::vector<CompiledGraph::CompiledNode> reordered;
        reordered.reserve (graph->nodes.size());

        for (const auto oldIndex : order)
            reordered.push_back (std::move (graph->nodes[oldIndex]));

        for (auto& n : reordered)
            for (auto* wiring : { &n.incoming, &n.signalIncoming })
                for (auto& port : *wiring)
                    for (auto& incoming : port)
                        incoming.sourceNode = newIndexOf[incoming.sourceNode];

        graph->nodes = std::move (reordered);

        graph->nodeIndexById.clear();

        for (size_t i = 0; i < graph->nodes.size(); ++i)
            graph->nodeIndexById[graph->nodes[i].id] = i;

        for (auto& list : { std::ref (graph->sourceNodes), std::ref (graph->sinkNodes) })
            for (auto& index : list.get())
                index = newIndexOf[index];

        // Last, because it is the only thing here that needs the final order: a signal
        // carries the index of the node that sent it, and a node that receives one turns
        // that into a name with this.
        std::vector<NodeInGraph> naming;
        naming.reserve (graph->nodes.size());

        for (const auto& n : graph->nodes)
            naming.push_back (n.naming);

        for (auto& n : graph->nodes)
            n.node->graphWired (naming);

        return graph;
    }
};

CompileResult compileGraph (const GraphSpec& spec, const NodeRegistry& registry)
{
    GraphCompiler compiler { spec, registry, {} };

    CompileResult result;
    result.graph = compiler.run();
    result.errors = std::move (compiler.errors);
    return result;
}

} // namespace mops
