#pragma once

#include "engine/Macros.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mops
{

/** One parameter value as a person would read it: `C#2`, `-5 st`, `random`, `on`.

    The host asks for this text every time it draws a value, so it is the one place a
    macro can speak in the units of whatever it drives. The editor formats the same
    values in `format.ts`; the two are meant to agree. */
juce::String formatParameterValue (const ParamDescriptor& parameter, double value);

/** The inverse, for a value typed into the host's parameter field. Returns the number
    it parsed, or nothing when the text means nothing for this parameter. */
std::optional<double> parseParameterValue (const ParamDescriptor& parameter, const juce::String& text);

//==============================================================================
/**
    One of the sixteen parameters the DAW can automate.

    The value is a plain 0…1 and stays exactly what the host sent -- macros never write
    a value back, because a plugin and a lane in read mode would take turns overwriting
    each other. What does change is how the value *reads*: a macro driving a single node
    parameter reports its name, its steps and its text in that parameter's own terms.
*/
class MacroParameter final : public juce::RangedAudioParameter
{
public:
    explicit MacroParameter (int macroIndex);

    /** Message thread. Tells the parameter what it is currently called and, when it
        drives exactly one node parameter, which one. Pass a null descriptor for a macro
        that drives nothing or drives several things -- there is no single language for
        those, and they read as a percentage.

        Returns true when this changes anything the host has already been told, which is
        the caller's cue to send it a parameter-info change. */
    bool setReadout (const std::string& macroName,
                     const ParamDescriptor* target,
                     const MacroTarget* mapping);

    /** The default name, for a macro that has not been given one. */
    juce::String defaultName() const { return "Macro " + juce::String (index + 1); }

    //==============================================================================
    const juce::NormalisableRange<float>& getNormalisableRange() const override { return range; }

    float getValue() const override                 { return value.load (std::memory_order_relaxed); }
    void setValue (float newValue) override         { value.store (newValue, std::memory_order_relaxed); }
    float getDefaultValue() const override          { return 0.0f; }

    juce::String getName (int maximumStringLength) const override;
    juce::String getLabel() const override;
    juce::String getText (float normalised, int maximumStringLength) const override;
    float getValueForText (const juce::String& text) const override;

    int getNumSteps() const override;
    bool isDiscrete() const override;

private:
    struct Readout
    {
        std::string name;
        bool driving = false;
        ParamDescriptor parameter;
        MacroTarget mapping;
    };

    Readout currentReadout() const;

    const int index;
    const juce::NormalisableRange<float> range { 0.0f, 1.0f };
    std::atomic<float> value { 0.0f };

    juce::CriticalSection readoutLock;
    Readout readout;
};

} // namespace mops
