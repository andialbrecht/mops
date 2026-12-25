#pragma once

#include <juce_core/juce_core.h>

namespace mops::ai
{

/**
    What one document does to another, in sentences.

    Generated from the two versions rather than written by the model, and that is the
    point of it: a proposal describes itself with what it *is*, so it cannot claim to
    add a delay and quietly delete half the patch.

    Returns an empty string when the two documents are the same.
*/
juce::String describePatchChange (const juce::var& before, const juce::var& after);

/** The same idea for a script: a line count and the first line that differs is enough
    to know whether to read the diff or trust it. */
juce::String describeScriptChange (const juce::String& before, const juce::String& after);

} // namespace mops::ai
