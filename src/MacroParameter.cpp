#include "MacroParameter.h"

namespace mops
{

namespace
{

/** The controller names the script API and the inspector both use, so a macro on a CC
    parameter reads the same in the DAW as it does in the editor. */
juce::String controllerName (int number)
{
    switch (number)
    {
        case 1:  return "Mod wheel";
        case 2:  return "Breath";
        case 4:  return "Foot";
        case 7:  return "Volume";
        case 8:  return "Balance";
        case 10: return "Pan";
        case 11: return "Expression";
        case 64: return "Sustain";
        case 65: return "Portamento";
        case 66: return "Sostenuto";
        case 67: return "Soft pedal";
        case 68: return "Legato";
        default: break;
    }

    return "CC " + juce::String (number);
}

int roundedIndex (double value, const ParamDescriptor& parameter)
{
    const auto lowest = static_cast<int> (std::min (parameter.minValue, parameter.maxValue));
    const auto highest = static_cast<int> (std::max (parameter.minValue, parameter.maxValue));

    return juce::jlimit (lowest, highest, juce::roundToInt (value));
}

} // anonymous namespace

//==============================================================================
juce::String formatParameterValue (const ParamDescriptor& parameter, double value)
{
    switch (parameter.type)
    {
        case ParamType::toggle:
            return value >= 0.5 ? "on" : "off";

        case ParamType::choice:
        {
            const auto choice = juce::roundToInt (value);

            if (juce::isPositiveAndBelow (choice, (int) parameter.choices.size()))
                return juce::String (parameter.choices[(size_t) choice]);

            return juce::String (choice);
        }

        case ParamType::note:
            // Middle C is C3, as it is everywhere else in mops.
            return juce::MidiMessage::getMidiNoteName (roundedIndex (value, parameter), true, true, 3);

        case ParamType::cc:
            return controllerName (roundedIndex (value, parameter));

        case ParamType::channel:
            return value < 1.0 ? "all ch" : "ch " + juce::String (juce::roundToInt (value));

        case ParamType::integer:
        {
            const auto number = juce::roundToInt (value);
            const auto sign = number > 0 && parameter.minValue < 0.0 ? "+" : "";
            return sign + juce::String (number) + juce::String (parameter.unit);
        }

        case ParamType::number:
        {
            const auto text = std::abs (value) >= 100.0 ? juce::String (value, 0) : juce::String (value, 2);
            return parameter.unit.empty() ? text : text + " " + juce::String (parameter.unit);
        }

        case ParamType::text:
        case ParamType::textarea:
        case ParamType::code:
            break;
    }

    return {};
}

std::optional<double> parseParameterValue (const ParamDescriptor& parameter, const juce::String& text)
{
    const auto trimmed = text.trim();

    switch (parameter.type)
    {
        case ParamType::toggle:
            if (trimmed.equalsIgnoreCase ("on") || trimmed.equalsIgnoreCase ("true"))  return 1.0;
            if (trimmed.equalsIgnoreCase ("off") || trimmed.equalsIgnoreCase ("false")) return 0.0;
            break;

        case ParamType::choice:
            for (size_t i = 0; i < parameter.choices.size(); ++i)
                if (trimmed.equalsIgnoreCase (juce::String (parameter.choices[i])))
                    return static_cast<double> (i);

            break;

        case ParamType::note:
            for (int note = 0; note <= 127; ++note)
            {
                if (trimmed.equalsIgnoreCase (juce::MidiMessage::getMidiNoteName (note, true, true, 3))
                    || trimmed.equalsIgnoreCase (juce::MidiMessage::getMidiNoteName (note, false, true, 3)))
                    return static_cast<double> (note);
            }

            break;

        case ParamType::cc:
            for (int cc = 0; cc <= 127; ++cc)
                if (trimmed.equalsIgnoreCase (controllerName (cc)))
                    return static_cast<double> (cc);

            break;

        case ParamType::channel:
            if (trimmed.equalsIgnoreCase ("all")
                || trimmed.equalsIgnoreCase ("all ch")
                || trimmed.equalsIgnoreCase ("all channels"))
                return 0.0;

            break;

        case ParamType::number:
        case ParamType::integer:
        case ParamType::text:
        case ParamType::textarea:
        case ParamType::code:
            break;
    }

    // Anything with a number in it is taken at its word: "-5 st" is -5, "ch 3" is 3.
    if (trimmed.containsAnyOf ("0123456789"))
        return trimmed.retainCharacters ("-0123456789.").getDoubleValue();

    return std::nullopt;
}

//==============================================================================
MacroParameter::MacroParameter (int macroIndex)
    : juce::RangedAudioParameter (juce::ParameterID { "macro" + juce::String (macroIndex + 1), 1 },
                                  "Macro " + juce::String (macroIndex + 1)),
      index (macroIndex)
{
}

bool MacroParameter::setReadout (const std::string& macroName,
                                 const ParamDescriptor* target,
                                 const MacroTarget* mapping)
{
    Readout updated;
    updated.name = macroName;
    updated.driving = target != nullptr && mapping != nullptr;

    if (updated.driving)
    {
        updated.parameter = *target;
        updated.mapping = *mapping;
    }

    const juce::ScopedLock lock (readoutLock);

    const auto nameChanged = readout.name != updated.name;
    const auto stepsChanged = readout.driving != updated.driving
                           || (updated.driving
                               && (readout.parameter.type != updated.parameter.type
                                   || ! juce::exactlyEqual (readout.parameter.step, updated.parameter.step)
                                   || readout.parameter.unit != updated.parameter.unit
                                   || readout.parameter.choices != updated.parameter.choices
                                   || ! juce::exactlyEqual (readout.mapping.min, updated.mapping.min)
                                   || ! juce::exactlyEqual (readout.mapping.max, updated.mapping.max)));

    readout = std::move (updated);
    return nameChanged || stepsChanged;
}

MacroParameter::Readout MacroParameter::currentReadout() const
{
    const juce::ScopedLock lock (readoutLock);
    return readout;
}

//==============================================================================
juce::String MacroParameter::getName (int maximumStringLength) const
{
    const auto current = currentReadout();
    const auto shown = current.name.empty() ? defaultName() : juce::String (current.name);

    return shown.substring (0, maximumStringLength);
}

juce::String MacroParameter::getLabel() const
{
    const auto current = currentReadout();

    // Only a percentage carries a unit of its own; everything else says it in the text,
    // where the note names and option names live.
    return current.driving ? juce::String() : juce::String ("%");
}

juce::String MacroParameter::getText (float normalised, int maximumStringLength) const
{
    const auto current = currentReadout();

    const auto text = current.driving
                        ? formatParameterValue (current.parameter,
                                                macroTargetValue (current.parameter, current.mapping, normalised))
                        : juce::String (juce::roundToInt (normalised * 100.0f));

    return maximumStringLength > 0 ? text.substring (0, maximumStringLength) : text;
}

float MacroParameter::getValueForText (const juce::String& text) const
{
    const auto current = currentReadout();

    if (! current.driving)
        return juce::jlimit (0.0f, 1.0f, text.getFloatValue() / 100.0f);

    const auto parsed = parseParameterValue (current.parameter, text);

    if (! parsed.has_value())
        return getValue();

    const auto low = current.mapping.hasRange() ? current.mapping.min : current.parameter.minValue;
    const auto high = current.mapping.hasRange() ? current.mapping.max : current.parameter.maxValue;

    if (juce::exactlyEqual (low, high))
        return 0.0f;

    return juce::jlimit (0.0f, 1.0f, static_cast<float> ((*parsed - low) / (high - low)));
}

int MacroParameter::getNumSteps() const
{
    const auto current = currentReadout();

    if (! current.driving)
        return juce::AudioProcessor::getDefaultNumParameterSteps();

    const auto step = parameterStep (current.parameter);

    if (step <= 0.0)
        return juce::AudioProcessor::getDefaultNumParameterSteps();

    const auto low = current.mapping.hasRange() ? current.mapping.min : current.parameter.minValue;
    const auto high = current.mapping.hasRange() ? current.mapping.max : current.parameter.maxValue;
    const auto steps = juce::roundToInt (std::abs (high - low) / step) + 1;

    // One step is not a control the host can draw; leave those looking continuous.
    return steps >= 2 ? steps : juce::AudioProcessor::getDefaultNumParameterSteps();
}

bool MacroParameter::isDiscrete() const
{
    return getNumSteps() != juce::AudioProcessor::getDefaultNumParameterSteps();
}

} // namespace mops
