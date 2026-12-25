#include "Reference.h"

#include "engine/BundledScripts.h"

namespace mops::ai
{

namespace
{

/** The first thing a Lua file says about itself, which by convention here is a comment
    at the top. Falls back to nothing rather than to the first line of code. */
juce::String leadingComment (const juce::String& source)
{
    for (const auto& line : juce::StringArray::fromLines (source))
    {
        const auto trimmed = line.trim();

        if (trimmed.isEmpty())
            continue;

        if (! trimmed.startsWith ("--"))
            return {};

        return trimmed.trimCharactersAtStart ("- ").trim();
    }

    return {};
}

juce::String firstProseLine (const juce::String& markdown)
{
    for (const auto& line : juce::StringArray::fromLines (markdown))
    {
        const auto trimmed = line.trim();

        if (trimmed.isNotEmpty())
            return trimmed.trimCharactersAtStart ("# ").trim();
    }

    return {};
}

juce::String firstSentence (const juce::String& text, int limit)
{
    auto flat = text.replace ("\n", " ").trim();

    if (const auto stop = flat.indexOf (". "); stop > 0 && stop < limit)
        return flat.substring (0, stop + 1);

    return flat.length() > limit ? flat.substring (0, limit) + "…" : flat;
}

} // anonymous namespace

//==============================================================================
Reference::Reference (const juce::File& skillsDirectory)
{
    addNodeScripts();

    if (skillsDirectory != juce::File())
        addUserSkills (skillsDirectory);
}

juce::File Reference::userSkillsDirectory (const juce::File& dataDirectory)
{
    const auto directory = dataDirectory.getChildFile ("skills");

    directory.createDirectory();
    return directory;
}

//==============================================================================
void Reference::addNodeScripts()
{
    // Every node type mops ships with, in the Lua it is written in. Already in the
    // binary for the engine's sake, so this costs nothing and is the corpus with the
    // strongest claim to being idiomatic -- it is what the API was designed against.
    for (size_t i = 0; i < numBundledScripts; ++i)
    {
        const auto& script = bundledScripts[i];

        ReferenceEntry entry;
        entry.name = "node/" + juce::String (script.name);
        entry.text = juce::String (juce::CharPointer_UTF8 (script.source));
        entry.summary = leadingComment (entry.text);

        if (entry.summary.isEmpty())
            entry.summary = "the source of the built-in " + juce::String (script.name) + " node";

        items.push_back (std::move (entry));
    }
}

void Reference::addUserSkills (const juce::File& directory)
{
    for (const auto& file : directory.findChildFiles (juce::File::findFiles, false, "*.md"))
    {
        ReferenceEntry entry;
        entry.name = "skill/" + file.getFileNameWithoutExtension();
        entry.text = file.loadFileAsString();
        entry.summary = firstProseLine (entry.text);

        if (entry.summary.isEmpty())
            entry.summary = file.getFileNameWithoutExtension();

        items.push_back (std::move (entry));
    }
}

//==============================================================================
juce::String Reference::index() const
{
    juce::String result;
    juce::String group;

    for (const auto& entry : items)
    {
        const auto entryGroup = entry.name.upToFirstOccurrenceOf ("/", false, false);

        if (entryGroup != group)
        {
            group = entryGroup;
            result << "\n";
        }

        result << "  " << entry.name << " — " << firstSentence (entry.summary, 110) << "\n";
    }

    return result;
}

const ReferenceEntry* Reference::find (const juce::String& name) const
{
    const auto wanted = name.trim();

    for (const auto& entry : items)
        if (entry.name == wanted)
            return &entry;

    // A model that asks for `callbacks` rather than `scripting/callbacks` has asked a
    // reasonable question, and refusing it on a prefix would waste a turn.
    for (const auto& entry : items)
        if (entry.name.fromLastOccurrenceOf ("/", false, false) == wanted)
            return &entry;

    return nullptr;
}

} // namespace mops::ai
