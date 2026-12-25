#include "ScriptRegistry.h"
#include "BundledScripts.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace mops
{

namespace
{

/** A script that says nothing about itself still has to appear somewhere sensible. */
const char* const defaultCategory = "Scripts";

/** An empty script is one that says nothing, and the compiler has words for that.
    Unreadable is a different thing to tell the user, so the two are not both a bare
    string that happens to be empty. */
std::optional<std::string> readFile (const std::filesystem::path& path)
{
    std::ifstream stream (path, std::ios::binary);

    if (! stream)
        return std::nullopt;

    return std::string { std::istreambuf_iterator<char> (stream), std::istreambuf_iterator<char>() };
}

/** Builds a filesystem path from UTF-8 bytes so non-ASCII user folders work on Windows too. */
std::filesystem::path utf8Path (const std::string& text)
{
    return std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (text.data()), text.size()));
}

std::string pathToUtf8 (const std::filesystem::path& path)
{
    const auto u8 = path.u8string();
    return std::string (reinterpret_cast<const char*> (u8.data()), u8.size());
}

std::string lowercaseAscii (const std::string& text)
{
    std::string out;
    out.reserve (text.size());

    for (char c : text)
        out.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (c))));

    return out;
}

bool isReservedWindowsName (const std::string& name)
{
    const auto dot = name.find ('.');
    const auto stem = lowercaseAscii (dot == std::string::npos ? name : name.substr (0, dot));

    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul")
        return true;

    if (stem.size() == 4 && stem[3] >= '1' && stem[3] <= '9')
        return stem.compare (0, 3, "com") == 0 || stem.compare (0, 3, "lpt") == 0;

    return false;
}

/** The file one script lives in. Built from the name rather than taken from the entry
    so that saving a new script and overwriting an old one are the same line. */
std::filesystem::path fileFor (const ScriptLocation& location, const std::string& name)
{
    return utf8Path (location.directory) / utf8Path (name + ".lua");
}

} // anonymous namespace

//==============================================================================
bool isScriptName (const std::string& name)
{
    if (name.empty() || name.size() > 64)
        return false;

    // A leading dot hides the file from the person who wrote it, and a trailing one is
    // a node type ending in nothing. Neither is what anybody meant to type.
    if (name.front() == '.' || name.back() == '.')
        return false;

    if (name.find ("..") != std::string::npos)
        return false;

    if (! std::all_of (name.begin(), name.end(), [] (unsigned char c)
    {
        return std::isalnum (c) != 0 || c == '_' || c == '-' || c == '.';
    }))
        return false;

    return ! isReservedWindowsName (name);
}

//==============================================================================
void ScriptRegistry::add (ScriptLocation location)
{
    places.push_back (std::move (location));
}

void ScriptRegistry::reload()
{
    entries.clear();
    failures.clear();

    for (const auto& location : places)
        load (location);
}

const ScriptEntry* ScriptRegistry::find (const std::string& type) const
{
    const auto it = std::find_if (entries.begin(), entries.end(),
                                  [&type] (const ScriptEntry& e) { return e.type == type; });

    return it != entries.end() ? &*it : nullptr;
}

const ScriptLocation* ScriptRegistry::place (const std::string& id) const
{
    const auto it = std::find_if (places.begin(), places.end(),
                                  [&id] (const ScriptLocation& l) { return l.id == id; });

    return it != places.end() ? &*it : nullptr;
}

//==============================================================================
LibraryChange ScriptRegistry::editable (const std::string& type, const ScriptEntry** entry) const
{
    const auto* found = find (type);

    if (found == nullptr)
        return LibraryChange::failed ("there is no script called '" + type + "'");

    if (! found->editable || found->path.empty())
        return LibraryChange::failed ("'" + found->name + "' is part of mops, not one of yours");

    *entry = found;
    return { true, {}, found->type, found->name };
}

