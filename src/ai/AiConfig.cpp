#include "AiConfig.h"

#if JUCE_MAC || JUCE_LINUX || JUCE_BSD
 #include <sys/stat.h>
#endif

namespace mops::ai
{

namespace
{

juce::String trimmedKey (const juce::String& raw)
{
    // A key pasted out of a password manager, or read from a file somebody wrote with
    // an editor, arrives with a newline on it more often than not.
    return raw.trim();
}

/** Owner-only, on the platforms that have a word for it. Windows inherits the user
    profile's ACL, which is the same intent by another mechanism. */
void restrictToOwner ([[maybe_unused]] const juce::File& file)
{
   #if JUCE_MAC || JUCE_LINUX || JUCE_BSD
    ::chmod (file.getFullPathName().toRawUTF8(), S_IRUSR | S_IWUSR);
   #endif
}

double numberOr (const juce::var& object, const char* name, double fallback)
{
    const auto value = object.getProperty (name, {});
    return value.isDouble() || value.isInt() || value.isInt64() ? static_cast<double> (value) : fallback;
}

bool boolOr (const juce::var& object, const char* name, bool fallback)
{
    const auto value = object.getProperty (name, {});
    return value.isBool() ? static_cast<bool> (value) : fallback;
}

} // anonymous namespace

//==============================================================================
juce::File AiConfig::settingsFile (const juce::File& directory)
{
    return directory.getChildFile ("ai.settings");
}

juce::File AiConfig::storedKeyFile (const juce::File& directory)
{
    return directory.getChildFile ("ai.key");
}

//==============================================================================
bool AiConfig::isLocal() const
{
    // juce::URL::getDomain() splits on the first colon and mangles bracketed IPv6
    // literals like http://[::1]:1234/v1, so extract those explicitly first.
    juce::String host;

    if (const auto schemeEnd = endpoint.indexOf ("://"); schemeEnd >= 0)
    {
        const auto authority = endpoint.substring (schemeEnd + 3);

        if (authority.startsWithChar ('['))
            if (const auto close = authority.indexOfChar (']'); close > 1)
                host = authority.substring (1, close).toLowerCase();
    }

    if (host.isEmpty())
        host = juce::URL (endpoint).getDomain().toLowerCase();

    if (host.isEmpty())
        return false;

    if (host == "localhost" || host == "127.0.0.1" || host == "::1" || host.endsWith (".local"))
        return true;

    // A model on the machine in the other room is still a model that does not leave the
    // building, and the badge should say so. Private ranges only -- anything routable is
    // somebody else's computer as far as this is concerned.
    return host.startsWith ("10.")
        || host.startsWith ("192.168.")
        || (host.startsWith ("172.")
            && juce::isPositiveAndBelow (host.fromFirstOccurrenceOf (".", false, false)
                                             .upToFirstOccurrenceOf (".", false, false)
                                             .getIntValue() - 16, 16));
}

bool AiConfig::isConfigured() const
{
    if (endpoint.isEmpty() || model.isEmpty())
        return false;

    // A model on this machine needs no key, and demanding one would be the plugin
    // insisting on a secret to talk to a program on the same disk.
    return key().isNotEmpty() || isLocal();
}

juce::String AiConfig::key() const
{
    if (keyFile.isNotEmpty())
    {
        const juce::File file (keyFile);

        if (file.existsAsFile())
            return trimmedKey (file.loadFileAsString());
    }

    if (keyEnv.isNotEmpty())
        if (const auto fromEnvironment = juce::SystemStats::getEnvironmentVariable (keyEnv, {});
            fromEnvironment.isNotEmpty())
            return trimmedKey (fromEnvironment);

    if (directory != juce::File())
        if (const auto stored = storedKeyFile (directory); stored.existsAsFile())
            return trimmedKey (stored.loadFileAsString());

    return {};
}

juce::String AiConfig::keySource() const
{
    if (keyFile.isNotEmpty() && juce::File (keyFile).existsAsFile())
        return "file";

    if (keyEnv.isNotEmpty() && juce::SystemStats::getEnvironmentVariable (keyEnv, {}).isNotEmpty())
        return "environment";

    if (directory != juce::File() && storedKeyFile (directory).existsAsFile())
        return "stored";

    return {};
}

//==============================================================================
AiConfig AiConfig::read (const juce::File& directory)
{
    AiConfig config;
    config.directory = directory;

    const auto file = settingsFile (directory);

    if (! file.existsAsFile())
        return config;

    const auto parsed = juce::JSON::parse (file.loadFileAsString());

    // A settings file that has gone bad costs somebody their endpoint. It must not cost
    // them the editor, and an unreadable one is the same as none -- which reads as "not
    // configured", so the assistant simply does not appear.
    if (parsed.getDynamicObject() == nullptr)
        return config;

    auto fromFile = fromVar (parsed);
    fromFile.directory = directory;
    return fromFile;
}

void AiConfig::write (const AiConfig& config, const juce::File& directory)
{
    directory.createDirectory();

    auto* object = new juce::DynamicObject();
    object->setProperty ("endpoint", config.endpoint);
    object->setProperty ("model", config.model);
    object->setProperty ("temperature", config.temperature);
    object->setProperty ("maxTokens", config.maxTokens);
    object->setProperty ("contextTokens", config.contextTokens);
    object->setProperty ("tools", config.toolsEnabled);
    object->setProperty ("streaming", config.streaming);
    object->setProperty ("patchScope", config.patchScopeEnabled);
    object->setProperty ("keyFile", config.keyFile);
    object->setProperty ("keyEnv", config.keyEnv);

    settingsFile (directory).replaceWithText (juce::JSON::toString (juce::var (object), false));
}

void AiConfig::writeStoredKey (const juce::String& newKey, const juce::File& directory)
{
    const auto file = storedKeyFile (directory);

    if (trimmedKey (newKey).isEmpty())
    {
        file.deleteFile();
        return;
    }

    directory.createDirectory();
    file.replaceWithText (trimmedKey (newKey));
    restrictToOwner (file);
}

//==============================================================================
juce::var AiConfig::toVar() const
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("endpoint", endpoint);
    object->setProperty ("model", model);
    object->setProperty ("temperature", temperature);
    object->setProperty ("maxTokens", maxTokens);
    object->setProperty ("contextTokens", contextTokens);
    object->setProperty ("tools", toolsEnabled);
    object->setProperty ("streaming", streaming);
    object->setProperty ("patchScope", patchScopeEnabled);
    object->setProperty ("keyFile", keyFile);
    object->setProperty ("keyEnv", keyEnv);

