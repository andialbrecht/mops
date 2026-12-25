#include "HttpTransport.h"

namespace mops::ai
{

namespace
{

/** How many bytes at the end of a buffer are the start of a UTF-8 character that has
    not finished arriving.

    A read stops at 4096 bytes, not at a character, so a chunk boundary lands inside a
    multi-byte sequence sooner or later -- and the first thing it garbles is an umlaut in
    the model's own answer. What is incomplete is held back for the next read rather than
    converted into a replacement character nobody can undo. */
int trailingPartialUtf8 (const char* data, int size)
{
    for (int back = 1; back <= 3 && back <= size; ++back)
    {
        const auto byte = static_cast<unsigned char> (data[size - back]);

        if ((byte & 0xC0) == 0x80)
            continue;   // a continuation byte: keep looking for the one that leads it

        const auto expected = (byte & 0x80) == 0x00 ? 1
                            : (byte & 0xE0) == 0xC0 ? 2
                            : (byte & 0xF0) == 0xE0 ? 3
                            : (byte & 0xF8) == 0xF0 ? 4
                                                    : 1;   // not a lead byte; not ours to fix

        return expected > back ? back : 0;
    }

    return 0;
}

} // anonymous namespace

//==============================================================================
HttpResult JuceHttpTransport::post (const HttpRequest& request, const ChunkHandler& onChunk,
                                    const ContinueCheck& shouldContinue)
{
    HttpResult result;

    juce::String headerLines;

    for (const auto& name : request.headers.getAllKeys())
        headerLines << name << ": " << request.headers[name] << "\r\n";

    // A `WebInputStream` by hand rather than `URL::createInputStream`, for one reason:
    // it can be cancelled from another thread. A plugin can be closed while a model is
    // still answering, and a read that can only end by timing out would hold the
    // destructor open for as long as the connection timeout.
    juce::WebInputStream stream (juce::URL (request.url).withPOSTData (request.body), true);

    stream.withExtraHeaders (headerLines)
          .withConnectionTimeout (request.timeoutMs)
          .withNumRedirectsToFollow (5);

    {
        const juce::ScopedLock lock (activeLock);

        if (cancelled)
        {
            result.error = "cancelled";
            return result;
        }

        active = &stream;
    }

    const auto connected = stream.connect (nullptr);

    result.status = stream.getStatusCode();

    if (! connected && result.status == 0)
    {
        // No status code either, so there is nothing to report but the fact. The two
        // ordinary causes are a machine that is not answering and, on Linux built
        // without curl, an https endpoint JUCE cannot speak to at all.
        result.error = "could not reach " + juce::URL (request.url).getDomain();

        const juce::ScopedLock lock (activeLock);
        active = nullptr;
        return result;
    }

    // Small enough that a token arrives as a token rather than in batches of a hundred,
    // large enough not to make a syscall per character.
    constexpr int blockSize = 4096;
    juce::HeapBlock<char> block (blockSize);
    juce::MemoryBlock carried;

    for (;;)
    {
        if (shouldContinue != nullptr && ! shouldContinue())
            break;

        const auto bytesRead = stream.read (block.getData(), blockSize);

        if (bytesRead <= 0)
            break;

        carried.append (block.getData(), (size_t) bytesRead);

        const auto* bytes = static_cast<const char*> (carried.getData());
        const auto size = (int) carried.getSize();
        const auto whole = size - trailingPartialUtf8 (bytes, size);

        if (whole <= 0)
            continue;

        onChunk (juce::String::fromUTF8 (bytes, whole));
        carried.removeSection (0, (size_t) whole);
    }

    // Whatever is left is a character that never finished. Passing it on is the honest
    // end of the stream; holding it back would lose a byte the sender did write.
    if (carried.getSize() > 0)
        onChunk (juce::String::fromUTF8 (static_cast<const char*> (carried.getData()), (int) carried.getSize()));

    const juce::ScopedLock lock (activeLock);
    active = nullptr;

    return result;
}

void JuceHttpTransport::cancel()
{
    const juce::ScopedLock lock (activeLock);

    cancelled = true;

    if (active != nullptr)
        active->cancel();
}

void JuceHttpTransport::resume()
{
    const juce::ScopedLock lock (activeLock);
    cancelled = false;
}

} // namespace mops::ai