LibraryChange ScriptRegistry::save (const std::string& locationId, const std::string& name,
                                    const std::string& source, bool overwrite)
{
    const auto* location = place (locationId);

    if (location == nullptr || ! location->editable || location->directory.empty())
        return LibraryChange::failed ("'" + locationId + "' is not a library you can write to");

    if (! isScriptName (name))
        return LibraryChange::failed ("'" + name + "' cannot be the name of a script: letters, "
                                      "digits, dots, dashes and underscores");

    const auto wantedType = location->prefix + name;
    const auto wantedLower = lowercaseAscii (wantedType);
    const auto clashIt = std::find_if (entries.begin(), entries.end(),
                                       [&] (const ScriptEntry& e) { return lowercaseAscii (e.type) == wantedLower; });

    if (clashIt != entries.end() && ! overwrite)
    {
        auto refused = LibraryChange::failed ("there is already a script called '" + clashIt->name + "'");
        refused.clash = true;
        return refused;
    }

    // Overwriting a case-variant clash keeps the existing file name and node type, so
    // Linux does not end up with two files and macOS/Windows does not silently rename a
    // type that open patches refer to.
    const auto targetName = clashIt != entries.end() ? clashIt->name : name;
    const auto targetType = clashIt != entries.end() ? clashIt->type : wantedType;

    std::error_code code;
    std::filesystem::create_directories (utf8Path (location->directory), code);

    const auto path = fileFor (*location, targetName);
    const auto tempPath = utf8Path (location->directory) / utf8Path ("." + targetName + ".lua.tmp");

    {
        std::ofstream stream (tempPath, std::ios::binary | std::ios::trunc);

        if (! stream || ! (stream << source))
        {
            std::filesystem::remove (tempPath, code);
            return LibraryChange::failed ("could not write " + pathToUtf8 (path));
        }

        stream.close();

        if (! stream)
        {
            std::filesystem::remove (tempPath, code);
            return LibraryChange::failed ("could not write " + pathToUtf8 (path));
        }
    }

    // Atomic replace (POSIX rename / MSVC MoveFileExW(MOVEFILE_REPLACE_EXISTING)). Never
    // delete the original before the replacement succeeds: if rename fails, the existing
    // file stays untouched on disk.
    std::filesystem::rename (tempPath, path, code);

    if (code)
    {
        std::error_code removeCode;
        std::filesystem::remove (tempPath, removeCode);
        return LibraryChange::failed ("could not write " + pathToUtf8 (path) + ": " + code.message());
    }

    reload();
    return { true, {}, targetType, targetName };
}

LibraryChange ScriptRegistry::rename (const std::string& type, const std::string& newName)
{
    const ScriptEntry* entry = nullptr;

    if (auto refused = editable (type, &entry); ! refused.ok)
        return refused;

    if (! isScriptName (newName))
        return LibraryChange::failed ("'" + newName + "' cannot be the name of a script: letters, "
                                      "digits, dots, dashes and underscores");

    const auto* location = place (entry->location);

    if (location == nullptr)
        return LibraryChange::failed ("'" + entry->name + "' is in no library");

    if (newName == entry->name)
        return { true, {}, entry->type, entry->name };

    const auto renamed = location->prefix + newName;
    const auto renamedLower = lowercaseAscii (renamed);

    const auto clashIt = std::find_if (entries.begin(), entries.end(),
                                       [&] (const ScriptEntry& e)
                                       {
                                           return &e != entry && lowercaseAscii (e.type) == renamedLower;
                                       });

    if (clashIt != entries.end())
        return LibraryChange::failed ("there is already a script called '" + clashIt->name + "'");

    std::error_code code;
    std::filesystem::rename (utf8Path (entry->path), fileFor (*location, newName), code);

    if (code)
        return LibraryChange::failed ("could not rename " + entry->name + ": " + code.message());

    reload();
    return { true, {}, renamed, newName };
}

LibraryChange ScriptRegistry::remove (const std::string& type)
{
    const ScriptEntry* entry = nullptr;

    if (auto refused = editable (type, &entry); ! refused.ok)
        return refused;

    std::error_code code;
    const auto name = entry->name;

    if (! std::filesystem::remove (utf8Path (entry->path), code) || code)
        return LibraryChange::failed ("could not delete " + name
                                      + (code ? ": " + code.message() : std::string {}));

    reload();
    return { true, {}, type, name };
}

//==============================================================================
void ScriptRegistry::load (const ScriptLocation& location)
{
    if (location.directory.empty())
        loadBundled (location);
    else
        loadDirectory (location);
}

void ScriptRegistry::loadBundled (const ScriptLocation& location)
{
    for (size_t i = 0; i < numBundledScripts; ++i)
        addScript (location, bundledScripts[i].name, {}, bundledScripts[i].source);
}

