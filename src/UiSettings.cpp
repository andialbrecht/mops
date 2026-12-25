#include "UiSettings.h"

namespace mops
{

juce::File userDataDirectory()
{
    const auto directory = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                               .getChildFile ("mops");

    directory.createDirectory();
    return directory;
}

} // namespace mops

namespace mops::UiSettings
{

namespace
{

constexpr const char* stateKey = "editorLayout";

juce::PropertiesFile& file()
{
    // Given the file rather than the options' idea of where one goes: on Linux that rule
    // is `~/<folderName>`, which would put the layout in a visible `~/mops` while the
    // scripts sit in `~/.config/mops`.
    static juce::PropertiesFile settings { userDataDirectory().getChildFile ("editor.settings"),
                                           juce::PropertiesFile::Options {} };

    return settings;
}

} // anonymous namespace

//==============================================================================
juce::var read()
{
    const auto stored = file().getValue (stateKey);

    if (stored.isEmpty())
        return {};

    // A settings file that has gone bad costs somebody their column widths. It must not
    // cost them the editor, so an unparseable value is the same as no value at all.
    juce::var parsed;

    if (juce::JSON::parse (stored, parsed).wasOk())
        return parsed;

    return {};
}

void write (const juce::var& state)
{
    file().setValue (stateKey, juce::JSON::toString (state, true));
    file().saveIfNeeded();
}

} // namespace mops::UiSettings
