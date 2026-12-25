#pragma once

#include "MidiEvent.h"

#include <array>
#include <cstdint>

namespace mops
{

/**
    Keeps note-offs consistent with the note-ons that came before them.

    Any node that transposes, re-channels, drops or routes note-ons has to remember
    what it did, because the matching note-off arrives later and must follow the same
    path. Without this you get stuck notes -- the classic failure mode of MIDI plugins.

    The same note can be down more than once: two paths through a patch may carry the
    same pitch on the same channel into one node, and each of them may have been routed
    somewhere different. A slot therefore keeps a queue of what it did rather than one
    answer, oldest first -- which of two identical note-ons a note-off belongs to is not
    a question MIDI can answer, but how many are still sounding, and where each of them
    went, is.

    Fixed 16x128 storage, no allocation, safe to touch from the audio thread.
*/
class NoteRouter
{
public:
    struct Route
    {
        int8_t note = -1;
        int8_t channel = 0;
        int8_t port = 0;
        bool dropped = false;

        /** False means: this note-on was never seen. A note-off for one of those is
            nobody's to swallow -- it is traffic the node knows nothing about. */
        bool active = false;
    };

    void reset() noexcept
    {
        for (auto& channel : slots)
            channel.fill (Slot {});
    }

    /** Records where a note-on went. */
    void remember (int inChannel, int inNote, int outChannel, int outNote, int outPort = 0) noexcept
    {
        if (auto* s = at (inChannel, inNote))
            push (*s, { static_cast<int8_t> (outNote), static_cast<int8_t> (outChannel),
                        static_cast<int8_t> (outPort), false });
    }

    /** Records that a note-on was swallowed, so its note-off can be swallowed too. */
    void rememberDropped (int inChannel, int inNote) noexcept
    {
        if (auto* s = at (inChannel, inNote))
            push (*s, { -1, 0, 0, true });
    }

    /** Takes the oldest note-on back off the slot for an incoming note-off and says
        where it went. Returns false when the note was swallowed on the way in, or was
        never seen at all -- and `result.active` tells those two apart, because they
        want opposite things done with the note-off. */
    bool release (int inChannel, int inNote, Route& result) noexcept
    {
        auto* s = at (inChannel, inNote);

        if (s == nullptr)
            return false;

        Held held;

        if (s->count > 0)
        {
            held = s->held[s->first];
            s->first = static_cast<uint8_t> ((s->first + 1) % maxHeld);
            --s->count;
        }
        else if (s->beyond > 0)
        {
            // More of this note were down at once than the slot could remember. They
            // were counted, so the note-offs stay balanced; the newest route stands in
            // for the ones it could not hold.
            --s->beyond;
            held = s->newest;
        }
        else
        {
            return false;
        }

        result = Route { held.note, held.channel, held.port, held.dropped, true };
        return ! held.dropped;
    }

    /** Calls fn(channel, note, route) once for every note still sounding, then forgets
        them all. Use this to flush note-offs when a node's routing changes underneath
        held notes. */
    template <typename Fn>
    void releaseAll (Fn&& fn) noexcept
    {
        for (int ch = 0; ch < 16; ++ch)
        {
            for (int note = 0; note < 128; ++note)
            {
                auto& s = slots[(size_t) ch][(size_t) note];

                for (uint8_t i = 0; i < s.count; ++i)
                {
                    const auto& held = s.held[(s.first + i) % maxHeld];

                    if (! held.dropped)
                        fn (ch + 1, note, Route { held.note, held.channel, held.port, false, true });
                }

                for (auto extra = s.beyond; extra > 0 && ! s.newest.dropped; --extra)
                    fn (ch + 1, note, Route { s.newest.note, s.newest.channel, s.newest.port, false, true });

                s = Slot {};
            }
        }
    }

private:
    /** How many times the same note can be down at once and still have each of its
        routes remembered. Two paths of a patch carrying one note into a single node is
        the case this exists for; four at once is already a strange patch, and beyond
        that only the count is kept. */
    static constexpr size_t maxHeld = 4;

    struct Held
    {
        int8_t note = -1;
        int8_t channel = 0;
        int8_t port = 0;
        bool dropped = false;
    };

    struct Slot
    {
        std::array<Held, maxHeld> held {};
        Held newest {};
        uint8_t first = 0;
        uint8_t count = 0;
        uint8_t beyond = 0;   ///< note-ons the queue had no room for, counted only
    };

    static void push (Slot& s, const Held& held) noexcept
    {
        s.newest = held;

        if (s.count < maxHeld)
        {
            s.held[(s.first + s.count) % maxHeld] = held;
            ++s.count;
        }
        else if (s.beyond < 255)
        {
            ++s.beyond;
        }
    }

    Slot* at (int channel1to16, int note) noexcept
    {
        if (channel1to16 < 1 || channel1to16 > 16 || note < 0 || note > 127)
            return nullptr;

        return &slots[(size_t) (channel1to16 - 1)][(size_t) note];
    }

    std::array<std::array<Slot, 128>, 16> slots {};
};

/** Channel parameters use 0 for "all channels". */
inline bool channelMatches (int eventChannel, int filterChannel) noexcept
{
    return filterChannel <= 0 || eventChannel == filterChannel;
}

} // namespace mops