    // What the panel needs to talk about the key without ever holding it.
    object->setProperty ("keySource", keySource());
    object->setProperty ("hasKey", key().isNotEmpty());
    object->setProperty ("local", isLocal());
    object->setProperty ("configured", isConfigured());
    object->setProperty ("keyPath", directory != juce::File() ? storedKeyFile (directory).getFullPathName()
                                                              : juce::String());

    return juce::var (object);
}

AiConfig AiConfig::fromVar (const juce::var& value)
{
    AiConfig config;

    if (value.getDynamicObject() == nullptr)
        return config;

    config.endpoint = value.getProperty ("endpoint", "").toString().trim();
    config.model = value.getProperty ("model", "").toString().trim();
    config.temperature = juce::jlimit (0.0, 2.0, numberOr (value, "temperature", config.temperature));
    config.maxTokens = juce::jlimit (16, 32768, (int) numberOr (value, "maxTokens", config.maxTokens));
    config.contextTokens = juce::jlimit (1000, 1000000, (int) numberOr (value, "contextTokens", config.contextTokens));
    config.toolsEnabled = boolOr (value, "tools", config.toolsEnabled);
    config.streaming = boolOr (value, "streaming", config.streaming);
    config.patchScopeEnabled = boolOr (value, "patchScope", config.patchScopeEnabled);
    config.keyFile = value.getProperty ("keyFile", "").toString().trim();
    config.keyEnv = value.getProperty ("keyEnv", "").toString().trim();

    // Whatever the UI sent under `key`, `hasKey` or `keySource` is not read here: the
    // key travels by its own call, and this one is reachable from the web view.
    return config;
}

} // namespace mops::ai
