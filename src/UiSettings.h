#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace mops
{

/** Where this user's mops things live: their scripts, and the editor's layout.

    `~/Library/Application Support/mops`, `~/.config/mops` or `%APPDATA%\mops`, which is
    what the README documents. One function because the two must not drift apart --
    `PropertiesFile::Options` would otherwise pick its own Linux convention and leave a
    visible `~/mops` beside the folder everything else uses.

    Created if it is not there. Message thread only.
*/
juce::File userDataDirectory();

} // namespace mops

namespace mops::UiSettings
{

/** How the editor is arranged: column widths, and what is folded away.

    Not part of the patch. A preset carries what the plugin plays; where somebody put
    their panels is a property of them, and lives in a settings file shared by every
    instance instead (not in web-view `localStorage`, because Windows WebView2 keeps its
    user-data folder in temp and wipes it). Nothing in here is read by the plugin -- the
    UI sends an object and gets the same object back, and the shape of it is the editor's
    business.

    Message thread only.
*/
juce::var read();
void write (const juce::var& state);

} // namespace mops::UiSettings
