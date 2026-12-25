#pragma once

#include "MidiEvent.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace mops
{

/**
    A fixed-capacity, non-allocating list of MIDI events.

    Every port in a compiled graph owns one of these. Writes past the capacity are
    dropped and recorded in `overflowed` rather than growing the buffer -- a runaway
    script node must not be able to allocate on the audio thread.
*/
class EventBuffer
{
public:
    static constexpr size_t capacity = 256;

    using iterator       = MidiEvent*;
    using const_iterator = const MidiEvent*;

    void clear() noexcept
    {
        count = 0;
        overflowed = false;
    }

    bool add (const MidiEvent& e) noexcept
    {
        if (count >= capacity)
        {
            overflowed = true;
            return false;
        }

        events[count++] = e;
        return true;
    }

    /** Appends everything from `other`, keeping the source offsets. */
    void append (const EventBuffer& other) noexcept
    {
        for (const auto& e : other)
            if (! add (e))
                break;
    }

    size_t size() const noexcept  { return count; }
    bool isEmpty() const noexcept { return count == 0; }
    bool didOverflow() const noexcept { return overflowed; }

    MidiEvent&       operator[] (size_t i) noexcept       { return events[i]; }
    const MidiEvent& operator[] (size_t i) const noexcept { return events[i]; }

    iterator       begin() noexcept       { return events.data(); }
    iterator       end() noexcept         { return events.data() + count; }
    const_iterator begin() const noexcept { return events.data(); }
    const_iterator end() const noexcept   { return events.data() + count; }

    /** Removes every event for which `predicate` returns true. */
    template <typename Predicate>
    void removeIf (Predicate&& predicate) noexcept
    {
        const auto newEnd = std::remove_if (begin(), end(), std::forward<Predicate> (predicate));
        count = static_cast<size_t> (newEnd - begin());
    }

    /** Stable sort by sample offset. Nodes may emit out of order; the graph runner
        tidies up before handing events back to the host. */
    void sortByTime() noexcept
    {
        std::stable_sort (begin(), end(), [] (const MidiEvent& a, const MidiEvent& b)
        {
            return a.sampleOffset < b.sampleOffset;
        });
    }

private:
    std::array<MidiEvent, capacity> events {};
    size_t count = 0;
    bool overflowed = false;
};

} // namespace mops
