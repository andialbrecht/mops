#pragma once

#include <juce_core/juce_core.h>

namespace mops::ai
{

/**
    Where the model is, and how to reach it.

    Stored in `<app data>/mops/ai.settings`, beside `editor.settings` and the script
    folder. Deliberately **not** in the patch and **not** in `UiSettings`: the first
    would carry an API key into every project file and every preset shared, and the
    second is handed to the web view wholesale, which is the one place the key must
    never reach.
*/
struct AiConfig
{
    /** The base, as a provider writes it: `https://api.openai.com/v1`,
        `http://localhost:1234/v1`, `https://openrouter.ai/api/v1`. The path is appended
        by the client, and a trailing slash is forgiven. */
    juce::String endpoint;
    juce::String model;

    double temperature = 0.7;

    /** What one answer may be, in tokens. Not a cost control: a script arrives inside a
        tool call's arguments, so this is the ceiling on how long a script the assistant
        can write at all, and a low one truncates the JSON rather than the prose. Two
        thousand is about a hundred lines of Lua, which is less than several of the
        node types mops ships with. */
    int maxTokens = 4096;

    /** The model's window, in tokens: what the prompt and the answer together may cost
        before mops starts leaving earlier exchanges out.

        Set it too high and the provider refuses the request, which says so plainly. Set
        it too low and the assistant reads an example, has it dropped between rounds, and
        reads it again until the round limit -- which for a long time said
        only that it had "gone round 8 times". The default is therefore generous rather
        than cautious: a wrong guess in this direction is an error message, and in the
        other it is a mystery. */
    int contextTokens = 32000;

    /** Off for a model that cannot call tools -- it then answers with a fenced Lua
        block and mops extracts it. Worse, and the difference between working with a
        small local model and not working at all. */
    bool toolsEnabled = true;
    bool streaming = true;

    /** The patch scope can be switched off on its own: it is the one that reads the
        whole document, and somebody may want the assistant for scripts only. */
    bool patchScopeEnabled = true;

    /** Where the key comes from, for people who already keep secrets somewhere better
        than a file of ours. Both empty means: the key mops stores itself. */
    juce::String keyFile;
    juce::String keyEnv;

    //==============================================================================
    /** True when the endpoint is on this machine or this network, which is what the
        badge beside the input says and what makes a key optional. */
    bool isLocal() const;

    /** An endpoint, a model, and either a key or a local endpoint that needs none.
        This is what decides whether the assistant appears in the UI at all. */
    bool isConfigured() const;

    /** The key, looked for in this order: a file the user pointed us at, an environment
        variable they named, and last the one mops stores itself. Explicit configuration
        wins over ours, because somebody who sets either of the first two means it.

        Never logged, never stored in a conversation, never sent to the web view. */
    juce::String key() const;

    /** Which of the three answered, for the settings panel to show. Empty when there is
        no key at all. */
    juce::String keySource() const;

    //==============================================================================
    /** The directory is passed in rather than worked out, the way `ScriptRegistry` is
        told where the user's scripts are: it keeps the paths in one place -- the
        processor -- and lets the tests write into a temporary folder instead of into
        the person running them.

        `ai.settings` is a JSON object, which is one difference from `editor.settings`
        beside it and a deliberate one: this is a file people with a local model will
        open and edit by hand. */
    static AiConfig read (const juce::File& directory);
    static void write (const AiConfig&, const juce::File& directory);

    /** Stores (or, given an empty string, forgets) the key mops keeps itself. Written
        to `<app data>/mops/ai.key` with owner-only permissions. Separate from the
        settings file so that a settings file can be copied, diffed or pasted into a
        bug report without carrying a secret with it. */
    static void writeStoredKey (const juce::String& key, const juce::File& directory);

    /** What the web view is told: everything above except the key, plus whether one is
        configured and where it came from. There is no call that answers with the key
        itself -- setting one is write-only. */
    juce::var toVar() const;
    static AiConfig fromVar (const juce::var&);

    /** Where the key lives, so the settings panel can say so rather than pretend. */
    static juce::File storedKeyFile (const juce::File& directory);
    static juce::File settingsFile (const juce::File& directory);

    /** Set once, by the processor, so that `key()` and `isConfigured()` can answer
        without every caller carrying a path around. Empty until then, which reads as
        "no stored key" and is the right answer in a test that never set one. */
    juce::File directory;
};

} // namespace mops::ai
