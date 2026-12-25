#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace mops
{

/**
    One value arriving on a signal port.

    Signals are how a node says what it decided, to a node that has to know before the
    music says it. They are not MIDI and never become MIDI: a signal port is a separate
    kind of port with its own cables, so a decision cannot end up at the host by accident
    and MidiEvent stays the eight bytes it is.

    A double rather than a float because a script will send `transport.beat` through one
    of these, and a float has lost the second hour of a piece.
*/
struct SignalEvent
{
    double value = 0.0;

    /** Position within the current block. May exceed the block size, in which case the
        graph runner defers it to a later block, exactly as it does for MIDI. */
    int32_t sampleOffset = 0;

    /** The port it left by, on the node that sent it. Written by whoever emitted it. */
    uint8_t outlet = 0;

    /** The port it arrived on, and which node sent it -- the node's index in the compiled
        graph. Both are facts about the cable rather than about the signal, so the runner
        stamps them while gathering and a script cannot claim to be somebody else. Numbers
        here and names by the time a script sees them. */
    uint8_t inlet = 0;
    uint16_t sender = 0;
};

/**
    A fixed-capacity, non-allocating list of signals, one per signal port.

    Smaller than EventBuffer because a port that carries decisions does not carry
    hundreds of them per block. A script that overflows this is saying something per
    event that it should be saying per decision, and is told so.
*/
class SignalBuffer
{
public:
    static constexpr size_t capacity = 64;

    using iterator       = SignalEvent*;
    using const_iterator = const SignalEvent*;

    void clear() noexcept
    {
        count = 0;
        overflowed = false;
    }

    bool add (const SignalEvent& s) noexcept
    {
        if (count >= capacity)
        {
            overflowed = true;
            return false;
        }

        signals[count++] = s;
        return true;
    }

    /** Appends everything from `other`, stamped with the inlet it is arriving on and the
        node it came from. The outlet it left by travels with it untouched: that is the
        sender's word for what it is saying, and the receiver is told both. */
    void append (const SignalBuffer& other, size_t destinationInlet, size_t sourceNode) noexcept
    {
        for (auto s : other)
        {
            s.inlet = static_cast<uint8_t> (destinationInlet);
            s.sender = static_cast<uint16_t> (sourceNode);

            if (! add (s))
                break;
        }
    }

    size_t size() const noexcept  { return count; }
    bool isEmpty() const noexcept { return count == 0; }
    bool didOverflow() const noexcept { return overflowed; }

    SignalEvent&       operator[] (size_t i) noexcept       { return signals[i]; }
    const SignalEvent& operator[] (size_t i) const noexcept { return signals[i]; }

    iterator       begin() noexcept       { return signals.data(); }
    iterator       end() noexcept         { return signals.data() + count; }
    const_iterator begin() const noexcept { return signals.data(); }
    const_iterator end() const noexcept   { return signals.data() + count; }

    template <typename Predicate>
    void removeIf (Predicate&& predicate) noexcept
    {
        const auto newEnd = std::remove_if (begin(), end(), std::forward<Predicate> (predicate));
        count = static_cast<size_t> (newEnd - begin());
    }

    void sortByTime() noexcept
    {
        std::stable_sort (begin(), end(), [] (const SignalEvent& a, const SignalEvent& b)
        {
            return a.sampleOffset < b.sampleOffset;
        });
    }

private:
    std::array<SignalEvent, capacity> signals {};
    size_t count = 0;
    bool overflowed = false;
};

} // namespace mops
