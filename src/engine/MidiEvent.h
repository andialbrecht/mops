#pragma once

#include <cstdint>

namespace mops
{

/** Status byte types, channel nibble masked out. */
enum class MidiType : uint8_t
{
    noteOff         = 0x80,
    noteOn          = 0x90,
    polyPressure    = 0xA0,
    controlChange   = 0xB0,
    programChange   = 0xC0,
    channelPressure = 0xD0,
    pitchBend       = 0xE0,
};

/**
    A single channel-voice MIDI event.

    Deliberately a trivial POD of 8 bytes: everything in the engine lives in
    pre-allocated arrays of these, so nothing on the audio thread ever allocates.
    SysEx and other system-common messages are not represented here; they bypass
    the graph and are passed through untouched (see MopsProcessor).
*/
struct MidiEvent
{
    /** Position within the current block. May temporarily exceed the block size,
        in which case the graph runner defers the event to a later block. */
    int32_t sampleOffset = 0;

    uint8_t status = 0;  ///< full status byte, including the channel nibble
    uint8_t data1  = 0;
    uint8_t data2  = 0;
    uint8_t flags  = 0;  ///< reserved (event tagging / provenance)

    //==============================================================================
    constexpr MidiType type() const noexcept  { return static_cast<MidiType> (status & 0xF0); }

    /** Channel in the 1..16 range that musicians and the UI use. */
    constexpr int channel() const noexcept    { return (status & 0x0F) + 1; }

    constexpr void setChannel (int channel1to16) noexcept
    {
        const auto clamped = channel1to16 < 1 ? 1 : (channel1to16 > 16 ? 16 : channel1to16);
        status = static_cast<uint8_t> ((status & 0xF0) | (clamped - 1));
    }

    constexpr bool isNoteOn() const noexcept  { return type() == MidiType::noteOn && data2 > 0; }

    /** True for note-offs and for note-ons with zero velocity, which every sane
        MIDI source uses interchangeably. */
    constexpr bool isNoteOff() const noexcept
    {
        return type() == MidiType::noteOff || (type() == MidiType::noteOn && data2 == 0);
    }

    constexpr bool isNote() const noexcept    { return type() == MidiType::noteOn || type() == MidiType::noteOff; }
    constexpr bool isCC() const noexcept      { return type() == MidiType::controlChange; }
    constexpr bool isPitchBend() const noexcept { return type() == MidiType::pitchBend; }

    constexpr int noteNumber() const noexcept { return data1; }
    constexpr int velocity() const noexcept   { return data2; }
    constexpr int ccNumber() const noexcept   { return data1; }
    constexpr int ccValue() const noexcept    { return data2; }

    constexpr void setNoteNumber (int n) noexcept { data1 = clamp7 (n); }
    constexpr void setVelocity (int v) noexcept   { data2 = clamp7 (v); }

    /** Pitch bend as a 14-bit value, 0..16383, centred at 8192. */
    constexpr int pitchBendValue() const noexcept { return data1 | (data2 << 7); }

    constexpr void setPitchBendValue (int value) noexcept
    {
        const auto v = value < 0 ? 0 : (value > 16383 ? 16383 : value);
        data1 = static_cast<uint8_t> (v & 0x7F);
        data2 = static_cast<uint8_t> ((v >> 7) & 0x7F);
    }

    //==============================================================================
    static constexpr uint8_t clamp7 (int v) noexcept
    {
        return static_cast<uint8_t> (v < 0 ? 0 : (v > 127 ? 127 : v));
    }

    static constexpr MidiEvent make (MidiType t, int channel1to16, int d1, int d2, int offset = 0) noexcept
    {
        MidiEvent e;
        e.status = static_cast<uint8_t> (static_cast<uint8_t> (t) | 0x0F);
        e.setChannel (channel1to16);
        e.data1 = clamp7 (d1);
        e.data2 = clamp7 (d2);
        e.sampleOffset = offset;
        return e;
    }

    static constexpr MidiEvent noteOn (int channel, int note, int velocity, int offset = 0) noexcept
    {
        return make (MidiType::noteOn, channel, note, velocity, offset);
    }

    static constexpr MidiEvent noteOff (int channel, int note, int velocity = 0, int offset = 0) noexcept
    {
        return make (MidiType::noteOff, channel, note, velocity, offset);
    }

    static constexpr MidiEvent controlChange (int channel, int cc, int value, int offset = 0) noexcept
    {
        return make (MidiType::controlChange, channel, cc, value, offset);
    }
};

static_assert (sizeof (MidiEvent) == 8, "MidiEvent is expected to stay small and trivially copyable");

} // namespace mops
