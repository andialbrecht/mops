#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace mops::ai
{

struct ReferenceEntry
{
    juce::String name;      ///< what the model asks for: `node/delay`, `skill/my-notes`
    juce::String summary;   ///< one line, for the index in the system prompt
    juce::String text;
};

/**
    What the assistant may read, and the index it is offered by.

    A "skill" here is nothing more elaborate than a named document, and there are two
    sorts. The node types mops ships with, in the Lua they are written in -- already in
    the binary for the engine's sake, so they cost nothing to offer and are the corpus
    with the strongest claim to being idiomatic. And, when the user has written any, their
    own notes: the Markdown files in `<app data>/mops/skills`. Each is one line in the
    system prompt and a `read_reference` call away.

    **Nothing is compiled in for this.** The manual was, sliced into sections, and so were
    the scripts in `examples/` -- a hundred kilobytes of Lua in every build so that a model
    might ask for one of them. Neither earned it. The API a model needs to write a script
    is 1190 tokens and is stated in the system prompt whole; what a tool is good for is
    "show me one that was actually written", and the built-in nodes already are that.
*/
class Reference
{
public:
    /** The skills folder may be empty or absent, which simply means there are none. */
    explicit Reference (const juce::File& userSkillsDirectory = {});

    const std::vector<ReferenceEntry>& entries() const { return items; }

    /** `name — summary` per line, grouped, for the prompt. */
    juce::String index() const;

    const ReferenceEntry* find (const juce::String& name) const;

    /** Where a user's own skills go. Created on demand, like the script folder: a folder
        somebody is told about has to exist for them to put anything in it. */
    static juce::File userSkillsDirectory (const juce::File& dataDirectory);

private:
    void addNodeScripts();
    void addUserSkills (const juce::File&);

    std::vector<ReferenceEntry> items;
};

} // namespace mops::ai