void ScriptRegistry::loadDirectory (const ScriptLocation& location)
{
    std::error_code code;
    const auto directory = utf8Path (location.directory);

    // A directory nobody has put anything in yet is empty, not broken.
    if (! std::filesystem::is_directory (directory, code))
        return;

    std::vector<std::filesystem::path> files;

    for (const auto& item : std::filesystem::directory_iterator (directory, code))
        if (item.is_regular_file (code) && item.path().extension() == ".lua")
            files.push_back (item.path());

    // The order a directory hands its entries back in is nobody's decision, and the
    // palette's order should not be either.
    std::sort (files.begin(), files.end());

    for (const auto& path : files)
    {
        auto source = readFile (path);

        if (! source.has_value())
        {
            failures.push_back (pathToUtf8 (path) + " could not be read");
            continue;
        }

        addScript (location, pathToUtf8 (path.stem()), pathToUtf8 (path), std::move (*source));
    }
}

void ScriptRegistry::addScript (const ScriptLocation& location, std::string name,
                                std::string path, std::string source)
{
    ScriptEntry entry;
    entry.type = location.prefix + name;
    entry.name = std::move (name);
    entry.location = location.id;
    entry.path = std::move (path);
    entry.source = std::move (source);
    entry.editable = location.editable;

    const auto* clash = find (entry.type);

    if (clash != nullptr)
    {
        failures.push_back ("'" + entry.name + "' wants to be the node type '" + entry.type
                            + "', and so does '" + clash->name + "'");
        return;
    }

    entry.node = inspectScript (entry.source);

    if (! entry.node.ok())
        failures.push_back ("'" + entry.name + "' does not compile: " + entry.node.error);

    // What a script leaves unsaid, the file it lives in says.
    if (entry.node.name.empty())
        entry.node.name = entry.name;

    if (entry.node.category.empty())
        entry.node.category = defaultCategory;

    entries.push_back (std::move (entry));
}

//==============================================================================
ScriptRegistry createDefaultScriptRegistry (const std::string& userDirectory)
{
    ScriptRegistry registry;

    registry.add ({ "builtin", "Built in", {}, {}, false });

    if (! userDirectory.empty())
        registry.add ({ "user", "Yours", userDirectory, "user.", true });

    registry.reload();
    return registry;
}

namespace
{

/** The descriptor shape, given what a script already said it is. Kept apart from
    describeScript so that the registry, which inspected every script when it read it,
    does not compile them all a second time to publish them. */
NodeDescriptor descriptorFrom (const ScriptInterface& described, std::string type,
                               std::string name, const std::string& source)
{
    NodeDescriptor d;
    d.type = std::move (type);
    d.name = described.name.empty() ? std::move (name) : described.name;
    d.category = described.category.empty() ? defaultCategory : described.category;
    d.description = described.description;
    d.role = described.role;
    d.inputs = described.inputs;
    d.outputs = described.outputs;
    d.inlets = described.inlets;
    d.outlets = described.outlets;
    d.parameters = described.parameters;

    // By value: a node type outlives the registry that found it, and the script is
    // what the type *is* rather than a reference to somewhere it can be changed.
    d.factory = [copy = source] (const NodeConfig& config)
    {
        return makeScriptNode (config, copy);
    };

    return d;
}

} // anonymous namespace

NodeDescriptor describeScript (std::string type, std::string name, const std::string& source,
                               std::string* error)
{
    const auto described = inspectScript (source);

    if (error != nullptr)
        *error = described.error;

    return descriptorFrom (described, std::move (type), std::move (name), source);
}

void registerScripts (NodeRegistry& nodes, const ScriptRegistry& scripts)
{
    for (const auto& entry : scripts.all())
    {
        if (! entry.ok())
            continue;

        auto d = descriptorFrom (entry.node, entry.type, entry.name, entry.source);
        d.scriptLocation = entry.location;
        d.editable = entry.editable;

        nodes.add (std::move (d));
    }
}

//==============================================================================
void registerBuiltInNodes (NodeRegistry& registry)
{
    ScriptRegistry library;
    library.add ({ "builtin", "Built in", {}, {}, false });
    library.reload();

    registerScripts (registry, library);
    registerScriptNode (registry);
}

} // namespace mops
