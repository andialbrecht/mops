#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace mops::ai
{

struct HttpRequest
{
    juce::String url;
    juce::StringPairArray headers;
    juce::String body;
    int timeoutMs = 120000;
};

struct HttpResult
{
    int status = 0;
    /** Set when the request never got as far as a status code. */
    juce::String error;
};

/**
    One POST, delivered in pieces.

    An interface from the first commit rather than a refactor later, because it is what
    makes the tests possible: a fake transport replays a recorded stream and everything
    above the wire runs in milliseconds without a network.

    `onChunk` is called on whatever thread the transport runs on -- which is the caller's
    thread, since `post` is synchronous. Returning false from `shouldContinue` asks it to
    stop reading and close.
*/
class HttpTransport
{
public:
    using ChunkHandler = std::function<void (const juce::String&)>;
    using ContinueCheck = std::function<bool()>;

    virtual ~HttpTransport() = default;

    virtual HttpResult post (const HttpRequest&, const ChunkHandler& onChunk,
                             const ContinueCheck& shouldContinue) = 0;

    /** Ends whatever is in flight, from another thread. Called when a turn is cancelled
        and when the plugin is going away -- a blocking read that could only end by
        timing out would hold a destructor open for a minute. */
    virtual void cancel() {}

    /** Lets the next request through again. */
    virtual void resume() {}
};

//==============================================================================
/** The real one, over `juce::URL`.

    On Linux this needs `JUCE_USE_CURL=1`: without it JUCE's `WebInputStream` there is a
    raw-socket implementation with no TLS at all, so every `https://` endpoint fails to
    connect and only a local model over plain HTTP would work. See `CMakeLists.txt`,
    where the flag is set.
*/
class JuceHttpTransport final : public HttpTransport
{
public:
    HttpResult post (const HttpRequest&, const ChunkHandler&, const ContinueCheck&) override;

    void cancel() override;
    void resume() override;

private:
    juce::CriticalSection activeLock;
    juce::WebInputStream* active = nullptr;
    bool cancelled = false;
};

} // namespace mops::ai
