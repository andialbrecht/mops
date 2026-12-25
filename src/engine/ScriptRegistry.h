#pragma once

#include "NodeRegistry.h"
#include "ScriptNode.h"

#include <string>
#include <vector>

namespace mops
{

/**
    Where scripts come from.

    Two to begin with: the library bundled into the binary, which is what mops ships
    with and is not the user's to edit, and a directory of their own. A third -- a
    folder next to a project, a shared library on a server -- is another location, not
    another mechanism.

    `prefix` keeps the node types of one location from colliding with another's. The
    built-ins have none, so a patch saved before any of this still finds `transpose`
    where it left it.
*/
struct ScriptLocation
{
    std::string id;          ///< "builtin", "user"
    std::string name;        ///< what the UI calls it
    std::string directory;   ///< empty means: bundled into the binary
    std::string prefix;      ///< prepended to the node type id
    bool editable = false;
};

/**
    What writing to the library did, in words fit to show a user rather than to parse.

    Every one of these is a thing the person asked for and did not get -- a name that
    cannot be a file, a script that is already there, a location that is not theirs --
    so the reason travels back with the answer instead of being logged somewhere.
*/
struct LibraryChange
{
    bool ok = false;
    std::string error;
    std::string type;        ///< the node type the script registers as afterwards
    std::string name;        ///< what it is called now

    /** Refused because there is already a script of that name. The one refusal worth
        offering a way past, so it is a flag rather than a sentence to match on. */
    bool clash = false;

    static LibraryChange failed (std::string why)
    {
        LibraryChange change;
        change.error = std::move (why);
        return change;
    }
};

/** Whether a name may be a script's. It becomes both a file name and a node type, so it
    is letters, digits and the three characters that join them -- and nothing that could
    name a directory rather than a script. */
bool isScriptName (const std::string& name);

/** One script, and the node type it turned out to describe. */
struct ScriptEntry
{
    std::string type;        ///< the node type it registers as, e.g. "transpose"
    std::string name;        ///< the file name, without the .lua
    std::string location;    ///< ScriptLocation::id
    std::string path;        ///< empty for a bundled script
    std::string source;
    bool editable = false;

    /** What the script says it is. Its `error` is why it is not a node type, when it
        is not one. */
    ScriptInterface node;

    bool ok() const noexcept { return node.ok(); }
};

/**
    The scripts mops can see, wherever they live.

    Message thread only: reloading touches the file system and compiles every script
    once to ask what node type it describes.
*/
class ScriptRegistry
{
public:
    /** Adds a location. The order they are added in is the order the palette shows
        their scripts in. */
    void add (ScriptLocation location);

    /** Reads every location again, from scratch. */
    void reload();

    const std::vector<ScriptLocation>& locations() const noexcept { return places; }
    const std::vector<ScriptEntry>& all() const noexcept { return entries; }

    const ScriptEntry* find (const std::string& type) const;

    /** What could not be read, or did not compile, in words fit to show a user. A
        broken script is one node type missing, not a registry that failed. */
    const std::vector<std::string>& problems() const noexcept { return failures; }

    //==========================================================================
    /** Writing to the library. The three of them together are all a user needs to keep
        their own scripts without ever opening the folder they live in -- which is the
        point: the library is a place in mops, and the directory is how it is stored.

        Only a location that says it is editable can be written to, and only under a
        name that is a name (`isScriptName`) rather than a path. Every one of these
        reads the locations again when it succeeds, so what the registry holds is what
        is on disk.

        Message thread, like the rest of this class. */

    /** Writes a script into an editable location. Refuses to land on top of one that is
        already there unless asked to. */
    LibraryChange save (const std::string& locationId, const std::string& name,
                        const std::string& source, bool overwrite = false);

    /** Gives a script another name -- which is also its node type, so a patch that used
        the old one is a patch with a node type missing. The caller is what tells the
        user that; here it is a rename like any other. */
    LibraryChange rename (const std::string& type, const std::string& newName);

    /** Takes a script out of the library. */
    LibraryChange remove (const std::string& type);

private:
    const ScriptLocation* place (const std::string& id) const;

    /** The one an editable script lives in, with the entry, or the reason there is
        nothing to write to. */
    LibraryChange editable (const std::string& type, const ScriptEntry** entry) const;

    void load (const ScriptLocation& location);
    void loadBundled (const ScriptLocation& location);
    void loadDirectory (const ScriptLocation& location);
    void addScript (const ScriptLocation& location, std::string name, std::string path, std::string source);

    std::vector<ScriptLocation> places;
    std::vector<ScriptEntry> entries;
    std::vector<std::string> failures;
};

/** The locations mops ships with: the bundled library, and the user's own directory
    when there is one to look in. Already loaded. */
ScriptRegistry createDefaultScriptRegistry (const std::string& userDirectory = {});

/** The node type one script describes: its ports, its controls and a factory holding a
    copy of the source. What a script leaves unsaid, `name` says -- which for a script in
    a location is the file it lives in.

    Separate from the registry because a source without a file is still a node type: it
    is how the built-in library is published, and how a test makes one.

    A script that does not compile describes nothing, so it is not a node type: `error`
    is why, and the descriptor that comes back is not one to register. Registering it
    anyway would publish the *default* ports rather than the ones the script names, and
    the first thing anybody heard of the mistake would be a cable that does not fit. */
NodeDescriptor describeScript (std::string type, std::string name, const std::string& source,
                               std::string* error = nullptr);

/** Publishes every script that compiled as a node type, in registry order. The node
    types keep a copy of the source they were built from, so the registry may go. */
void registerScripts (NodeRegistry& nodes, const ScriptRegistry& scripts);

} // namespace mops
