#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace mops::ai
{

/**
    Server-sent events, which is how every streaming chat endpoint answers.

    The whole of the format that matters here: lines, frames separated by a blank line,
    and `data:` lines inside a frame joined with newlines. Anything else -- `event:`,
    `id:`, `retry:`, comments beginning with a colon -- is skipped, because no provider
    uses them for this and guessing at what they might mean would be worse than
    ignoring them.

    It is a class rather than a function for one reason: **a chunk off the socket does
    not respect frame boundaries.** A frame arriving in three reads, with the split
    inside the JSON, is the ordinary case and the bug every implementation of this has
    once. What has not been terminated stays in `buffer` until the rest of it arrives.
*/
class SseParser
{
public:
    using DataHandler = std::function<void (const juce::String&)>;

    /** Feeds bytes, calling back once per complete frame with its joined `data`. */
    void feed (const juce::String& bytes, const DataHandler& onData)
    {
        buffer += bytes;

        for (;;)
        {
            const auto lineEnd = buffer.indexOfChar ('\n');

            if (lineEnd < 0)
                return;

            const auto line = buffer.substring (0, lineEnd).trimCharactersAtEnd ("\r");
            buffer = buffer.substring (lineEnd + 1);

            if (line.isEmpty())
            {
                flush (onData);
                continue;
            }

            if (line.startsWithChar (':'))
                continue;

            if (line.startsWith ("data:"))
            {
                // One optional space after the colon belongs to the format, not to the
                // payload; anything beyond it is the sender's.
                auto value = line.fromFirstOccurrenceOf ("data:", false, false);

                if (value.startsWithChar (' '))
                    value = value.substring (1);

                if (data.isNotEmpty())
                    data += "\n";

                data += value;
                sawData = true;
            }
        }
    }

    /** For the end of the response: a sender that closes the connection without a final
        blank line has still said what it said. */
    void finish (const DataHandler& onData)
    {
        if (buffer.isNotEmpty())
        {
            feed ("\n", onData);
            buffer.clear();
        }

        flush (onData);
    }

private:
    void flush (const DataHandler& onData)
    {
        if (! sawData)
            return;

        const auto payload = data;
        data.clear();
        sawData = false;
        onData (payload);
    }

    juce::String buffer, data;
    bool sawData = false;
};

} // namespace mops::ai
