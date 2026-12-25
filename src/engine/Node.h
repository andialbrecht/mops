#pragma once

#include "EventBuffer.h"
#include "Parameters.h"
#include "SignalBuffer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mops
{

/** What the host tells us about the timeline. Nodes that need musical time
    (arpeggiators, quantisers, LFOs) read this instead of guessing. */
struct TransportInfo
{
    bool isPlaying = false;
    double bpm = 120.0;
    double ppqPosition = 0.0;
    int timeSigNumerator = 4;
    int timeSigDenominator = 4;
};

struct PrepareInfo
{
    double sampleRate = 44100.0;
    int maxBlockSize = 512;
};

struct ProcessContext
{
    int numSamples = 0;
    double sampleRate = 44100.0;
    TransportInfo transport;

    /** Samples per beat at the current tempo -- the unit most musical timing works in. */
    double samplesPerBeat() const noexcept
    {
        return sampleRate * 60.0 / (transport.bpm > 0.0 ? transport.bpm : 120.0);
    }
};

struct PortDescriptor
{
    std::string name;
    std::string description {};   ///< optional: empty unless the script says otherwise
};

/** Whether a node is an entry point, an exit point, or an ordinary link in the chain. */
enum class NodeRole
{
    normal,
    source,  ///< receives what the host sends us
    sink     ///< what it receives goes back to the host
};

/** What a node says it is, as opposed to what its type says.

    The name it goes by, where it belongs, and its four lists of ports: the MIDI ones the
    music goes through and the signal ones it listens and announces on. An empty string
    means the type's answer stands; the port lists are always complete, because a node
    that has said nothing about a side has been given that side's default by then. */
struct NodeDeclaration
{
    std::string name;
    std::string category;
    std::string description;

    std::vector<PortDescriptor> inputs;
    std::vector<PortDescriptor> outputs;
    std::vector<PortDescriptor> inlets;
    std::vector<PortDescriptor> outlets;
};

/** One node of a compiled graph, as the others need to know it: what it is called, and
    what its outlets are called. Handed to every node once the graph is wired, so that a
    signal's sender and outlet can be reported as the names they were given. */
struct NodeInGraph
{
    std::string name;
    std::vector<std::string> outlets;
};

/** The input and output ports a node sees during one process call.

    Two kinds, side by side and with their own index spaces: the MIDI ports the music
    goes through, and the signal ports a node says what it decided on. A node may have
    none of either -- a Value node is nothing but an outlet. */
class NodeIO
{
public:
    NodeIO (EventBuffer* inputPorts, size_t numIn, EventBuffer* outputPorts, size_t numOut) noexcept
        : inputs (inputPorts), outputs (outputPorts), numInputs (numIn), numOutputs (numOut) {}

    void setSignalPorts (SignalBuffer* inletPorts, size_t numIn,
                         SignalBuffer* outletPorts, size_t numOut) noexcept
    {
        inlets = inletPorts;
        outlets = outletPorts;
        numInlets = numIn;
        numOutlets = numOut;
    }

    const EventBuffer& in (size_t port = 0) const noexcept  { return inputs[port < numInputs ? port : 0]; }
    EventBuffer& out (size_t port = 0) const noexcept       { return outputs[port < numOutputs ? port : 0]; }

    size_t getNumInputs() const noexcept  { return numInputs; }
    size_t getNumOutputs() const noexcept { return numOutputs; }

    /** Null when the node has no port of that kind, which is the common case: asking is
        cheaper than giving every node in every patch a buffer it never touches. */
    const SignalBuffer* signalIn (size_t port) const noexcept
    {
        return port < numInlets ? &inlets[port] : nullptr;
    }

    SignalBuffer* signalOut (size_t port) const noexcept
    {
        return port < numOutlets ? &outlets[port] : nullptr;
    }

    size_t getNumInlets() const noexcept  { return numInlets; }
    size_t getNumOutlets() const noexcept { return numOutlets; }

private:
    EventBuffer* inputs;
    EventBuffer* outputs;
    size_t numInputs;
    size_t numOutputs;

    SignalBuffer* inlets = nullptr;
    SignalBuffer* outlets = nullptr;
    size_t numInlets = 0;
    size_t numOutlets = 0;
};

/**
    Small, fast, deterministic RNG.

    Random nodes get one of these seeded from a parameter so that a given seed always
    produces the same performance -- a rendered track should not change between bounces.
*/
class Rng
{
public:
    explicit Rng (uint64_t seed = 0x9E3779B97F4A7C15ull) noexcept : state (seed | 1u) {}

    uint32_t nextUInt() noexcept
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<uint32_t> (state >> 32);
    }

    /** Uniform in [0, 1). */
    double nextDouble() noexcept { return nextUInt() / 4294967296.0; }

    /** Uniform in [lo, hi]. */
    int nextInt (int lo, int hi) noexcept
    {
        if (hi <= lo)
            return lo;

        return lo + static_cast<int> (nextUInt() % static_cast<uint32_t> (hi - lo + 1));
    }

    /** Mixed rather than taken as it comes: an xorshift wants a well-spread state, and
        a Seed knob that goes 1, 2, 3 hands it anything but. Without this, small seeds
        start with a zero draw and neighbouring ones play the same performance. */
    void reseed (uint64_t seed) noexcept
    {
        seed += 0x9E3779B97F4A7C15ull;
        seed = (seed ^ (seed >> 30)) * 0xBF58476D1CE4E5B9ull;
        seed = (seed ^ (seed >> 27)) * 0x94D049BB133111EBull;
        state = (seed ^ (seed >> 31)) | 1ull;
    }

private:
    uint64_t state;
};

/**
    Base class for everything that can sit in a pipeline.

    process() runs on the audio thread: no allocation, no locks, no logging. A node
    may emit events with a sampleOffset beyond the end of the block -- the graph
    runner holds them back and releases them in a later block, which is what makes
    delay, echo and arpeggiator nodes straightforward to write.
*/
class Node
{
public:
    virtual ~Node() = default;

    virtual void prepare (const PrepareInfo&) {}

    /** Called when playback stops or the graph is rebuilt. Drop any held state. */
    virtual void reset() {}

    virtual void process (const ProcessContext& ctx, NodeIO& io) = 0;

    /** The parameters this instance turned out to have, when they are not the ones the
        node type declares. A script node builds its own from the script it was given,
        so its descriptor is per instance rather than per type; everything else returns
        null and is described by its NodeDescriptor as usual.

        Valid as soon as the node is constructed, because that is when the graph
        compiler needs it. Non-owning: the node keeps the storage. */
    virtual const std::vector<ParamDescriptor>* declaredParameters() const { return nullptr; }

    /** What this instance turned out to be, when that is not what its type says. A script
        the patch carries describes itself -- its name, and its ports -- the same way it
        declares its own controls, so this is the same question asked about the rest of the
        node.

        Null means "everything my type says", which is also what a script that failed to
        compile answers: it never ran the lines that would have said otherwise, and reading
        its silence as "no name and no ports" would rename the node and take every cable
        with it. */
    virtual const NodeDeclaration* declaredNode() const { return nullptr; }

    /** Message thread, once the graph is wired and before it runs: what every node in the
        graph is called and what its outlets are called, by index. A node that receives
        signals needs this to say who sent one and what they called it -- the runner stamps
        those as numbers, and this is how they become names. Everything else ignores it. */
    virtual void graphWired (const std::vector<NodeInGraph>&) {}

    /** Live numeric parameters, shared with the UI thread. */
    ParameterSet parameters;
};

} // namespace mops
