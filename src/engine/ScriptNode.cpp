#include "ScriptNode.h"
#include "NodeUtils.h"
#include "ScriptPrelude.h"

extern "C"
{
    #include "lua.h"
    #include "lauxlib.h"
    #include "lualib.h"
}

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <limits>
#include <memory>

namespace mops
{

const char* const defaultScriptSource =
    R"(-- Transposes what comes in, and adds a fifth on top for as long as you hold the key.

params.semis = Knob("Transpose").range(-24, 24).step(1).unit("st")
params.fifth = Toggle("Add fifth")

function on.note(n)
  n.pitch = n.pitch + params.semis

  if params.fifth then
    emit.note { pitch = n.pitch + fifth, vel = mp, dur = "gate" }
  end
end
)";

namespace
{

//==============================================================================
/** A tiny single-producer / single-consumer ring for console output. The audio
    thread writes, the UI thread drains. Full means the oldest messages are dropped,
    which is the right trade for debug output. */
class LogRing
{
public:
    static constexpr size_t numSlots = 32;
    static constexpr size_t slotSize = 200;

    void push (const char* text) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);
        const auto r = readIndex.load (std::memory_order_acquire);

        if (w - r >= numSlots)
            return;

        auto& slot = slots[w % numSlots];
        const auto length = std::min (std::strlen (text), slotSize - 1);
        std::memcpy (slot.data(), text, length);
        slot[length] = '\0';

        writeIndex.store (w + 1, std::memory_order_release);
    }

    bool pop (std::string& out)
    {
        const auto r = readIndex.load (std::memory_order_relaxed);

        if (r == writeIndex.load (std::memory_order_acquire))
            return false;

        out = slots[r % numSlots].data();
        readIndex.store (r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<std::array<char, slotSize>, numSlots> slots {};
    std::atomic<uint64_t> writeIndex { 0 };
    std::atomic<uint64_t> readIndex { 0 };
};

//==============================================================================
/** One line on its way into the ring, built where it will end up. Everything written
    is bounded by the slot, so a script that logs a table it did not look at first
    loses the tail of the line rather than costing the audio thread anything. */
class LogLine
{
public:
    void put (const char* text, size_t length) noexcept
    {
        const auto room = line.size() - 1 - used;
        const auto taken = std::min (length, room);

        std::memcpy (line.data() + used, text, taken);
        used += taken;
    }

    void put (const char* text) noexcept { put (text, std::strlen (text)); }

    bool full() const noexcept { return used + 1 >= line.size(); }

    const char* text() noexcept
    {
        line[used] = '\0';
        return line.data();
    }

private:
    std::array<char, LogRing::slotSize> line {};
    size_t used = 0;
};

/** How far into nested tables `log` goes, and how many named keys of one table it
    reads. Both are stops rather than opinions: past them the line says `...`, and the
    person asks for the part they meant. */
constexpr int maxLoggedDepth = 2;
constexpr size_t maxLoggedKeys = 16;

void writeLoggedValue (lua_State* L, int index, LogLine& out, int depth);

/** A table as what it holds. The list part in the order it is in, then the named keys
    in alphabetical order -- Lua seeds its string hashes per state, so its own iteration
    order is not the same twice, and a line that reads differently on the next run is
    not a line anyone can compare. */
void writeLoggedTable (lua_State* L, int index, LogLine& out, int depth)
{
    luaL_checkstack (L, 4, "log");

    const auto table = lua_absindex (L, index);
    auto written = false;

    const auto separate = [&out, &written]
    {
        if (written)
            out.put (", ");

        written = true;
    };

    out.put ("{");

    const auto listed = lua_rawlen (L, table);

    for (lua_Unsigned i = 1; i <= listed && ! out.full(); ++i)
    {
        separate();
        lua_rawgeti (L, table, static_cast<lua_Integer> (i));
        writeLoggedValue (L, -1, out, depth);
        lua_pop (L, 1);
    }

    // Collected in order as they are met, because they are not met in the order they
    // will be written, and the alphabetically last is what gets pushed off the end when
    // there is no more room -- which sixteen keys a line shows cannot depend on where
    // Lua happened to start walking either. Nothing here converts a key: lua_tostring
    // on one would rewrite it in the table, and lua_next would lose its place.
    std::array<const char*, maxLoggedKeys> keys {};
    size_t named = 0;
    auto elided = false;

    lua_pushnil (L);

    while (lua_next (L, table) != 0)
    {
        const auto key = lua_absindex (L, -2);
        const auto inList = lua_isinteger (L, key)
                            && lua_tointeger (L, key) >= 1
                            && static_cast<lua_Unsigned> (lua_tointeger (L, key)) <= listed;

        if (! inList)
        {
            if (lua_type (L, key) != LUA_TSTRING)
            {
                elided = true;
            }
            else
            {
                const auto* text = lua_tostring (L, key);

                if (named < keys.size())
                {
                    ++named;
                }
                else
                {
                    elided = true;

                    if (std::strcmp (keys[named - 1], text) < 0)
                    {
                        lua_pop (L, 1);
                        continue;   // it sorts past everything there is room for
                    }
                }

                auto at = named - 1;

                for (; at > 0 && std::strcmp (keys[at - 1], text) > 0; --at)
                    keys[at] = keys[at - 1];

                keys[at] = text;
            }
        }

        lua_pop (L, 1);

        // Walking the rest of a table the line has no room for is work on the audio
        // thread that nobody will read.
        if (out.full())
        {
            lua_pop (L, 1);   // the key the next turn would have started from
            break;
        }
    }

    for (size_t i = 0; i < named && ! out.full(); ++i)
    {
        separate();
        out.put (keys[i]);
        out.put ("=");

        lua_pushstring (L, keys[i]);
        lua_rawget (L, table);
        writeLoggedValue (L, -1, out, depth);
        lua_pop (L, 1);
    }

    if (elided)
    {
        separate();
        out.put ("...");
    }

    out.put ("}");
}

/** One argument of a log line. A value that can say what it is says it -- a scale, an
    event -- and a plain table is shown as what it holds, because `table: 0x55f7…` has
    never answered anybody's question. */
void writeLoggedValue (lua_State* L, int index, LogLine& out, int depth)
{
    const auto value = lua_absindex (L, index);

    // Quoted inside a table and bare outside it: `log("done")` is a message, while a
    // string among the values of a table is one of them, and has to be told from a
    // number that reads the same.
    if (depth > 0 && lua_type (L, value) == LUA_TSTRING)
    {
        size_t length = 0;
        const auto* text = lua_tolstring (L, value, &length);

        out.put ("\"");
        out.put (text, length);
        out.put ("\"");
        return;
    }

    if (lua_type (L, value) == LUA_TTABLE)
    {
        if (luaL_getmetafield (L, value, "__tostring") != LUA_TNIL)
        {
            lua_pop (L, 1);   // luaL_tolstring below is what calls it; this was the asking
        }
        else if (depth >= maxLoggedDepth)
        {
            out.put ("{...}");
            return;
        }
        else
        {
            writeLoggedTable (L, value, out, depth + 1);
            return;
        }
    }

    size_t length = 0;
    const auto* text = luaL_tolstring (L, value, &length);
    out.put (text, length);
    lua_pop (L, 1);
}

//==============================================================================
/** Everything the script's heap is allowed to do, in one place.

    Lua takes its allocator as a parameter of lua_newstate, which is what makes a hard
    memory ceiling a property of the state rather than a bolt-on. `grown` records how
    much the script asked for since the last block so the collector can be dosed to
    match -- see stepCollector(). */
struct Heap
{
    size_t inUse = 0;
    size_t limit = 0;   ///< 0 until the sandbox is built, meaning "no ceiling yet"
    size_t grown = 0;

    static void* allocate (void* opaque, void* ptr, size_t osize, size_t nsize)
    {
        auto& heap = *static_cast<Heap*> (opaque);

        // Lua passes the *kind* of object in osize when ptr is null, not a size.
        const auto oldSize = ptr != nullptr ? osize : 0;

        if (nsize == 0)
        {
            std::free (ptr);
            heap.inUse -= oldSize;
            return nullptr;
        }

        if (nsize > oldSize)
        {
            const auto extra = nsize - oldSize;

            if (heap.limit != 0 && heap.inUse + extra > heap.limit)
                return nullptr;

            heap.grown += extra;
        }

        auto* fresh = std::realloc (ptr, nsize);

        if (fresh == nullptr)
            return nullptr;

        heap.inUse = heap.inUse - oldSize + nsize;
        return fresh;
    }
};

/** A ceiling for the state a syntax check parses in. Parsing costs a fraction of what
    running the script does, but the check runs on somebody's typing, so the machinery
    that bounds a node's heap bounds this too rather than being skipped for being the
    short-lived case. */
constexpr size_t syntaxCheckMemoryBudget = 4 * 1024 * 1024;

//==============================================================================
// Pitch names. Middle C is C3 = 60 -- the Steinberg convention, since mops is built
// against Cubase. That puts note 0 at C-2 and note 127 at G8.

constexpr int semitoneOfLetter[7] = { 9, 11, 0, 2, 4, 5, 7 };  // A B C D E F G

/** Accepts "C3", "C#3", "Db3", "C-1". Names are the one form written in quotes,
    because `C#3` and `C-1` are not legal Lua identifiers. */
bool parseNoteName (const char* text, int& result) noexcept
{
    if (text == nullptr || *text == '\0')
        return false;

    const auto letter = static_cast<char> (*text >= 'a' && *text <= 'z' ? *text - 32 : *text);

    if (letter < 'A' || letter > 'G')
        return false;

    auto semitone = semitoneOfLetter[letter - 'A'];
    ++text;

    for (; *text == '#' || *text == 'b'; ++text)
        semitone += *text == '#' ? 1 : -1;

    bool negative = false;

    if (*text == '-')
    {
        negative = true;
        ++text;
    }

    if (*text < '0' || *text > '9')
        return false;

    int octave = 0;

    for (; *text >= '0' && *text <= '9'; ++text)
        octave = octave * 10 + (*text - '0');

    if (*text != '\0')
        return false;

    const auto number = ((negative ? -octave : octave) + 2) * 12 + semitone;

    if (number < 0 || number > 127)
        return false;

    result = number;
    return true;
}

/** Exact comparison, said out loud.

    -Wfloat-equal is right about `==` on doubles nearly everywhere and wrong about the
    two places below, where the question is whether a number is exactly the one it
    would be -- a step that lands on whole numbers, a parameter that has not moved --
    rather than whether it is close to it. Saying so here beats turning the warning off
    for the engine. */
constexpr bool isExactly (double a, double b) noexcept
{
   #if defined (__GNUC__) || defined (__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wfloat-equal"
   #endif

    return a == b;

   #if defined (__GNUC__) || defined (__clang__)
    #pragma GCC diagnostic pop
   #endif
}

/** A number for an error message.

    lua_pushfstring -- which is what luaL_error formats through -- knows `%f` and not
    `%.2f` or `%g`, and answers anything else with "invalid option" in place of the
    message that was meant. Numbers are turned into text here instead.

    Trivially destructible on purpose: an error longjmps out of every scope between
    here and the pcall, so nothing that needs unwinding may live on this path. */
struct NumberText
{
    explicit NumberText (double value) noexcept
    {
        std::snprintf (text.data(), text.size(), "%.4g", value);
    }

    const char* get() const noexcept { return text.data(); }

    std::array<char, 24> text {};
};

void formatNoteName (int number, char* out, size_t size) noexcept
{
    static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F",
                                           "F#", "G", "G#", "A", "A#", "B" };
    const auto clamped = number < 0 ? 0 : (number > 127 ? 127 : number);
    std::snprintf (out, size, "%s%d", names[clamped % 12], clamped / 12 - 2);
}

//==============================================================================
//==============================================================================
/** Which callback an event belongs to, and which set of field names it wears while
    it is being handled. The two are not always the same: an event with no handler of
    its own goes to on.other, and there it wears the raw form. */
enum class EventKind { note, release, cc, bend, touch, program, other };

const char* callbackName (EventKind kind) noexcept
{
    switch (kind)
    {
        case EventKind::note:    return "note";
        case EventKind::release: return "release";
        case EventKind::cc:      return "cc";
        case EventKind::bend:    return "bend";
        case EventKind::touch:   return "touch";
        case EventKind::program: return "program";
        case EventKind::other:   break;
    }

    return "other";
}

EventKind classify (const MidiEvent& e) noexcept
{
    if (e.isNoteOff())
        return EventKind::release;

    // Written out rather than left to a default, so adding a MIDI type is a compile
    // warning here instead of a silent trip to on.other.
    switch (e.type())
    {
        case MidiType::noteOn:          return EventKind::note;
        case MidiType::noteOff:         return EventKind::release;
        case MidiType::controlChange:   return EventKind::cc;
        case MidiType::pitchBend:       return EventKind::bend;
        case MidiType::channelPressure: return EventKind::touch;
        case MidiType::polyPressure:    return EventKind::touch;
        case MidiType::programChange:   return EventKind::program;
    }

    return EventKind::other;
}

/** The event a handler is holding. One of these per node, reused: a handler that runs
    per event must not allocate, and the field names it sees are the same ones the
    matching emitter takes. */
struct ScriptEvent
{
    MidiEvent event {};
    EventKind kind = EventKind::other;
    int port = 0;              ///< the output it leaves by; its note-off follows it
    int originalChannel = 1;   ///< what on.release is keyed by: the incoming note
    int originalNote = 0;
    double held = 0.0;         ///< beats, for on.release
    bool down = true;
    bool routingReadOnly = false;

    /** Set at the first rest. From there the event has left, so what the line is
        holding is a private snapshot -- read-only, except that `down` stays live. */
    bool committed = false;
};

/** What emit.* was asked for. */
enum class EmitKind { note, noteOn, noteOff, cc, bend, touch, program };

const char* emitterName (EmitKind kind) noexcept
{
    switch (kind)
    {
        case EmitKind::note:    return "emit.note";
        case EmitKind::noteOn:  return "emit.note_on";
        case EmitKind::noteOff: return "emit.note_off";
        case EmitKind::cc:      return "emit.cc";
        case EmitKind::bend:    return "emit.bend";
        case EmitKind::touch:   return "emit.touch";
        case EmitKind::program: break;
    }

    return "emit.program";
}

/** The keys each emitter takes, terminated by nullptr. Anything else in the table is
    an error: `velocity` instead of `vel` is a typo every time. */
const char* const* emitKeys (EmitKind kind) noexcept
{
    static const char* const note[]    = { "pitch", "vel", "dur", "at", "chan", "port", "tag", nullptr };
    static const char* const noteOn[]  = { "pitch", "vel", "at", "chan", "port", nullptr };
    static const char* const cc[]      = { "number", "value", "at", "chan", "port", nullptr };
    static const char* const bend[]    = { "value", "at", "chan", "port", nullptr };
    static const char* const touch[]   = { "value", "pitch", "at", "chan", "port", nullptr };
    static const char* const program[] = { "number", "at", "chan", "port", nullptr };

    switch (kind)
    {
        case EmitKind::note:    return note;
        case EmitKind::noteOn:
        case EmitKind::noteOff: return noteOn;
        case EmitKind::cc:      return cc;
        case EmitKind::bend:    return bend;
        case EmitKind::touch:   return touch;
        case EmitKind::program: break;
    }

    return program;
}

/** Why a generated note ended. Only the ends the music has a reason for are in here: a
    reset or a failure is the node being let go of, not a note finishing, and on.note_end
    does not fire for those. */
enum class NoteEnd { duration, gate, off };

const char* noteEndName (NoteEnd why) noexcept
{
    switch (why)
    {
        case NoteEnd::duration: return "dur";
        case NoteEnd::gate:     return "gate";
        case NoteEnd::off:      break;
    }

    return "off";
}

//==============================================================================
/**
    Runs a user Lua function over every event passing through.

    Threading: the script is compiled on the message thread when the node is built,
    and only ever executed on the audio thread. Three guard rails keep a bad script
    from taking the audio thread down with it -- a memory ceiling enforced by the
    state's own allocator, an instruction budget per block enforced through a count
    hook, and a collector that is stopped and then stepped by hand, so collection is
    paced by what the script allocates rather than by when the runtime feels like it.
    (Lua still runs an emergency collection if the ceiling is reached, but a script
    that gets there is on its way to being switched off.) The first time a script
    throws or runs over budget the node falls back to passing events through untouched
    and reports the error to the UI; fixing the code rebuilds the node.

    Lua is compiled as C, so it reports errors by longjmp. Every call the audio thread
    makes into it therefore goes through lua_pcall: an out-of-memory error while
    building an event table is an ordinary outcome here, not a crash.

    The same class runs both kinds of script there are. A script the patch carries is
    edited in the node and its code is a parameter; a script the library owns arrives
    as `librarySource` and has no code parameter at all, which is what makes a built-in
    node not editable. Everything else about them is identical.

    Known limitation: the script's heap still comes from malloc, so this is not yet
    strictly realtime-safe. Handing Heap::allocate a pool is the single place that
    would need to change.
*/
class ScriptNode final : public Node, public ScriptDiagnostics
{
public:
    explicit ScriptNode (const NodeConfig& config, const std::string* librarySource = nullptr)
        : fromLibrary (librarySource != nullptr)
    {
        state = lua_newstate (&Heap::allocate, &heap);

        if (state == nullptr)
        {
            compileError = "could not create the Lua state";
            return;
        }

        *static_cast<ScriptNode**> (lua_getextraspace (state)) = this;

        // Seeded from the node's identity, so a rendered track sounds the same twice.
        constexpr uint64_t offsetBasis = 0xcbf29ce484222325;
        constexpr uint64_t prime = 0x100000001b3;

        uint64_t seed = offsetBasis;

        for (const auto c : config.id)
            seed = (seed ^ static_cast<uint64_t> (c)) * prime;

        rng.reseed (seed);

        // A script the patch carries is a parameter like any other as far as the
        // document and the inspector are concerned, and it is there whether or not the
        // script compiles. A script the library owns is not the patch's to change.
        if (librarySource == nullptr)
        {
            ParamDescriptor code;
            code.id = "code";
            code.name = "Script";
            code.type = ParamType::code;
            code.defaultText = defaultScriptSource;
            declaredParams.push_back (std::move (code));
        }

        buildSandbox();

        if (! runPrelude())
            return;

        transportIndex = lua_gettop (state) + 1;
        lua_getglobal (state, "transport");

        buildVocabulary();

        // The ceiling is the sandbox's own footprint plus a budget for the script, so
        // that what the runtime costs is not silently deducted from what the user gets.
        heap.limit = heap.inUse + scriptMemoryBudget;

        const auto source = librarySource != nullptr ? *librarySource
                                                     : config.text ("code", defaultScriptSource);

        // The hook goes on before the top level runs, not after it. Building the node is
        // how anything finds out what a script declares, so the line below *executes* what
        // the person -- or the assistant -- just wrote, and it does it on the message
        // thread: from the editor applying a patch, from a rescan of the library, from
        // `check_script`. A loop out there is not a dropped block, it is the host's window
        // never coming back, and until this hook is installed there is nothing to end one.
        // A loop that allocates hits the memory ceiling above; `while true do end`
        // allocates nothing and would spin for as long as the machine is on.
        interruptBudget = maxHookCallsAtLoad;
        lua_sethook (state, &ScriptNode::countHook, LUA_MASKCOUNT, instructionsPerHook);

        if (luaL_loadbuffer (state, source.c_str(), source.size(), "=script") != LUA_OK
            || lua_pcall (state, 0, 0, tracebackIndex) != LUA_OK)
        {
            compileError = takeErrorText();
            return;
        }

        // What the top level spent is not deducted from what the rest of building the node
        // gets: the budget bounds one run, and this is the next one.
        interruptBudget = maxHookCallsAtLoad;

        if (! harvestDescription() || ! harvestParameters (config)
            || ! buildSignalTables() || ! harvestParts()
            || ! checkParameterNames (handlersIndex, "on.")
            || ! checkParameterNames (partsIndex, "part.")
            || ! checkParameterNames (bodiesIndex, "")
            || ! defineEntryPoint()
            || ! buildLinePool())
            return;

        // From here the collector only runs when we ask it to, in doses (see process()).
        lua_gc (state, LUA_GCSTOP);

        scriptReady = true;
    }

    ~ScriptNode() override
    {
        if (state != nullptr)
            lua_close (state);
    }

    static int luaBuildWiredTables (lua_State* L)
    {
        const auto* naming = static_cast<const std::vector<NodeInGraph>*> (lua_touserdata (L, 1));
        const auto count = static_cast<int> (naming->size());

        lua_createtable (L, count, 0);

        for (size_t i = 0; i < naming->size(); ++i)
        {
            lua_pushstring (L, (*naming)[i].name.c_str());
            lua_rawseti (L, -2, static_cast<lua_Integer> (i) + 1);
        }

        // One list of outlet names per node, so telling a script what a signal was called
        // is two indexed reads and no string built while the music is playing.
        lua_createtable (L, count, 0);

        for (size_t i = 0; i < naming->size(); ++i)
        {
            lua_createtable (L, static_cast<int> ((*naming)[i].outlets.size()), 0);

            for (size_t j = 0; j < (*naming)[i].outlets.size(); ++j)
            {
                lua_pushstring (L, (*naming)[i].outlets[j].c_str());
                lua_rawseti (L, -2, static_cast<lua_Integer> (j) + 1);
            }

            lua_rawseti (L, -2, static_cast<lua_Integer> (i) + 1);
        }

        return 2;
    }

    /** Message thread, after the graph is wired. Only a node with an inlet needs this,
        and only once: the names go into a Lua array, so telling a script who sent a
        signal is an indexed read rather than a string being built per signal. */
    void graphWired (const std::vector<NodeInGraph>& naming) override
    {
        if (state == nullptr || ! scriptReady || description.inlets.empty())
            return;

        // Protected: the script's heap limit is already active, so a top level that used
        // almost all of its budget must fail cleanly rather than aborting inside Lua.
        lua_pushcfunction (state, &ScriptNode::luaBuildWiredTables);
        lua_pushlightuserdata (state, const_cast<std::vector<NodeInGraph>*> (&naming));

        if (lua_pcall (state, 1, 2, 0) != LUA_OK)
        {
            compileError = takeErrorText();
            scriptReady = false;
            return;
        }

        lua_replace (state, senderOutletsIndex);
        lua_replace (state, senderNamesIndex);
    }

    //==============================================================================
    void prepare (const PrepareInfo& info) override
    {
        sampleRate = info.sampleRate;
        samplesPerBeat = sampleRate * 0.5;   // 120 bpm, until a block says otherwise
        tempoKnown = true;                   // an assumed tempo is still one to convert with
    }

    /** For a script the patch carries: always its own list, even when it declared
        nothing and it is the body alone. A node that answered null there would simply
        be absent from what the editor is told, and absent reads as unchanged -- so the
        controls of whatever the script used to declare would stay on screen after they
        were deleted from it.

        A library script answers null: its controls are its node type's, the catalogue
        has already published them, and nothing about this instance can differ. */
    const std::vector<ParamDescriptor>* declaredParameters() const override
    {
        return fromLibrary || declaredParams.empty() ? nullptr : &declaredParams;
    }

    /** For a script the patch carries: what it said it is. The name is what the canvas
        writes on the node -- worth more in a patch than in the library, where three Script
        nodes look alike and only their names say which is which -- and the ports are what
        the canvas draws and what the graph gives it buffers for.

        A library script answers null: what it is, is its node type, and that is published
        already. So does a script that did not compile, whatever it may have said before it
        failed -- it cannot testify, and its type's answer is the one every cable in the
        patch was drawn against. */
    const NodeDeclaration* declaredNode() const override
    {
        return fromLibrary || ! scriptReady ? nullptr : &selfDeclaration;
    }

    /** The node type this script describes. Valid as soon as the node is built, which
        is what lets a registry ask a script what it is by building one. */
    ScriptInterface getInterface() const
    {
        auto result = description;
        result.parameters = declaredParams;
        result.error = getErrorMessage();
        return result;
    }

    void reset() override
    {
        // A failed script stays failed until the node is rebuilt: the user has to see
        // and fix the error rather than have it silently retried every block. What does
        // have to go is anything the script is holding down -- released at the top of
        // the next block, because reset() has nowhere to emit to.
        resetRequested = true;
    }

    void process (const ProcessContext& ctx, NodeIO& io) override
    {
        auto& out = io.out (0);
        const auto& in = gatherInput (io);

        if (! scriptReady || runtimeFailed.load (std::memory_order_relaxed))
        {
            releaseEverythingAfterFailure (io, ctx);
            out.append (in);
            return;
        }

        interruptBudget = maxHookCallsPerBlock;
        endedCount = endedDrained = 0;
        currentIo = &io;
        samplesPerBeat = ctx.samplesPerBeat();
        blockSamples = ctx.numSamples;
        playingNow = ctx.transport.isPlaying;

        updateGlobals (ctx);
        gatherSignals (io);

        runParamCallbacks();
        runTransportCallbacks (ctx);
        runBlockCallback();

        // The signals, the events, the lines waking and the ramps stepping in this block
        // are one stream in time. Where two land together the order is signal, event,
        // line, ramp: a signal says what the next thing means, and an event landing on a
        // grid point is there for the grid loop that plays it -- an arpeggiator has to
        // see the chord that was pressed at the top of the block before the step that
        // plays it. A ramp step comes last because it is the continuation of a decision
        // already taken, which also means a handler replacing a ramp on the same sample
        // replaces it before the old one gets another value out.
        size_t nextEvent = 0;
        size_t nextSignal = 0;
        auto resumes = 0;
        auto rampsStepped = 0;

        constexpr auto never = std::numeric_limits<int32_t>::max();

        while (true)
        {
            if (runtimeFailed.load (std::memory_order_relaxed))
            {
                // Whatever is left is not this script's any more, but it is still the
                // patch's: MIDI carries on through a node that has stopped working.
                while (nextEvent < in.size())
                    out.add (in[nextEvent++]);

                break;
            }

            // A line that wakes may wake others, so the pool is asked again each time
            // round rather than gathered up front the way the events were. The same goes
            // for ramps, which anything running here may start, replace or stop.
            auto* const due = resumes < maxLineResumesPerBlock ? dueLine() : nullptr;
            auto* const moving = rampsStepped < maxRampStepsPerBlock ? dueRamp() : nullptr;

            const auto signalAt = nextSignal < mergedSignals.size() ? mergedSignals[nextSignal].sampleOffset : never;
            const auto eventAt  = nextEvent < in.size() ? in[nextEvent].sampleOffset : never;
            const auto lineAt   = due != nullptr ? wakeOffset (*due) : never;
            const auto rampAt   = moving != nullptr ? rampOffset (*moving) : never;

            if (signalAt == never && eventAt == never && lineAt == never && rampAt == never)
                break;

            if (signalAt <= eventAt && signalAt <= lineAt && signalAt <= rampAt)
            {
                fireSignal (mergedSignals[nextSignal++]);
                continue;
            }

            if (eventAt <= lineAt && eventAt <= rampAt)
            {
                const auto& event = in[nextEvent++];

                lua_pushvalue (state, entryIndex);
                lua_pushlightuserdata (state, const_cast<MidiEvent*> (&event));

                if (lua_pcall (state, 1, 0, tracebackIndex) != LUA_OK)
                {
                    reportRuntimeFailure();
                    lua_pop (state, 1);
                    out.add (event);
                }

                continue;
            }

            if (lineAt <= rampAt)
            {
                ++resumes;
                resumeDueLine (*due);
                continue;
            }

            ++rampsStepped;
            stepRamp (*moving, rampAt);
        }

        endHandling();

        // After the block's events, and before the schedule is moved on: what a note-end
        // handler emits is parked by the same rule as anything else emitted during the
        // block. Its position is the note's end, not the top of the block.
        releaseDueNotes (ctx.numSamples);
        releaseScheduled (ctx.numSamples);
        releaseScheduledSignals (ctx.numSamples);
        runningBeat += samplesPerBeat > 0.0 ? ctx.numSamples / samplesPerBeat : 0.0;

        currentIo = nullptr;
        stepCollector();
    }

    /** Several inputs are one stream in time: a script sees what arrived, in the order
        it arrived, whichever cable brought it. One input is the common case and is
        handed through untouched rather than copied. */
    const EventBuffer& gatherInput (NodeIO& io)
    {
        if (io.getNumInputs() <= 1)
            return io.in (0);

        mergedInput.clear();

        for (size_t port = 0; port < io.getNumInputs(); ++port)
            mergedInput.append (io.in (port));

        mergedInput.sortByTime();

        if (mergedInput.didOverflow())
            warnCounted ("more events arrived at once than the node can take in");

        return mergedInput;
    }

    //==============================================================================
    /** A node that has failed passes events through from here on, which is the right
        answer for what comes next and no answer at all for what the script was already
        holding. Everything it owes is let go once, on the first block after the
        failure, rather than sounding until the graph is rebuilt. */
    void releaseEverythingAfterFailure (NodeIO& io, const ProcessContext& ctx)
    {
        if (failureHandled || ! scriptReady)
            return;

        failureHandled = true;

        currentIo = &io;
        blockSamples = ctx.numSamples;

        killAllLines();
        dropScheduled();
        dropRamps();
        flushOwedNotes();
        endedCount = endedDrained = 0;

        currentIo = nullptr;
    }

    std::string getErrorMessage() const override
    {
        if (! compileError.empty())
            return compileError;

        if (runtimeFailed.load (std::memory_order_acquire))
            return runtimeError.data();

        return {};
    }

    std::vector<std::string> takeLogMessages() override
    {
        std::vector<std::string> messages;
        std::string message;

        while (log.pop (message))
            messages.push_back (message);

        return messages;
    }

private:
    //==============================================================================
    static constexpr size_t scriptMemoryBudget = 4 * 1024 * 1024;
    static constexpr int instructionsPerHook = 16384;
    static constexpr int maxHookCallsPerBlock = 64;  // roughly a million instructions

    /** And what the top level gets, once, while the node is being built. Larger by a lot
        than a block's, because this one is not in the way of the music and a script is
        allowed to work something out before it starts -- and still small enough that the
        window it freezes comes back in a fraction of a second rather than never. Some
        sixteen million instructions: a thousand times what any top level here spends. */
    static constexpr int maxHookCallsAtLoad = 1024;

    /** How far ahead an event may be scheduled. Beyond this something has gone wrong
        with the arithmetic, and an error says so rather than a note arriving in a
        minute's time. */
    static constexpr double maxLookaheadBeats = 32.0;

    /** Events the script has scheduled past the end of this block. The graph runner
        can park these too, and did -- but it parks them where a reset cannot reach,
        so stopping the transport released a note whose note-on then arrived four
        beats later with nothing to end it. The node holds its own schedule instead,
        which is the only way "a generated note cannot hang" can actually be true. */
    static constexpr size_t maxScheduledEvents = 512;

    /** Signals the script has scheduled past the end of this block. The graph runner parks
        these too, in `outletPending` -- and parks them where a reset cannot reach, which is
        the same trap `maxScheduledEvents` above was made to climb out of. A signal fired
        into the next thing the patch does, four beats after the transport stopped, is the
        signal version of the note that arrived with nothing to end it. */
    static constexpr size_t maxScheduledSignals = 128;

    struct ScheduledSignal
    {
        SignalEvent signal {};
        int32_t samplesLeft = 0;
        bool active = false;
    };

    struct Scheduled
    {
        MidiEvent event {};
        int32_t samplesLeft = 0;
        int port = 0;

        /** True when this is the event being handled, pushed into the future with
            `at`, rather than one the script emitted. Only the first kind belongs to
            the note-off that is on its way -- see cancelParkedNoteOn(). */
        bool routed = false;
        bool active = false;

        /** Which emitted note this note-on is the beginning of, matching the `serial`
            of the OwedNote that owes its end. Zero for everything else: only a note-on
            the script emitted is ever looked up this way. */
        uint32_t serial = 0;
    };

    /** Notes the script still owes a note-off for. Bounded, because the alternative to
        a ceiling here is a script quietly holding a thousand notes down -- but high
        enough for what an ordinary patch asks: the delay repeats a held chord sixteen
        times, and every repeat is a note the engine owes an ending. */
    static constexpr size_t maxOwedNotes = 256;

    /** Note ends waiting for on.note_end in one block. This is also what bounds the
        recursion, and it is the only thing that needs to: the drain walks the queue while
        handlers append to its tail, so a ceiling on the queue is a ceiling on the chain. */
    static constexpr size_t maxEndedNotes = 64;

    /** Ports on one side of a node. A number, rather than no limit at all, because the
        canvas has to draw them and a script asking for two hundred has miscounted. */
    static constexpr size_t maxPorts = 8;

    /** How many lines a node may have at once. A bound rather than a soft warning,
        because lines may start lines and that is how anything fractal gets written. */
    static constexpr size_t maxLines = 32;

    /** A line that burns the whole block budget without resting, this many blocks
        running, is starving the others rather than merely being slow. */
    static constexpr int starvationBlocks = 4;

    static constexpr int maxLineResumesPerBlock = 256;

    /** The longest a line may rest. Beyond this the arithmetic is wrong rather than
        the phrase being long. */
    static constexpr double maxRestBeats = 512.0;

    /**
        One musical line: a coroutine, its own copy of the event that started it, and
        when it wants to be woken.

        Every handler runs as one. A handler that never rests returns immediately and
        its thread goes straight back to the pool; a handler that rests keeps its
        thread and becomes a suspended line. Benchmarked as cheaper than the
        lua_pcall trampoline it replaced.
    */
    struct Line
    {
        lua_State* co = nullptr;
        ScriptEvent* event = nullptr;

        bool inUse = false;
        bool suspended = false;

        /** Stopped while it was the line doing the stopping. Its thread is still
            running, so the slot cannot go back to the pool until it lets go. */
        bool stopping = false;

        int starvedBlocks = 0;

        /** When to wake, on the node's own beat clock. In beats rather than in
            samples, because a rest is a note value: if the tempo moves during a long
            one, the rest has to move with it. */
        double wakeBeat = 0.0;

        /** Where the line is in the music, advanced only by its rests. A wake-up
            rounds to a sample and a rest measured from *that* would lose a fraction
            every time -- a few samples over a few bars, which is enough to move a
            note across a bar line. Rests are measured from here instead. */
        double positionBeat = 0.0;

        /** Whether the last yield was a rest rather than the budget running out. A
            rest is resumed with the position it woke at, which is what `every` builds
            its step out of; the budget's yield comes from a hook and takes none. */
        bool yieldedOnRest = false;

        std::array<char, 24> name {};   ///< empty for a gesture, set for a part

        /** The incoming event this line is handling, until a rest commits it or the
            handler returns. What the engine still owes it lives here rather than on
            the event, because by then the event may be a snapshot inside the line. */
        bool hasPending = false;
        EventKind kind = EventKind::other;
        int originalChannel = 1;
        int originalNote = 0;
        bool isRelease = false;
        bool routeLetThrough = false;

        int32_t baseOffset = 0;
        int baseChannel = 1;
        int triggerChannel = 0;
        int triggerNote = 0;
    };

    enum class YieldReason { rest, budget };

    //==============================================================================
    /** How many targets one node may be moving at once. Sixteen destinations from one
        script is already more than a patch has reason for; the ceiling is here so that
        asking for a seventeenth has a sentence rather than a symptom. */
    static constexpr size_t maxRamps = 16;

    /** A ramp is this many steps, and they never fall closer together than this.

        128 because that is everything a seven-bit controller can say -- one step per
        value it can reach, and no more. Five milliseconds because a ramp shorter than
        640 ms would otherwise ask for more messages than a wire wants; at the floor a
        sweep sends 200 a second, which is finer than any automation lane and coarse
        enough not to flood. Between them they decide what nobody should have to type:
        a 0..10 sweep over four bars sends eleven messages, not 128. */
    static constexpr int rampSteps = 128;
    static constexpr double minRampStepMs = 5.0;

    /** As maxLineResumesPerBlock is to lines. A block cannot be spent stepping ramps. */
    static constexpr int maxRampStepsPerBlock = 256;

    /** The longest a ramp may take, for the same reason a rest has one: beyond this the
        arithmetic is wrong rather than the gesture being long. */
    static constexpr double maxRampBeats = maxRestBeats;

    enum class RampKind : uint8_t { cc, bend, touch, signal };

    /** Four named shapes and the escape hatch. The names are the half a macro mapping
        will be able to share when curves land there -- JSON cannot hold a function --
        which is the argument for having named ones at all. */
    enum class Curve : uint8_t { linear, easeIn, easeOut, ease, custom };

    /**
        One controller travelling from somewhere to somewhere over a stated time.

        Not a line: a ramp has no control flow, only a position, so it costs no pool slot
        and needs no coroutine. The engine owns the trajectory for the same reason it owns
        a note's ending -- so that the destination is reached exactly, and so that a
        second ramp on the same target can replace this one rather than fight it. A
        script cannot recall an event it has emitted, which is why this cannot be sugar
        over a line that rests.

        The slot outlives the ramp. What it last sent stays behind, because that is what
        the next ramp on the same target starts from.
    */
    struct Ramp
    {
        RampKind kind = RampKind::cc;

        /** The controller number, or the pitch of a poly aftertouch; -1 on a touch ramp
            means channel pressure. Unused by bend and signal. */
        int number = 0;
        int channel = 1;
        int port = 0;
        uint8_t outlet = 0;

        bool moving = false;    ///< still stepping
        bool used = false;      ///< holds a target, and what was last sent to it

        double from = 0.0;
        double to = 0.0;
        double startBeat = 0.0;
        double overBeats = 0.0;

        int steps = 1;
        int nextStep = 1;       ///< 1..steps; the last one lands exactly on `to`

        Curve curve = Curve::linear;

        /** What the target was last told, already quantised. Both halves of "send
            nothing twice" and "start from where you left it". */
        double lastValue = 0.0;
        bool everSent = false;

        bool matches (RampKind k, int n, int chan, int p, uint8_t out) const noexcept
        {
            return used && kind == k && number == n && channel == chan
                && port == p && outlet == out;
        }
    };

    /** How often warnCounted repeats a message that keeps recurring. */
    static constexpr double countedReportBeats = 8.0;

    struct CountedWarning
    {
        const char* message = nullptr;
        uint32_t recurrences = 0;
        double reportedAt = 0.0;
    };

    static constexpr int tracebackIndex = 1;   ///< the one stack slot at a fixed place

    /** Inside the trampoline the outer stack is out of reach -- a C function called
        through lua_pcall gets a frame of its own -- so the handler table travels as
        an upvalue. */
    static constexpr int handlersUpvalue = 1;

    /** As long as a line's name, because it is the same kind of thing: what the script
        calls one of its own doings, so that it can talk about it later. */
    static constexpr size_t maxTagLength = 24;

    using Tag = std::array<char, maxTagLength>;

    /** A note the script emitted and the engine owns the end of. `samplesLeft` counts
        down per block; -1 means the note is tied to the note being handled when it was
        emitted ("gate") and ends when that note does. An empty `tag` is the common case
        and calls nothing when the note ends. */
    struct OwedNote
    {
        bool active = false;
        int channel = 1;
        int note = 0;
        int port = 0;
        int32_t samplesLeft = 0;
        int triggerChannel = 0;
        int triggerNote = 0;

        /** When its note-on sounds, in the frame of the current block, so it counts down
            with the block the way `samplesLeft` does. Zero or less means it already has.
            A note emitted with `at` is parked, and until it comes out the note has not
            begun -- which is what tells emit.note_off whether there is an end to
            announce. It stops counting once it is past, so a note held for hours does
            not walk off the bottom of the type. */
        int32_t startsIn = 0;

        /** Which note this is, told apart from every other one the script emits. Pitch
            and channel cannot do it: an echo is a second note at the pitch the first is
            still holding, and matching on those alone let the first note's note-off
            cancel the echo's parked note-on -- see cancelParkedNoteOn(). */
        uint32_t serial = 0;

        Tag tag {};
    };

    /** A tagged note that has ended and whose on.note_end has not run yet.

        Recorded rather than dispatched, because the three places a note ends are all
        awkward ones to call Lua from: releaseDueNotes is iterating the array a handler
        would emit into, releaseGatedNotes runs inside the dispatch of a note-off, and
        emit.note_off runs inside whatever line called it. Draining them at one point in
        the block makes it one rule instead of three. */
    struct EndedNote
    {
        Tag tag {};
        int channel = 1;
        int note = 0;
        int port = 0;
        int32_t offset = 0;
        NoteEnd why = NoteEnd::duration;
    };

    static ScriptNode* fromState (lua_State* L) noexcept
    {
        return *static_cast<ScriptNode**> (lua_getextraspace (L));
    }

    //==============================================================================
    /** Opens the libraries a script may use and installs the globals it talks to.
        The libraries that would reach the file system or load native code are not
        compiled into the binary at all -- see cmake/Lua.cmake. */
    void buildSandbox()
    {
        lua_pushcfunction (state, &ScriptNode::luaTraceback);   // stays at tracebackIndex

        const luaL_Reg libraries[] = {
            { LUA_GNAME,      luaopen_base },
            { LUA_COLIBNAME,  luaopen_coroutine },
            { LUA_TABLIBNAME, luaopen_table },
            { LUA_STRLIBNAME, luaopen_string },
            { LUA_MATHLIBNAME, luaopen_math },
            { LUA_UTF8LIBNAME, luaopen_utf8 },
        };

        for (const auto& library : libraries)
        {
            luaL_requiref (state, library.name, library.func, 1);
            lua_pop (state, 1);
        }

        // What is left of the base library that has no business on the audio thread:
        // loading more code, deciding for itself when to collect garbage, or writing to
        // stdio behind the plugin's console.
        for (const char* name : { "load", "loadstring", "dofile", "loadfile", "collectgarbage", "warn" })
        {
            lua_pushnil (state);
            lua_setglobal (state, name);
        }

        // `print` is the first thing someone who knows Lua reaches for, so fail loudly
        // with the name mops actually uses instead of an unhelpful nil-call error.
        lua_pushcfunction (state, &ScriptNode::luaPrintForbidden);
        lua_setglobal (state, "print");

        // Remove Lua's OS-seeded RNG too: scripts use the engine's deterministic `random`.
        lua_getglobal (state, LUA_MATHLIBNAME);

        if (lua_istable (state, -1))
        {
            lua_pushnil (state);
            lua_setfield (state, -2, "random");
            lua_pushnil (state);
            lua_setfield (state, -2, "randomseed");
        }

        lua_pop (state, 1);

        lua_pushcfunction (state, &ScriptNode::luaLog);
        lua_setglobal (state, "log");

        lua_pushcfunction (state, &ScriptNode::luaNoteNumber);
        lua_setglobal (state, "note_number");

        lua_pushcfunction (state, &ScriptNode::luaNoteName);
        lua_setglobal (state, "note_name");

        lua_pushcfunction (state, &ScriptNode::luaMilliseconds);
        lua_setglobal (state, "ms");

        lua_pushcfunction (state, &ScriptNode::luaSeconds);
        lua_setglobal (state, "sec");

        // How far ahead the engine will hold an event for. A script that schedules by
        // arithmetic -- a delay with sixteen repeats -- needs the number rather than a
        // rule of thumb about where the error starts.
        lua_pushnumber (state, maxLookaheadBeats);
        lua_setglobal (state, "lookahead");

        buildRandom();
        buildEmit();
        buildRamp();
        buildLines();

        // The tables below are given their full shape here and only ever have these
        // keys rewritten afterwards, so updating them per block never rehashes and
        // never allocates.
        lua_createtable (state, 0, 6);

        for (const char* key : { "bpm", "beat", "playing", "sig_num", "sig_den", "sample_rate" })
        {
            lua_pushnumber (state, 0.0);
            lua_setfield (state, -2, key);
        }

        lua_setglobal (state, "transport");
    }

    /** `random` is callable and carries `random.seed`, the same shape `rest` will
        want. It shadows math.random on purpose: the engine's Rng is seeded from the
        node, so a bounce sounds the same the second time. `low`, `high` and `mid` are
        the same draw with a lean on it. */
    void buildRandom()
    {
        lua_createtable (state, 0, 4);
        lua_pushcfunction (state, &ScriptNode::luaRandomSeed);
        lua_setfield (state, -2, "seed");

        lua_pushcfunction (state, &ScriptNode::luaRandomLow);
        lua_setfield (state, -2, "low");

        lua_pushcfunction (state, &ScriptNode::luaRandomHigh);
        lua_setfield (state, -2, "high");

        lua_pushcfunction (state, &ScriptNode::luaRandomMid);
        lua_setfield (state, -2, "mid");

        lua_createtable (state, 0, 1);
        lua_pushcfunction (state, &ScriptNode::luaRandom);
        lua_setfield (state, -2, "__call");
        lua_setmetatable (state, -2);

        lua_setglobal (state, "random");
    }

    /** `rest` is callable and carries `rest.to`, the same shape `random` has: a rest
        of a stated length, and a rest until the timeline is next at a boundary. */
    void buildLines()
    {
        lua_createtable (state, 0, 1);
        lua_pushcfunction (state, &ScriptNode::luaRestTo);
        lua_setfield (state, -2, "to");

        lua_createtable (state, 0, 1);
        lua_pushcfunction (state, &ScriptNode::luaRest);
        lua_setfield (state, -2, "__call");
        lua_setmetatable (state, -2);

        lua_setglobal (state, "rest");

        lua_pushcfunction (state, &ScriptNode::luaLine);
        lua_setglobal (state, "line");

        lua_pushcfunction (state, &ScriptNode::luaStop);
        lua_setglobal (state, "stop");

        lua_pushcfunction (state, &ScriptNode::luaRunning);
        lua_setglobal (state, "running");

        lua_pushcfunction (state, &ScriptNode::luaNow);
        lua_setglobal (state, "now");
    }

    void buildEmit()
    {
        // The outlet names, empty until the script has said what it has. Kept here, and
        // handed to emit.signal as an upvalue, so that the closure exists before the
        // script's top level runs -- a script that calls an emitter there gets the same
        // answer whichever emitter it was -- and so that a handler, which runs on a
        // coroutine, can reach it without touching this thread's stack.
        lua_createtable (state, 0, static_cast<int> (maxPorts));
        outletNamesIndex = lua_gettop (state);

        const struct { const char* name; EmitKind kind; } emitters[] = {
            { "note",     EmitKind::note },
            { "note_on",  EmitKind::noteOn },
            { "note_off", EmitKind::noteOff },
            { "cc",       EmitKind::cc },
            { "bend",     EmitKind::bend },
            { "touch",    EmitKind::touch },
            { "program",  EmitKind::program },
        };

        lua_createtable (state, 0, 7);

        for (const auto& emitter : emitters)
        {
            lua_pushinteger (state, static_cast<lua_Integer> (emitter.kind));
            lua_pushcclosure (state, &ScriptNode::luaEmit, 1);
            lua_setfield (state, -2, emitter.name);
        }

        // Not one of the emitters above: a signal is not a MIDI message, so it takes
        // none of their fields and goes nowhere near a channel or the note router.
        lua_pushvalue (state, outletNamesIndex);
        lua_pushcclosure (state, &ScriptNode::luaEmitSignal, 1);
        lua_setfield (state, -2, "signal");

        lua_setglobal (state, "emit");
    }

    /** `ramp` is `emit` that takes time: the same four names for the same four things,
        and the same fields, plus where it starts, where it ends, how long it takes and
        what shape it goes in. Nothing here is new to anybody who can already emit. */
    void buildRamp()
    {
        // A curve given as a function has to be reachable from the audio thread without
        // allocating. The table is built to its full size now and only ever has these
        // slots rewritten, so storing one costs nothing at the time it matters.
        //
        // In the registry rather than left on the stack, for the same reason the line
        // pool is: a positive stack index is relative to the running C frame, and a ramp
        // is started from a handler, which runs on a coroutine several frames in. The
        // indices kept above are only ever read from the main state's base frame.
        lua_createtable (state, static_cast<int> (maxRamps), 0);

        for (size_t i = 0; i < maxRamps; ++i)
        {
            lua_pushboolean (state, 0);
            lua_rawseti (state, -2, static_cast<lua_Integer> (i + 1));
        }

        curvesRef = luaL_ref (state, LUA_REGISTRYINDEX);

        const struct { const char* name; RampKind kind; } kinds[] = {
            { "cc",     RampKind::cc },
            { "bend",   RampKind::bend },
            { "touch",  RampKind::touch },
            { "signal", RampKind::signal },
        };

        lua_createtable (state, 0, 5);

        for (const auto& entry : kinds)
        {
            // Outlet names first, because checkOutlet reads them from the first upvalue
            // whichever closure it was called from.
            lua_pushvalue (state, outletNamesIndex);
            lua_pushinteger (state, static_cast<lua_Integer> (entry.kind));
            lua_pushcclosure (state, &ScriptNode::luaRamp, 2);
            lua_setfield (state, -2, entry.name);
        }

        // The outlet names again, for the same reason: ramp.stop takes an outlet to say
        // which signal ramp it means, and checkOutlet reads them from the first upvalue.
        // As a plain function it had none, and asking it to stop one by name was an error
        // that failed the node.
        lua_pushvalue (state, outletNamesIndex);
        lua_pushcclosure (state, &ScriptNode::luaRampStop, 1);
        lua_setfield (state, -2, "stop");

        lua_setglobal (state, "ramp");
    }

    /** Runs the Lua half of the API. It returns the table the handlers live in, which
        stays on the stack for the life of the node. */
    bool runPrelude()
    {
        if (luaL_loadbuffer (state, scriptPreludeSource, std::strlen (scriptPreludeSource), "=prelude") != LUA_OK
            || lua_pcall (state, 0, 1, tracebackIndex) != LUA_OK)
        {
            compileError = "the script prelude failed: " + takeErrorText();
            return false;
        }

        // Everything below stays on the stack for the life of the node.
        const auto returned = lua_gettop (state);

        const auto keep = [this, returned] (const char* key)
        {
            lua_getfield (state, returned, key);
            return lua_gettop (state);
        };

        handlersIndex = keep ("handlers");
        declarationsIndex = keep ("declarations");
        descriptionIndex = keep ("description");
        valuesIndex = keep ("values");
        partsIndex = keep ("parts");
        partOrderIndex = keep ("part_order");
        bodiesIndex = keep ("bodies");
        sealIndex = keep ("seal");

        return true;
    }

    /** What the signal API needs and cannot build while running: the outlet names it is
        addressed by, filled into the table buildEmit left ready, and the inlet names, so
        that handing one to a script pushes no string. The object a handler is given is
        per line and lives in the line pool. */
    bool buildSignalTables()
    {
        for (size_t i = 0; i < description.outlets.size(); ++i)
        {
            lua_pushinteger (state, static_cast<lua_Integer> (i));
            lua_setfield (state, outletNamesIndex, description.outlets[i].name.c_str());
        }

        // Empty until the graph is wired, because who may send to this node is a fact
        // about the patch and nothing here knows it yet.
        lua_createtable (state, 0, 0);
        senderNamesIndex = lua_gettop (state);

        lua_createtable (state, 0, 0);
        senderOutletsIndex = lua_gettop (state);

        lua_createtable (state, static_cast<int> (description.inlets.size()), 0);
        inletNamesIndex = lua_gettop (state);

        for (size_t i = 0; i < description.inlets.size(); ++i)
        {
            lua_pushstring (state, description.inlets[i].name.c_str());
            lua_rawseti (state, inletNamesIndex, static_cast<lua_Integer> (i + 1));
        }

        return true;
    }

    ScriptEvent* pushEventObject()
    {
        auto* object = static_cast<ScriptEvent*> (lua_newuserdatauv (state, sizeof (ScriptEvent), 0));
        *object = ScriptEvent {};

        lua_createtable (state, 0, 4);

        lua_pushcfunction (state, &ScriptNode::luaEventIndex);
        lua_setfield (state, -2, "__index");
        lua_pushcfunction (state, &ScriptNode::luaEventNewIndex);
        lua_setfield (state, -2, "__newindex");
        lua_pushcfunction (state, &ScriptNode::luaEventToString);
        lua_setfield (state, -2, "__tostring");
        lua_pushliteral (state, "mops.event");
        lua_setfield (state, -2, "__name");

        lua_setmetatable (state, -2);

        return object;
    }

    //==============================================================================
    // What the script says it is. A library script describes a node type -- its name,
    // its place in the palette, its ports -- and that description is what the registry
    // publishes. The node in the patch reads the same table for the one thing it needs
    // while running: how many outputs a script may emit on.

    bool harvestDescription()
    {
        const auto text = [this] (const char* key, std::string& out)
        {
            lua_getfield (state, descriptionIndex, key);

            if (lua_type (state, -1) == LUA_TSTRING)
                out = lua_tostring (state, -1);

            lua_pop (state, 1);
        };

        text ("name", description.name);
        text ("category", description.category);
        text ("about", description.description);

        std::string role;
        text ("role", role);

        if (role == "source")
            description.role = NodeRole::source;
        else if (role == "sink")
            description.role = NodeRole::sink;
        else if (! role.empty() && role != "normal")
        {
            compileError = "node.role is \"source\", \"sink\" or nothing at all, not \"" + role + "\"";
            return false;
        }

        auto statedInputs = false;
        auto statedOutputs = false;

        if (! readPorts ("inputs", description.inputs, statedInputs)
            || ! readPorts ("outputs", description.outputs, statedOutputs))
            return false;

        // The hidden port a source or a sink has is its connection to the host, and it
        // is the only one on that side. A sink that declares an output of its own gets
        // one -- and then emits on it, while the host hears nothing.
        if (description.role == NodeRole::source && ! description.inputs.empty())
        {
            compileError = "a source has no inputs of its own: what the host sends is what it receives";
            return false;
        }

        if (description.role == NodeRole::sink && ! description.outputs.empty())
        {
            compileError = "a sink has no outputs of its own: what reaches it goes to the host";
            return false;
        }

        // Said nothing, so: one of each, except on the side where the host is.
        if (! statedInputs && description.role != NodeRole::source)
            description.inputs = { { "in" } };

        if (! statedOutputs && description.role != NodeRole::sink)
            description.outputs = { { "out" } };

        if (description.inputs.size() > maxPorts || description.outputs.size() > maxPorts)
        {
            compileError = "a node has at most " + std::to_string (maxPorts) + " ports on a side";
            return false;
        }

        // A script in the patch may describe its ports -- the canvas learns them from the
        // node rather than from its type, the same way the inspector learns its controls.
        // What it may not be is one of the two ends of the patch: a source or a sink is
        // the host's connection, and which node that is belongs to the palette.
        if (! fromLibrary && description.role != NodeRole::normal)
        {
            compileError = "a script in the patch cannot be a source or a sink: those are "
                           "the two ends of a patch, and they are node types";
            return false;
        }

        if (! harvestSignalPorts())
            return false;

        selfDeclaration = { description.name, description.category, description.description,
                            description.inputs, description.outputs,
                            description.inlets, description.outlets };

        // What the node has, not what the graph allocated: a node that declared no outputs
        // is given a buffer anyway so io.out(0) has somewhere to land, and emitting into
        // one nothing reads is a mistake worth naming. A sink is the exception rather than
        // a special case -- its one output is the host, and it is real.
        numOutputs = description.outputs.size() + (description.role == NodeRole::sink ? 1u : 0u);
        return true;
    }

    /** The signal ports, which follow the same rules as the MIDI ones with two
        differences: saying nothing gives none rather than one, since a node that has
        nothing to announce should not be drawn as though it had; and the names are
        looked up by name at runtime, so two ports on a side may not share one. */
    bool harvestSignalPorts()
    {
        auto stated = false;

        if (! readPorts ("inlets", description.inlets, stated)
            || ! readPorts ("outlets", description.outlets, stated))
            return false;

        if (description.inlets.size() > maxPorts || description.outlets.size() > maxPorts)
        {
            compileError = "a node has at most " + std::to_string (maxPorts) + " ports on a side";
            return false;
        }

        for (const auto* side : { &description.inlets, &description.outlets })
        {
            for (size_t i = 0; i < side->size(); ++i)
            {
                for (size_t j = i + 1; j < side->size(); ++j)
                {
                    if ((*side)[i].name == (*side)[j].name)
                    {
                        compileError = "there are two ports called '" + (*side)[i].name
                                     + "', and a signal is addressed by name";
                        return false;
                    }
                }
            }
        }

        return true;
    }

    /** Reads one side of the node's ports, and says whether the script mentioned that
        side at all -- which is not the same as mentioning it and leaving it empty. */
    bool readPorts (const char* key, std::vector<PortDescriptor>& out, bool& stated)
    {
        out.clear();
        lua_getfield (state, descriptionIndex, key);
        stated = ! lua_isnil (state, -1);

        for (int i = 1; i <= static_cast<int> (lua_rawlen (state, -1)); ++i)
        {
            lua_rawgeti (state, -1, i);

            if (lua_type (state, -1) != LUA_TSTRING)
            {
                compileError = std::string ("node.") + key + " is a list of port names, and "
                               + luaL_typename (state, -1) + " is not one";
                lua_pop (state, 2);
                return false;
            }

            out.push_back ({ lua_tostring (state, -1), {} });
            lua_pop (state, 1);
        }

        lua_pop (state, 1);
        return true;
    }

    //==============================================================================
    // Parameters. The constructors ran while the script was being compiled; what they
    // built is now turned into the descriptor the inspector is drawn from, and `params`
    // becomes a live view of what the user set.

    static int luaPrintForbidden (lua_State* L)
    {
        return luaL_error (L, "there is no print() in mops -- use log() instead");
    }

    static int luaPopulateParamTables (lua_State* L)
    {
        auto* self = fromState (L);
        const auto* config = static_cast<const NodeConfig*> (lua_touserdata (L, 1));
        constexpr int valuesArg = 2;

        lua_createtable (L, static_cast<int> (self->declaredParams.size()), 0);
        const auto keysTable = lua_gettop (L);
        lua_createtable (L, static_cast<int> (self->declaredParams.size()), 0);
        const auto choicesTable = lua_gettop (L);

        for (size_t i = 0; i < self->declaredParams.size(); ++i)
        {
            const auto& p = self->declaredParams[i];
            const auto luaIndex = static_cast<lua_Integer> (i) + 1;

            lua_pushstring (L, p.id.c_str());
            lua_rawseti (L, keysTable, luaIndex);

            if (p.type == ParamType::choice && ! p.choices.empty())
            {
                lua_createtable (L, static_cast<int> (p.choices.size()), 0);

                for (size_t c = 0; c < p.choices.size(); ++c)
                {
                    lua_pushstring (L, p.choices[c].c_str());
                    lua_rawseti (L, -2, static_cast<lua_Integer> (c) + 1);
                }

                lua_rawseti (L, choicesTable, luaIndex);
            }

            if (p.type == ParamType::text || p.type == ParamType::textarea)
            {
                lua_pushstring (L, config->text (p.id, p.defaultText).c_str());
                lua_setfield (L, valuesArg, p.id.c_str());
            }
            else if (! p.isTextual())
            {
                lua_pushnumber (L, p.defaultValue);
                lua_setfield (L, valuesArg, p.id.c_str());
            }
        }

        self->choiceStringsRef = luaL_ref (L, LUA_REGISTRYINDEX);
        self->paramKeysRef = luaL_ref (L, LUA_REGISTRYINDEX);
        return 0;
    }

    bool harvestParameters (const NodeConfig& config)
    {
        const auto count = static_cast<int> (lua_rawlen (state, declarationsIndex));

        for (int i = 1; i <= count; ++i)
        {
            lua_rawgeti (state, declarationsIndex, i);

            lua_getfield (state, -1, "key");
            const std::string key = lua_type (state, -1) == LUA_TSTRING ? lua_tostring (state, -1) : "";
            lua_pop (state, 1);

            lua_getfield (state, -1, "control");

            ParamDescriptor p;

            if (! readControl (key, p))
            {
                lua_pop (state, 2);
                return false;
            }

            lua_pop (state, 2);
            declaredParams.push_back (std::move (p));
        }

        lua_pushvalue (state, sealIndex);

        if (lua_pcall (state, 0, 0, tracebackIndex) != LUA_OK)
        {
            compileError = takeErrorText();
            return false;
        }

        // Text parameters are not automatable, so they are read once, here, rather
        // than rewritten every block. `code` is not among them: the script body is
        // the node's own source, not a value it reads.
        //
        // Parameter names and Choice option strings are interned into registry tables
        // once here too, and every numeric slot is pre-seeded in `valuesIndex`, so
        // `updateDeclaredParams()` and `on.param` never allocate on the audio thread.
        // Protected via pcall because the script's heap limit is already active.
        lua_pushcfunction (state, &ScriptNode::luaPopulateParamTables);
        lua_pushlightuserdata (state, const_cast<NodeConfig*> (&config));
        lua_pushvalue (state, valuesIndex);

        if (lua_pcall (state, 2, 0, 0) != LUA_OK)
        {
            compileError = takeErrorText();
            return false;
        }

        lastParamValues.assign (declaredParams.size(), 0.0);
        return true;
    }

    /** Turns one builder into a ParamDescriptor. The control table is on the stack top. */
    bool readControl (const std::string& key, ParamDescriptor& p)
    {
        const auto text = [this] (const char* name, std::string& out)
        {
            lua_getfield (state, -1, name);
            const auto found = lua_type (state, -1) == LUA_TSTRING;

            if (found)
                out = lua_tostring (state, -1);

            lua_pop (state, 1);
            return found;
        };

        const auto number = [this] (const char* name, double& out)
        {
            lua_getfield (state, -1, name);

            int isNumber = 0;
            const auto value = lua_tonumberx (state, -1, &isNumber);
            lua_pop (state, 1);

            if (isNumber != 0)
                out = value;

            return isNumber != 0;
        };

        if (key.empty())
        {
            compileError = "a parameter was declared without a name";
            return false;
        }

        std::string kind;

        if (! lua_istable (state, -1) || ! text ("kind", kind))
        {
            compileError = "params." + key + " is not a control";
            return false;
        }

        p.id = key;

        // The name is optional: params.semis labels itself Semis from the key.
        if (! text ("label", p.name))
        {
            p.name = key;
            p.name[0] = static_cast<char> (std::toupper (static_cast<unsigned char> (p.name[0])));
            std::replace (p.name.begin(), p.name.end(), '_', ' ');
        }

        text ("units", p.unit);
        text ("description", p.description);

        if (kind == "knob")
        {
            p.type = ParamType::number;
            p.minValue = 0.0;
            p.maxValue = 1.0;
        }
        else if (kind == "toggle")
        {
            p.type = ParamType::toggle;
            p.minValue = 0.0;
            p.maxValue = 1.0;
            p.step = 1.0;
        }
        else if (kind == "choice")
        {
            p.type = ParamType::choice;
            p.step = 1.0;

            lua_getfield (state, -1, "choices");

            for (int i = 1; i <= static_cast<int> (lua_rawlen (state, -1)); ++i)
            {
                lua_rawgeti (state, -1, i);
                p.choices.push_back (luaL_tolstring (state, -1, nullptr));
                lua_pop (state, 2);
            }

            lua_pop (state, 1);

            if (p.choices.empty())
            {
                compileError = "params." + key + " is a Choice() with no .options()";
                return false;
            }

            p.maxValue = static_cast<double> (p.choices.size() - 1);
        }
        else if (kind == "note" || kind == "controller")
        {
            p.type = kind == "note" ? ParamType::note : ParamType::cc;
            p.minValue = 0.0;
            p.maxValue = 127.0;
            p.step = 1.0;
        }
        else if (kind == "channel")
        {
            p.type = ParamType::channel;
            p.minValue = 0.0;
            p.maxValue = 16.0;
            p.step = 1.0;
        }
        else if (kind == "text" || kind == "textarea")
        {
            // The two differ only in how much room the inspector gives them, which is
            // the control's business and not the value's: both are a string the script
            // reads once, and neither is automatable.
            p.type = kind == "text" ? ParamType::text : ParamType::textarea;
            text ("value", p.defaultText);
            return true;
        }
        else
        {
            compileError = "params." + key + " is a control the engine does not know";
            return false;
        }

        number ("min", p.minValue);
        number ("max", p.maxValue);
        number ("increment", p.step);

        // .step(1) is what makes a knob integral -- the only place a control's
        // behaviour is derived rather than named, from the field that exists for it.
        if (p.type == ParamType::number && p.step >= 1.0 && isExactly (std::fmod (p.step, 1.0), 0.0))
            p.type = ParamType::integer;

        // Nothing said, so: the first option, middle C, off, all channels, zero --
        // whichever of those the control is. Not the bottom of the range, which would
        // make a bipolar Knob("Transpose").range(-24, 24) come up two octaves down.
        p.defaultValue = p.type == ParamType::note ? 60.0 : 0.0;

        lua_getfield (state, -1, "value");

        if (! lua_isnil (state, -1))
        {
            if (p.type == ParamType::choice)
            {
                const std::string chosen = luaL_tolstring (state, -1, nullptr);
                lua_pop (state, 1);

                for (size_t i = 0; i < p.choices.size(); ++i)
                    if (p.choices[i] == chosen)
                        p.defaultValue = static_cast<double> (i);
            }
            else if (p.type == ParamType::note && lua_type (state, -1) == LUA_TSTRING)
            {
                int pitch = 60;

                if (! parseNoteName (lua_tostring (state, -1), pitch))
                {
                    compileError = "params." + key + ": '" + lua_tostring (state, -1) + "' is not a note name";
                    lua_pop (state, 1);
                    return false;
                }

                p.defaultValue = pitch;
            }
            else if (lua_type (state, -1) == LUA_TBOOLEAN)
            {
                p.defaultValue = lua_toboolean (state, -1) != 0 ? 1.0 : 0.0;
            }
            else
            {
                p.defaultValue = lua_tonumber (state, -1);
            }
        }

        lua_pop (state, 1);
        p.defaultValue = std::clamp (p.defaultValue, p.minValue, p.maxValue);

        return true;
    }

    /** The threads and event objects every handler runs on, made once at compile time
        so that nothing allocates while the node is running. They are anchored in the
        registry rather than left on the stack: a thread the collector cannot see is a
        thread it is free to take away. */
    static int luaBuildLinePool (lua_State* L)
    {
        auto* self = fromState (L);

        lua_createtable (L, static_cast<int> (maxLines) * 5, 0);

        for (size_t i = 0; i < maxLines; ++i)
        {
            self->linePool[i].co = lua_newthread (L);
            lua_rawseti (L, -2, static_cast<lua_Integer> (i) * 4 + 1);

            // A thread copies the hook it finds when it is made, and ours is installed
            // just before this, so each one is told separately for good measure.
            lua_sethook (self->linePool[i].co, &ScriptNode::countHook, LUA_MASKCOUNT, instructionsPerHook);

            self->linePool[i].event = self->pushEventObject();
            lua_rawseti (L, -2, static_cast<lua_Integer> (i) * 4 + 2);

            // One signal object per line rather than one per node, for the reason the
            // event object is per line: a handler that rests resumes in a later block,
            // and a shared object would by then be holding somebody else's signal.
            self->pushSignalObject();
            lua_rawseti (L, -2, static_cast<lua_Integer> (i) * 4 + 3);

            self->pushNoteEndObject();
            lua_rawseti (L, -2, static_cast<lua_Integer> (i) * 4 + 4);
        }

        self->lineAnchor = luaL_ref (L, LUA_REGISTRYINDEX);
        return 0;
    }

    /** Coroutines and their event objects are allocated once, when the script compiles,
        so that nothing allocates while the node is running. They are anchored in the
        registry rather than left on the stack: a thread the collector cannot see is a
        thread it is free to take away. */
    bool buildLinePool()
    {
        lua_pushcfunction (state, &ScriptNode::luaBuildLinePool);

        if (lua_pcall (state, 0, 0, 0) != LUA_OK)
        {
            compileError = takeErrorText();
            return false;
        }

        return true;
    }

    /** The table on.signal is handed. Rewritten per signal, never rehashed, and left on
        the stack for the caller to store. */
    void pushSignalObject()
    {
        lua_createtable (state, 0, 5);

        for (const char* key : { "inlet", "from", "outlet", "value", "at" })
        {
            lua_pushnumber (state, 0.0);
            lua_setfield (state, -2, key);
        }
    }

    /** The table on.note_end is handed. Per line, and given its full shape here, for the
        same two reasons the signal object is. */
    void pushNoteEndObject()
    {
        lua_createtable (state, 0, 5);

        for (const char* key : { "tag", "pitch", "chan", "port", "why" })
        {
            lua_pushnumber (state, 0.0);
            lua_setfield (state, -2, key);
        }
    }

    //==============================================================================
    // Running a handler, and what happens when it stops halfway.

    Line* acquireLine()
    {
        for (auto& line : linePool)
        {
            if (line.inUse)
                continue;

            line.inUse = true;
            line.suspended = false;
            line.stopping = false;
            line.starvedBlocks = 0;
            line.hasPending = false;
            line.name[0] = '\0';
            *line.event = ScriptEvent {};

            return &line;
        }

        warnCounted ("there are already 32 lines running, which is all there is room for");
        return nullptr;
    }

    void releaseLine (Line& line)
    {
        // A clock waiting on this line gets to tick again.
        if (&line == blockLine)
            blockLine = nullptr;

        lua_settop (line.co, 0);
        line.inUse = false;
        line.suspended = false;
        line.stopping = false;
        line.hasPending = false;
        line.name[0] = '\0';
    }

    /** Unwinds a line being thrown away mid-phrase, which is the one case that needs
        lua_closethread: a to-be-closed variable in a suspended frame has not run its
        handler yet. Nothing can be stranded by this, because emit.note owns its
        note-off (2.4) -- the payoff for that decision, collected here. */
    void killLine (Line& line)
    {
        if (! line.inUse)
            return;

        // A killed clock line frees its clock at once: whatever span its rest had
        // claimed died with it.
        if (&line == blockLine)
            blockBusyUntil = 0.0;

        // `stop("bass")` from inside the bass part, and `line("bass", f)` replacing
        // itself, both ask a line to end while it is the line asking. Its thread is
        // running: handing that slot back now would let the next handler resume a
        // coroutine still in the middle of somebody else's body. So the name is freed
        // at once -- the replacement wants it -- and the slot when the thread lets go.
        if (&line == currentLine)
        {
            line.stopping = true;
            line.name[0] = '\0';
            return;
        }

        if (line.suspended)
            lua_closethread (line.co, state);

        releaseLine (line);
    }

    void killAllLines()
    {
        for (auto& line : linePool)
            killLine (line);

        // What rests had claimed of the clock goes with the lines, including a claim
        // whose line already ended: after a stop or a relocate it starts clean.
        blockBusyUntil = 0.0;

        // The declared parts died with everything else; while the transport runs, or
        // when it next does, they are started fresh (see runTransportCallbacks).
        partsRunning = false;
    }

    /** The handler and its arguments are on the main stack, handler first. */
    void runLine (Line& line, int numArguments)
    {
        lua_xmove (state, line.co, numArguments + 1);
        beginLine (line);
        resume (line, numArguments);
    }

    /** Where the line starts, in the music and in the block. A pool slot is reused, so
        a line that did not set this would rest from wherever its previous occupant
        happened to leave off. */
    void beginLine (Line& line) noexcept
    {
        line.positionBeat = runningBeat + toBeats (line.baseOffset);

        currentBaseOffset = line.baseOffset;
        currentChannel = line.baseChannel;
        currentTriggerChannel = line.triggerChannel;
        currentTriggerNote = line.triggerNote;
    }

    void resume (Line& line, int numArguments)
    {
        auto* const previous = currentLine;
        currentLine = &line;

        int results = 0;
        const auto status = lua_resume (line.co, state, numArguments, &results);

        currentLine = previous;

        if (status == LUA_YIELD)
        {
            // It was stopped while it was running, and this is where it let go.
            if (line.stopping)
            {
                lua_closethread (line.co, state);
                releaseLine (line);
                return;
            }

            line.suspended = true;
            line.yieldedOnRest = yieldReason != YieldReason::budget;

            if (yieldReason != YieldReason::budget)
            {
                line.starvedBlocks = 0;

                // on.block's rest claims the span it covers, not just the slot: a block
                // that falls inside that span does not fire, which is what keeps a rest
                // in a clock callback a pause rather than a pile of overlapping phrases.
                if (&line == blockLine)
                    blockBusyUntil = line.wakeBeat;

                return;
            }

            // Not an error: the rest of this line happens next block. Unless that is
            // all it has been doing for a while, in which case it is starving the
            // others rather than being slow, and the two are distinguishable.
            line.wakeBeat = runningBeat + blockBeats();

            if (++line.starvedBlocks > starvationBlocks)
            {
                warnCounted ("a line ran for several blocks without ever resting, and was stopped");
                killLine (line);
            }

            return;
        }

        if (status != LUA_OK)
        {
            reportLineFailure (line, status);

            // The node is in pass-through from here, so the event it failed on goes
            // out as it stands rather than disappearing with the error.
            completeDispatch (line, false);
            releaseLine (line);
            endHandling();
            return;
        }

        // `return false` drops the event -- unless a rest already sent it, in which
        // case there is nothing left to drop and saying so is the honest answer.
        const auto dropped = results > 0 && lua_isboolean (line.co, -results)
                                         && ! lua_toboolean (line.co, -results);

        if (dropped && ! line.hasPending && line.event->committed)
            warnOnce ("return false after a rest: the event had already been committed");

        completeDispatch (line, dropped);
        releaseLine (line);
        endHandling();
    }

    /** What the engine still owes the event a line was started for: whether it goes
        out, and what the note router has to be told. Runs either when the handler
        returns or, if it rests first, at the rest. */
    void completeDispatch (Line& line, bool dropped)
    {
        if (! line.hasPending)
            return;

        line.hasPending = false;
        const auto& e = *line.event;

        if (line.isRelease)
        {
            if (line.routeLetThrough)
                commitRelease (e.event, e.port);

            return;
        }

        if (line.kind == EventKind::note)
        {
            if (dropped)
            {
                router.rememberDropped (line.originalChannel, line.originalNote);
            }
            else
            {
                router.remember (line.originalChannel, line.originalNote,
                                 e.event.channel(), e.event.noteNumber(), e.port);
                noteOnBeat[(size_t) line.originalChannel - 1][(size_t) line.originalNote]
                    = runningBeat + toBeats (line.baseOffset);
            }
        }

        if (! dropped)
            add (e.event, e.port, true);
    }

    double blockBeats() const noexcept
    {
        return samplesPerBeat > 0.0 ? blockSamples / samplesPerBeat : 0.0;
    }

    /** The line with the earliest wake-up inside this block, or null when nothing is
        due. Asked again after every resume, because a line that wakes may wake or
        start others, and they belong in the same ordering as the rest. */
    Line* dueLine() noexcept
    {
        if (blockSamples <= 0)
            return nullptr;

        const auto blockEnd = runningBeat + blockBeats();
        Line* next = nullptr;

        for (auto& line : linePool)
            if (line.inUse && line.suspended && line.wakeBeat < blockEnd)
                if (next == nullptr || line.wakeBeat < next->wakeBeat)
                    next = &line;

        return next;
    }

    /** Where in this block a line wakes. A line waiting holds a position on the beat
        clock rather than a countdown in samples, so it is the conversion here that
        follows the tempo. */
    int32_t wakeOffset (const Line& line) const noexcept
    {
        return static_cast<int32_t> (std::clamp ((line.wakeBeat - runningBeat) * samplesPerBeat,
                                                 0.0, static_cast<double> (blockSamples - 1)));
    }

    void resumeDueLine (Line& line)
    {
        line.suspended = false;
        line.baseOffset = wakeOffset (line);

        currentBaseOffset = line.baseOffset;
        currentChannel = line.baseChannel;
        currentTriggerChannel = line.triggerChannel;
        currentTriggerNote = line.triggerNote;

        // A rest answers with the position it woke at, which is what `every` builds a
        // step out of. `transport.beat` cannot answer it: that is the top of the block,
        // and a wake-up is somewhere inside one.
        if (line.yieldedOnRest)
        {
            lua_pushnumber (line.co, timelinePositionOf (line));
            resume (line, 1);
        }
        else
        {
            resume (line, 0);
        }
    }

    static int luaBuildLineTraceback (lua_State* L)
    {
        auto* co = static_cast<lua_State*> (lua_touserdata (L, 1));
        const auto* message = static_cast<const char*> (lua_touserdata (L, 2));
        luaL_traceback (L, co, message != nullptr ? message : "unknown error", 0);
        return 1;
    }

    void reportLineFailure (Line& line, int status)
    {
        // On out-of-memory, building a traceback allocates in the same exhausted heap
        // and would panic out of Lua; publish the message directly instead.
        if (status == LUA_ERRMEM)
        {
            publishRuntimeFailure ("the script ran out of memory");
            return;
        }

        const auto* message = lua_type (line.co, -1) == LUA_TSTRING ? lua_tostring (line.co, -1) : nullptr;

        // lua_resume takes no message handler, but the coroutine's stack is still
        // standing when it returns an error, so the traceback is there to be had --
        // inside a pcall so a traceback that pushes the heap over its ceiling degrades
        // cleanly instead of aborting the host.
        lua_pushcfunction (state, &ScriptNode::luaBuildLineTraceback);
        lua_pushlightuserdata (state, line.co);
        lua_pushlightuserdata (state, const_cast<char*> (message));

        if (lua_pcall (state, 2, 1, 0) == LUA_OK)
        {
            reportRuntimeFailure();
            lua_pop (state, 1);
            return;
        }

        lua_pop (state, 1);
        publishRuntimeFailure (message != nullptr ? message : "the script ran out of memory");
    }

    bool isKeyDown (int channel, int note) const noexcept
    {
        if (channel < 1 || channel > 16 || note < 0 || note > 127)
            return false;

        return keyDown[(size_t) channel - 1][(size_t) note];
    }

    void setKeyDown (int channel, int note, bool down) noexcept
    {
        if (channel >= 1 && channel <= 16 && note >= 0 && note <= 127)
            keyDown[(size_t) channel - 1][(size_t) note] = down;
    }

    //==============================================================================
    // rest, and the lines that can take one.

    static int luaRest (lua_State* L)
    {
        auto* self = fromState (L);
        return self->restFor (L, luaL_checknumber (L, lua_isnumber (L, 1) ? 1 : 2));
    }

    /** Where the script is on the timeline, exactly -- inside the block rather than at
        the top of it, which is all `transport.beat` can say. `every` asks it once, to
        find out whether the loop began on a grid point or between two. */
    static int luaNow (lua_State* L)
    {
        lua_pushnumber (L, fromState (L)->timelinePosition());
        return 1;
    }

    /** rest.to(x) waits until the timeline is next at a multiple of x -- quantised
        launch, expressed in the note values the language already has. Answers with the
        position it woke at, so a caller that meant a grid point knows which one. */
    static int luaRestTo (lua_State* L)
    {
        auto* self = fromState (L);
        const auto grid = luaL_checknumber (L, lua_isnumber (L, 1) ? 1 : 2);

        if (! (grid > 0.0))
            return luaL_error (L, "rest.to() wants a note value, e.g. rest.to(bar)");

        const auto now = self->timelinePosition();
        const auto next = std::floor (now / grid + 1.0e-9) * grid + grid;

        return self->restFor (L, next - now);
    }

    int restFor (lua_State* L, double beats)
    {
        if (currentLine == nullptr)
            return luaL_error (L, "rest() only works inside a handler or a line");

        if (beats < 0.0 || beats > maxRestBeats)
        {
            const NumberText asked { beats };
            const NumberText limit { maxRestBeats };

            return luaL_error (L, "rest(%s) is outside the %s beats the engine will wait",
                               asked.get(), limit.get());
        }

        auto& line = *currentLine;

        // The first rest commits the incoming event: it goes out now, at its own
        // offset, and from here `n` is this line's private snapshot.
        completeDispatch (line, false);
        line.event->committed = true;

        line.positionBeat += beats;
        line.wakeBeat = line.positionBeat;
        yieldReason = YieldReason::rest;

        return lua_yield (L, 0);
    }

    double timelinePosition() const noexcept
    {
        const auto intoBlock = currentLine != nullptr ? currentLine->positionBeat - runningBeat
                                                      : toBeats (currentBaseOffset);

        return timelineFrom (intoBlock);
    }

    /** Where a line stands on the timeline -- asked of a line that is not the one
        running, which is how a resume reports the position it woke at. */
    double timelinePositionOf (const Line& line) const noexcept
    {
        return timelineFrom (line.positionBeat - runningBeat);
    }

    /** With the transport stopped there is no host position to be at a multiple of, so
        the node's own clock stands in and rest.to still means something. Both clocks
        count beats, so a position inside the block converts by the offset between them. */
    double timelineFrom (double intoBlock) const noexcept
    {
        return (playingNow ? lastPpq : runningBeat) + intoBlock;
    }

    static int luaLine (lua_State* L)
    {
        auto* self = fromState (L);

        const auto named = lua_type (L, 1) == LUA_TSTRING;
        const auto functionIndex = named ? 2 : 1;

        if (! lua_isfunction (L, functionIndex))
            return luaL_error (L, "line() wants a function, or a name and a function");

        // The pool a line runs on is built after the top level has run -- the top level is
        // where a script says what it *is*, and it runs while the node is being built. A
        // line asked for there used to be handed a slot with no thread in it, and taking
        // the host down is not an answer to "start this now". A voice that plays from the
        // start is a part; a gesture belongs to the event that provokes it.
        if (! self->scriptReady)
            return luaL_error (L, "line() at the top level has nothing to run on yet. A voice of "
                                  "the piece is a part; a gesture starts from the handler it "
                                  "belongs to");

        // A piece has one bass part, so starting one while it runs replaces it.
        if (named)
            self->stopNamed (lua_tostring (L, 1));

        auto* line = self->acquireLine();

        if (line == nullptr)
            return 0;

        if (named)
            std::strncpy (line->name.data(), lua_tostring (L, 1), line->name.size() - 1);

        line->hasPending = false;
        line->baseOffset = self->currentBaseOffset;
        line->baseChannel = self->currentChannel;
        line->triggerChannel = self->currentTriggerChannel;
        line->triggerNote = self->currentTriggerNote;

        lua_pushvalue (L, functionIndex);
        lua_xmove (L, line->co, 1);
        self->beginLine (*line);

        const auto savedOffset = self->currentBaseOffset;
        const auto savedChannel = self->currentChannel;
        const auto savedTriggerChannel = self->currentTriggerChannel;
        const auto savedTriggerNote = self->currentTriggerNote;

        self->resume (*line, 0);

        self->currentBaseOffset = savedOffset;
        self->currentChannel = savedChannel;
        self->currentTriggerChannel = savedTriggerChannel;
        self->currentTriggerNote = savedTriggerNote;

        return 0;
    }

    static int luaStop (lua_State* L)
    {
        fromState (L)->stopNamed (luaL_checkstring (L, 1));
        return 0;
    }

    static int luaRunning (lua_State* L)
    {
        lua_pushboolean (L, fromState (L)->findNamed (luaL_checkstring (L, 1)) != nullptr);
        return 1;
    }

    Line* findNamed (const char* name) noexcept
    {
        for (auto& line : linePool)
            if (line.inUse && line.name[0] != '\0'
                && std::strncmp (line.name.data(), name, line.name.size()) == 0)
                return &line;

        return nullptr;
    }

    void stopNamed (const char* name)
    {
        if (name == nullptr || *name == '\0')
            return;

        if (auto* line = findNamed (name))
            killLine (*line);
    }

    /** A script has to claim something, or it is a node that does nothing at all.
        A part counts: a purely generative script handles no events and is still a
        node with plenty to say. The trampoline left on the stack carries the handler
        table, so one pcall per event covers the dispatch, the line it runs on, and
        whatever comes back. */
    bool defineEntryPoint()
    {
        const auto hasEntries = [this] (int table)
        {
            lua_pushnil (state);

            if (lua_next (state, table) == 0)
                return false;

            lua_pop (state, 2);
            return true;
        };

        if (! hasEntries (handlersIndex) && ! hasEntries (partsIndex))
        {
            compileError = "the script defines no on.* handler and no part, so nothing would ever reach it";
            return false;
        }

        entryIndex = lua_gettop (state) + 1;
        lua_pushvalue (state, handlersIndex);
        lua_pushcclosure (state, &ScriptNode::luaHandleEvent, 1);

        return true;
    }

    /** Every name the API brought, taken before the script's top level runs -- what a
        script declares for itself is its own business, and only what it was handed can
        be shadowed. One-letter names are left out: nobody reads `p` in a signature as
        the dynamic, while a spelled-out name carries the vocabulary's meaning with it. */
    void buildVocabulary()
    {
        lua_newtable (state);
        vocabularyIndex = lua_gettop (state);

        lua_rawgeti (state, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
        const auto globals = lua_gettop (state);

        lua_pushnil (state);

        while (lua_next (state, globals) != 0)
        {
            lua_pop (state, 1);   // the value; only the name is being collected

            if (lua_type (state, -1) == LUA_TSTRING)
            {
                size_t length = 0;
                const auto* name = lua_tolstring (state, -1, &length);

                if (length > 1)
                {
                    lua_pushlstring (state, name, length);
                    lua_pushboolean (state, 1);
                    lua_rawset (state, vocabularyIndex);
                }
            }
        }

        lua_pop (state, 1);
    }

    /** A parameter named after something the API already means — for example a handler
        taking `(sixteenth)` where the body's `dur = sixteenth` then reads the parameter
        rather than the note value, failing only later with a wrong-type error.

        Parameter names are readable without running anything -- lua_getlocal with no
        activation record answers for the function on the stack, and at the function's
        first instruction the only live locals are its parameters. */
    static std::string shadowedName (const std::string& what, const char* parameter)
    {
        return what + " takes a parameter called '" + parameter + "', which the API already means "
               "something by. Inside that function the name is the parameter, so anything written "
               "with the other meaning is quietly something else";
    }

    /** The name the vocabulary already has among a function's parameters, or nullptr.
        Reads the function on top of the stack and leaves it there. */
    const char* shadowedParameter()
    {
        for (int i = 1; ; ++i)
        {
            const auto* parameter = lua_getlocal (state, nullptr, i);

            if (parameter == nullptr)
                return nullptr;

            lua_getfield (state, vocabularyIndex, parameter);
            const auto taken = lua_toboolean (state, -1);
            lua_pop (state, 1);

            if (taken)
                return parameter;
        }
    }

    bool checkParameterNames (int table, const char* prefix)
    {
        lua_pushnil (state);

        while (lua_next (state, table) != 0)
        {
            if (const auto* parameter = shadowedParameter())
            {
                compileError = shadowedName (prefix + std::string (lua_tostring (state, -2)), parameter);
                lua_pop (state, 2);
                return false;
            }

            lua_pop (state, 1);
        }

        return true;
    }

    /** The one thing about a part the prelude cannot check: its name has to fit the
        line it will run on, or stop() and running() could never find it. */
    bool harvestParts()
    {
        const auto count = lua_rawlen (state, partOrderIndex);

        for (lua_Integer i = 1; i <= static_cast<lua_Integer> (count); ++i)
        {
            lua_rawgeti (state, partOrderIndex, i);
            const auto* name = lua_tostring (state, -1);

            if (name != nullptr && std::strlen (name) >= linePool[0].name.size())
            {
                compileError = "part." + std::string (name) + ": the name is too long ("
                             + std::to_string (linePool[0].name.size() - 1) + " characters at most)";
                lua_pop (state, 1);
                return false;
            }

            lua_pop (state, 1);
        }

        return true;
    }

    //==============================================================================
    /** The count hook is the only thing standing between an endless loop and a
        dropout. It fires every instructionsPerHook instructions and the budget is
        refilled once per block, so a script cannot borrow against the next one. Since every handler runs on a thread, running out of budget is not
        the end of anything: the line suspends and picks up next block, which is what
        an audio thread actually wants. Only a line that never rests at all, block
        after block, is stopped -- and that is a different report. */
    static void countHook (lua_State* L, lua_Debug*)
    {
        auto* self = fromState (L);

        if (self == nullptr || --self->interruptBudget > 0)
            return;

        if (self->currentLine != nullptr)
        {
            self->yieldReason = YieldReason::budget;
            lua_yield (L, 0);
            return;
        }

        // Two different things go wrong here. A handler that runs too long costs a block;
        // a top level that never finishes costs the whole editor, and is a mistake of a
        // kind nobody looking at a handler would think to look for -- so it is named.
        lua_pushstring (L, self->scriptReady ? "the script ran too long and was stopped"
                                             : "the script's top level never finished. Something outside "
                                               "a handler is looping -- the top level runs once, while "
                                               "the node is built, so a loop there never ends");
        lua_error (L);
    }

    static int luaTraceback (lua_State* L)
    {
        const auto* message = lua_tostring (L, 1);
        luaL_traceback (L, L, message != nullptr ? message : "unknown error", 1);
        return 1;
    }

    //==============================================================================
    // The callback API.

    /** Runs inside lua_pcall, so an out-of-memory error anywhere below is caught
        rather than thrown through the audio thread. */
    static int luaHandleEvent (lua_State* L)
    {
        auto* self = fromState (L);
        self->dispatch (L, *static_cast<const MidiEvent*> (lua_touserdata (L, 1)));
        return 0;
    }

    void dispatch (lua_State* L, const MidiEvent& incoming)
    {
        const auto kind = classify (incoming);

        if (kind == EventKind::release)
        {
            dispatchRelease (L, incoming);
            return;
        }

        if (kind == EventKind::note)
            setKeyDown (incoming.channel(), incoming.noteNumber(), true);

        auto presented = kind;

        lua_getfield (L, lua_upvalueindex (handlersUpvalue), callbackName (kind));

        if (lua_isnil (L, -1))
        {
            lua_pop (L, 1);
            lua_getfield (L, lua_upvalueindex (handlersUpvalue), "other");
            presented = EventKind::other;
        }

        if (lua_isnil (L, -1))
        {
            lua_pop (L, 1);

            // Nothing claimed it, so it is not this node's business and does not come
            // out. A note that never left has to have its note-off swallowed too.
            if (kind == EventKind::note)
                router.rememberDropped (incoming.channel(), incoming.noteNumber());

            return;
        }

        auto* line = acquireLine();

        if (line == nullptr)
        {
            lua_pop (L, 1);

            // The handler exists but every line is busy, so it cannot run. A handler
            // that says nothing passes its event, and one that never ran said nothing:
            // the event goes out as it came in, because audible-and-unprocessed can be
            // heard and diagnosed where silently-gone cannot. A note is routed onto
            // itself so that its note-off follows.
            warnCounted ("an event arrived while every line was busy, and went out unprocessed");

            if (kind == EventKind::note)
            {
                router.remember (incoming.channel(), incoming.noteNumber(),
                                 incoming.channel(), incoming.noteNumber(), 0);
                noteOnBeat[(size_t) incoming.channel() - 1][(size_t) incoming.noteNumber()]
                    = runningBeat + toBeats (incoming.sampleOffset);
            }

            add (incoming, 0, true);
            return;
        }

        auto& e = *line->event;
        e.event = incoming;
        e.kind = presented;
        e.port = 0;
        e.originalChannel = incoming.channel();
        e.originalNote = incoming.noteNumber();

        line->hasPending = true;
        line->kind = kind;
        line->isRelease = false;
        line->originalChannel = incoming.channel();
        line->originalNote = incoming.noteNumber();
        line->baseOffset = incoming.sampleOffset;
        line->baseChannel = incoming.channel();
        line->triggerChannel = kind == EventKind::note ? incoming.channel() : 0;
        line->triggerNote = kind == EventKind::note ? incoming.noteNumber() : 0;

        pushEventArgument (L, *line);
        runLine (*line, 1);
    }

    /** A note-off is not a separate event the script gets to decide about: where it
        goes was settled when the note started (NoteRouter), and on.release is a
        notification that may adjust release velocity and timing. */
    void dispatchRelease (lua_State* L, const MidiEvent& incoming)
    {
        const auto inChannel = incoming.channel();
        const auto inNote = incoming.noteNumber();

        setKeyDown (inChannel, inNote, false);
        releaseGatedNotes (inChannel, inNote, incoming.sampleOffset);

        NoteRouter::Route route {};
        auto letThrough = router.release (inChannel, inNote, route);
        auto outgoing = incoming;

        if (letThrough)
        {
            outgoing.setChannel (route.channel);
            outgoing.data1 = static_cast<uint8_t> (route.note);
        }
        else if (! route.active)
        {
            // A note-off for a note this node never saw is not its to swallow: an
            // all-notes-off sweep, or a key that was already down when the graph was
            // built, has to reach the host. Only a note the node dropped on the way in
            // has its note-off dropped with it -- and that one is `active`.
            letThrough = true;
            route.port = 0;
        }

        lua_getfield (L, lua_upvalueindex (handlersUpvalue), "release");

        const auto wantsHandler = route.active && lua_isfunction (L, -1);
        auto* line = wantsHandler ? acquireLine() : nullptr;

        if (line == nullptr)
        {
            lua_pop (L, 1);

            // With the pool empty the handler's adjustments are lost, but the
            // note-off itself was settled at note-on and goes out regardless.
            if (wantsHandler)
                warnCounted ("an event arrived while every line was busy, and went out unprocessed");

            if (letThrough)
                commitRelease (outgoing, route.port);

            return;
        }

        auto& e = *line->event;
        e.event = outgoing;
        e.kind = EventKind::release;
        e.port = route.port;
        e.originalChannel = inChannel;
        e.originalNote = inNote;
        e.down = false;
        e.routingReadOnly = true;
        e.held = runningBeat + toBeats (incoming.sampleOffset)
                   - noteOnBeat[(size_t) inChannel - 1][(size_t) inNote];

        line->hasPending = true;
        line->kind = EventKind::release;
        line->isRelease = true;
        line->routeLetThrough = letThrough;
        line->originalChannel = inChannel;
        line->originalNote = inNote;
        line->baseOffset = incoming.sampleOffset;
        line->baseChannel = inChannel;
        line->triggerChannel = 0;
        line->triggerNote = 0;

        pushEventArgument (L, *line);
        runLine (*line, 1);
    }

    /** The line's own event object, taken from the registry table the pool lives in,
        so no second reference has to be kept anywhere. */
    void pushEventArgument (lua_State* L, const Line& line)
    {
        pushLineObject (L, line, 2);
    }

    void pushSignalArgument (lua_State* L, const Line& line)
    {
        pushLineObject (L, line, 3);
    }

    void pushNoteEndArgument (lua_State* L, const Line& line)
    {
        pushLineObject (L, line, 4);
    }

    /** One of the objects belonging to this line: the pool anchors five slots each. */
    void pushLineObject (lua_State* L, const Line& line, lua_Integer slot)
    {
        const auto index = static_cast<lua_Integer> (&line - linePool.data());

        lua_rawgeti (L, LUA_REGISTRYINDEX, lineAnchor);
        lua_rawgeti (L, -1, index * 4 + slot);
        lua_remove (L, -2);
    }

    void beginHandling (const MidiEvent& event, int triggerChannel, int triggerNote) noexcept
    {
        currentBaseOffset = event.sampleOffset;
        currentChannel = event.channel();
        currentTriggerChannel = triggerChannel;
        currentTriggerNote = triggerNote;
    }

    void endHandling() noexcept
    {
        currentTriggerChannel = 0;
        currentBaseOffset = 0;
        currentChannel = 1;
    }

    //==============================================================================
    void runTransportCallbacks (const ProcessContext& ctx)
    {
        const auto playing = ctx.transport.isPlaying;
        const auto ppq = ctx.transport.ppqPosition;

        auto relocated = false;

        if (playing && wasPlaying && lastBlockHadTempo)
        {
            const auto expected = lastPpq + lastBlockBeats;
            relocated = std::fabs (ppq - expected) > 0.25;
        }

        if (resetRequested || relocated || (wasPlaying && ! playing))
        {
            resetRequested = false;

            // A line resting until bar 5 has no answer when the playhead jumps to bar
            // 9, and neither has a note it was holding down.
            killAllLines();
            dropScheduled();
            dropRamps();
            flushOwedNotes();
            callSimpleHandler ("reset");
        }

        // Moved on before anything that runs script: the relocation test above is the
        // last reader of the previous block's position, and a part starting below asks
        // `now` for this one -- a grid loop has to know whether it began on a grid point.
        lastPpq = ppq;
        lastBlockHadTempo = samplesPerBeat > 0.0;
        lastBlockBeats = lastBlockHadTempo ? ctx.numSamples / samplesPerBeat : 0.0;

        if (playing && ! wasPlaying)
            callSimpleHandler ("start");

        // After on.start, so a part may read what it set up. The flag rather than the
        // start edge, because a relocate kills every line while the transport keeps
        // running -- a declared part comes back, from the top, at the new position.
        if (playing && ! partsRunning)
        {
            partsRunning = true;
            startParts();
        }

        wasPlaying = playing;
    }

    /** Starts every declared part, in declaration order. The order is part of the
        patch: parts draw from the node's one random sequence, so a bounce repeats
        only if they start the same way every time. Each runs as a named line, which
        is what makes stop("bass") and running("bass") see it. */
    void startParts()
    {
        const auto count = static_cast<lua_Integer> (lua_rawlen (state, partOrderIndex));

        for (lua_Integer i = 1; i <= count; ++i)
        {
            if (runtimeFailed.load (std::memory_order_relaxed))
                return;

            auto* line = acquireLine();

            if (line == nullptr)
                return;   // acquireLine already said why

            lua_rawgeti (state, partOrderIndex, i);
            std::strncpy (line->name.data(), lua_tostring (state, -1), line->name.size() - 1);

            lua_gettable (state, partsIndex);   // pops the name, pushes the function

            line->hasPending = false;
            line->baseOffset = 0;
            line->baseChannel = 1;
            line->triggerChannel = 0;
            line->triggerNote = 0;

            currentBaseOffset = 0;
            runLine (*line, 0);
        }
    }

    /** Several inlets are one stream in time, the way several MIDI inputs are. Which
        inlet a signal arrived on is what tells the script what it is about, so unlike
        the MIDI merge this one keeps it -- the graph runner stamped it while gathering. */
    void gatherSignals (NodeIO& io)
    {
        mergedSignals.clear();

        for (size_t port = 0; port < io.getNumInlets(); ++port)
            if (const auto* buffer = io.signalIn (port))
                for (const auto& s : *buffer)
                    mergedSignals.add (s);

        mergedSignals.sortByTime();

        if (mergedSignals.didOverflow())
            warnCounted ("more signals arrived at once than the node can take in");
    }

    void fireSignal (const SignalEvent& s)
    {
        lua_getfield (state, handlersIndex, "signal");

        if (! lua_isfunction (state, -1))
        {
            lua_pop (state, 1);
            return;
        }

        auto* line = acquireLine();

        if (line == nullptr)
        {
            lua_pop (state, 1);
            return;
        }

        pushSignalArgument (state, *line);

        lua_rawgeti (state, inletNamesIndex, static_cast<lua_Integer> (s.inlet) + 1);
        lua_setfield (state, -2, "inlet");

        // Where it came from, in the sender's own words: which node, and which of its
        // outlets. The inlet is what this node calls the port it arrived on; these two are
        // what the other end calls itself, and they are what several senders -- or several
        // outlets of one sender -- on a single inlet are told apart by.
        lua_rawgeti (state, senderNamesIndex, static_cast<lua_Integer> (s.sender) + 1);
        lua_setfield (state, -2, "from");

        lua_rawgeti (state, senderOutletsIndex, static_cast<lua_Integer> (s.sender) + 1);
        lua_rawgeti (state, -1, static_cast<lua_Integer> (s.outlet) + 1);
        lua_setfield (state, -3, "outlet");
        lua_pop (state, 1);

        lua_pushnumber (state, s.value);
        lua_setfield (state, -2, "value");

        lua_pushnumber (state, samplesPerBeat > 0.0 ? s.sampleOffset / samplesPerBeat : 0.0);
        lua_setfield (state, -2, "at");

        currentBaseOffset = s.sampleOffset;
        runPlainLine (*line, 1);
    }

    static int luaFillNoteEnd (lua_State* L)
    {
        const auto* ended = static_cast<const EndedNote*> (lua_touserdata (L, 2));

        lua_pushstring (L, ended->tag.data());
        lua_setfield (L, 1, "tag");

        const struct { const char* key; lua_Integer value; } numbers[] = {
            { "pitch", ended->note }, { "chan", ended->channel }, { "port", ended->port },
        };

        for (const auto& number : numbers)
        {
            lua_pushinteger (L, number.value);
            lua_setfield (L, 1, number.key);
        }

        lua_pushstring (L, noteEndName (ended->why));
        lua_setfield (L, 1, "why");
        return 0;
    }

    /** The tagged notes that ended during this block and have not been announced yet, in
        the order they ended. Answers whether it ran anything, which is what tells the
        caller to go looking for ends the handlers have just created.

        The read cursor is separate from the write cursor and neither is reset here: what
        bounds the rounds is the queue filling up over the whole block, so emptying it
        would be removing the only thing that makes the loop finite. */
    bool runNoteEndCallbacks()
    {
        auto ran = false;

        for (; endedDrained < endedCount; ++endedDrained)
        {
            if (runtimeFailed.load (std::memory_order_relaxed))
                break;

            lua_getfield (state, handlersIndex, "note_end");

            if (! lua_isfunction (state, -1))
            {
                lua_pop (state, 1);
                break;
            }

            auto* line = acquireLine();

            if (line == nullptr)
            {
                lua_pop (state, 1);
                break;
            }

            // Read before the handler runs: it may push onto the queue, and while that
            // cannot move this entry, the copy says so without the reader having to know.
            const auto ended = endedNotes[endedDrained];

            pushNoteEndArgument (state, *line);

            lua_pushcfunction (state, &ScriptNode::luaFillNoteEnd);
            lua_pushvalue (state, -2);
            lua_pushlightuserdata (state, const_cast<EndedNote*> (&ended));

            if (lua_pcall (state, 2, 0, 0) != LUA_OK)
            {
                reportRuntimeFailure();
                lua_pop (state, 3);
                releaseLine (*line);
                break;
            }

            currentBaseOffset = ended.offset;
            runPlainLine (*line, 1, ended.channel);
            ran = true;
        }

        return ran;
    }

    /** The honest escape hatch: once per block, for whatever the named callbacks do
        not cover. It gets the same transport table everything else reads. */
    void runBlockCallback()
    {
        lua_getfield (state, handlersIndex, "block");

        if (! lua_isfunction (state, -1))
        {
            lua_pop (state, 1);
            return;
        }

        // The same one-line rule as on.step: on.block is a clock, and while its
        // last call is still alive -- or resting across this block -- the clock waits.
        if (blockLine != nullptr || runningBeat < blockBusyUntil - 1.0e-9)
        {
            lua_pop (state, 1);
            return;
        }

        auto* line = acquireLine();

        if (line == nullptr)
        {
            lua_pop (state, 1);
            return;
        }

        blockLine = line;
        lua_pushvalue (state, transportIndex);

        currentBaseOffset = 0;
        runPlainLine (*line, 1);
    }

    /** Says each thing once. Keyed by the message itself -- they are all string
        literals -- because a single flag for all of them meant that hitting the line
        ceiling once silenced the note ceiling, the starvation report and the schedule
        overflow for the life of the node. For a mistake that is the same mistake
        every time, once is right; an ongoing condition goes through warnCounted. */
    void warnOnce (const char* message)
    {
        for (auto& said : warnings)
        {
            if (said == message)
                return;

            if (said == nullptr)
            {
                said = message;
                log.push (message);
                return;
            }
        }
    }

    /** For conditions rather than mistakes: something that keeps happening is not
        served by being said once at bar 3 and never again. The first occurrence is
        reported at once; from there the message repeats every few beats with a count
        of how often the condition recurred, so the console shows it is still going
        on without drowning in it. */
    void warnCounted (const char* message)
    {
        for (auto& entry : counted)
        {
            if (entry.message == nullptr)
            {
                entry = { message, 0, runningBeat };
                log.push (message);
                return;
            }

            if (entry.message != message)
                continue;

            ++entry.recurrences;

            if (runningBeat - entry.reportedAt < countedReportBeats)
                return;

            std::array<char, LogRing::slotSize> text {};
            std::snprintf (text.data(), text.size(), "%s (%u times since last said)",
                           message, entry.recurrences);
            log.push (text.data());

            entry.recurrences = 0;
            entry.reportedAt = runningBeat;
            return;
        }
    }

    /** on.start and on.reset. Like everything else they run as a line, which is what
        lets a generative patch start one from on.start and rest inside it. */
    void callSimpleHandler (const char* name)
    {
        lua_getfield (state, handlersIndex, name);

        if (! lua_isfunction (state, -1))
        {
            lua_pop (state, 1);
            return;
        }

        startPlainLine (0);
    }

    /** Starts a line for a handler with no event to commit. The handler and its
        arguments are already on the stack. */
    void startPlainLine (int numArguments)
    {
        auto* line = acquireLine();

        if (line == nullptr)
        {
            lua_pop (state, numArguments + 1);
            return;
        }

        runPlainLine (*line, numArguments);
    }

    /** A line with no incoming event behind it, once its arguments are on the stack.
        Split from startPlainLine because on.signal has to fill the line's own object,
        which means having the line before the argument is pushed.

        `channel` is what an emitter with no `chan` of its own uses. Only on.note_end has
        an answer worth giving: what it is about is a note, and one that was sounding on a
        channel. The rest are about the node, not about a voice, and 1 is as good as it
        gets. Either way `triggerChannel` stays 0, so `dur = "gate"` inside one of these
        fails with the message it already has. */
    void runPlainLine (Line& line, int numArguments, int channel = 1)
    {
        line.hasPending = false;
        line.baseOffset = currentBaseOffset;
        line.baseChannel = channel;
        line.triggerChannel = 0;
        line.triggerNote = 0;

        runLine (line, numArguments);
    }

    //==============================================================================
    // Notes the script emitted. The engine owns their note-offs, which is what makes a
    // generated note structurally unable to hang.

    bool oweNote (int channel, int note, int port, int32_t samplesLeft,
                  int triggerChannel, int triggerNote, int32_t startsIn, uint32_t serial,
                  const Tag& tag) noexcept
    {
        for (auto& owed : owedNotes)
        {
            if (owed.active)
                continue;

            owed = { true, channel, note, port, samplesLeft, triggerChannel, triggerNote,
                     startsIn, serial, tag };
            return true;
        }

        return false;
    }

    /** Remembers that a tagged note ended, for the drain at the end of the block. An
        untagged note -- the common case -- records nothing and calls nothing. */
    void noteEnded (const OwedNote& owed, int32_t offset, NoteEnd why) noexcept
    {
        if (owed.tag[0] == '\0')
            return;

        if (endedCount >= maxEndedNotes)
        {
            warnOnce ("more tagged notes ended at once than on.note_end will be told about");
            return;
        }

        endedNotes[endedCount++] = { owed.tag, owed.channel, owed.note, owed.port, offset, why };
    }

    /** Whether the note actually sounded. One whose note-on was still waiting its turn
        never did, and cancelling it is the whole of its story: there is no note-off to
        send and, for on.note_end, no ending to announce. */
    bool emitNoteOff (const OwedNote& owed, int offset)
    {
        if (cancelParkedNoteOn (owed.channel, owed.note, offset, false, owed.serial))
            return false;

        add (MidiEvent::noteOff (owed.channel, owed.note, 0, offset), owed.port);
        return true;
    }

    /** Ends the notes whose duration ran out during this block, runs the handlers of the
        ones that were named, and moves the rest a block closer to their own end.

        In rounds, because a note-end handler may emit a note short enough to end inside
        what is left of the same block, and that end has to be found before the block is
        advanced past it -- otherwise its note-off arrives a block late. Each round runs at
        least one handler to continue, and a block has room for only so many of those, so
        it stops. The gate ends and the emit.note_off ends of this block are already in the
        queue, which is why the drain comes first. */
    void releaseDueNotes (int numSamples)
    {
        do
        {
            endDueNotes (numSamples);
        }
        while (runNoteEndCallbacks());

        for (auto& owed : owedNotes)
        {
            if (! owed.active)
                continue;

            if (owed.samplesLeft >= 0)
                owed.samplesLeft -= numSamples;

            if (owed.startsIn > 0)
                owed.startsIn -= numSamples;
        }
    }

    void endDueNotes (int numSamples)
    {
        if (numSamples <= 0)
            return;

        for (auto& owed : owedNotes)
        {
            if (! owed.active || owed.samplesLeft < 0 || owed.samplesLeft >= numSamples)
                continue;

            if (emitNoteOff (owed, owed.samplesLeft))
                noteEnded (owed, owed.samplesLeft, NoteEnd::duration);

            owed = OwedNote {};
        }
    }

    /** dur = "gate": the generated note ends when the note that produced it does. */
    void releaseGatedNotes (int triggerChannel, int triggerNote, int offset)
    {
        for (auto& owed : owedNotes)
        {
            if (! owed.active || owed.samplesLeft >= 0)
                continue;

            if (owed.triggerChannel == triggerChannel && owed.triggerNote == triggerNote)
            {
                if (emitNoteOff (owed, offset))
                    noteEnded (owed, offset, NoteEnd::gate);

                owed = OwedNote {};
            }
        }
    }

    /** Everything the script is holding, let go of at once: a reset, a transport stop, a
        relocation, a failure. `on.note_end` deliberately does not fire from here -- every
        resting line has just been killed without ceremony, and a handler that ran here
        would be the one thing in the node that survives a reset. No note finished playing;
        the music stopped, and `on.reset` is where that is answered. */
    void flushOwedNotes()
    {
        for (auto& owed : owedNotes)
        {
            if (! owed.active)
                continue;

            emitNoteOff (owed, 0);
            owed = OwedNote {};
        }
    }

    //==============================================================================
    // Lua-facing helpers.

    static int luaNoteNumber (lua_State* L)
    {
        lua_pushinteger (L, toPitch (L, 1, "note_number()"));
        return 1;
    }

    static int luaNoteName (lua_State* L)
    {
        std::array<char, 8> name {};
        formatNoteName (toPitch (L, 1, "note_name()"), name.data(), name.size());
        lua_pushstring (L, name.data());
        return 1;
    }

    /** Wall-clock into beats, which needs a tempo -- and there is none while the node is
        being built. Answering anyway is the trap this refuses: before `prepare` the
        conversion is against a placeholder, and `ms(223)` comes back as a five-figure
        number of beats that looks like a length and is not one. */
    static double beatsPerSample (lua_State* L, const char* name)
    {
        auto* self = fromState (L);

        if (! self->tempoKnown)
            luaL_error (L, "%s has no tempo to convert with here: the top level runs while the node "
                           "is built, before the host has said anything. Ask for it where it is "
                           "used -- in a handler, in a part, or in a division for every()", name);

        return self->samplesPerBeat > 0.0 ? 1.0 / self->samplesPerBeat : 0.0;
    }

    static int luaMilliseconds (lua_State* L)
    {
        auto* self = fromState (L);
        const auto perSample = beatsPerSample (L, "ms()");
        lua_pushnumber (L, luaL_checknumber (L, 1) * 0.001 * self->sampleRate * perSample);
        return 1;
    }

    static int luaSeconds (lua_State* L)
    {
        auto* self = fromState (L);
        const auto perSample = beatsPerSample (L, "sec()");
        lua_pushnumber (L, luaL_checknumber (L, 1) * self->sampleRate * perSample);
        return 1;
    }

    static int luaRandom (lua_State* L)
    {
        auto& rng = fromState (L)->rng;
        const auto arguments = lua_gettop (L) - 1;   // argument 1 is the random table itself

        if (arguments <= 0)
        {
            lua_pushnumber (L, rng.nextDouble());
            return 1;
        }

        const auto first = static_cast<int> (std::lround (luaL_checknumber (L, 2)));

        if (arguments == 1)
        {
            lua_pushinteger (L, rng.nextInt (1, first));
            return 1;
        }

        lua_pushinteger (L, rng.nextInt (first, static_cast<int> (std::lround (luaL_checknumber (L, 3)))));
        return 1;
    }

    static int luaRandomSeed (lua_State* L)
    {
        // Both random.seed(n) and random:seed(n) reach here; the table argument, if
        // there is one, is simply not a number.
        const auto index = lua_isnumber (L, 1) ? 1 : 2;
        fromState (L)->rng.reseed (static_cast<uint64_t> (luaL_checkinteger (L, index)));
        return 0;
    }

    //==============================================================================
    /** Which of several rolls a biased draw keeps. */
    enum class Bias { low, high, mid };

    /** Rolls `rolls` times and keeps one of them. The lowest of several draws leans on the
        bottom of the range and the highest on the top; their mean is the bell, because
        averaging uniform draws is what makes one. More rolls, more lean. */
    static double biasedUnit (Rng& rng, Bias bias, int rolls) noexcept
    {
        auto lowest = 1.0;
        auto highest = 0.0;
        auto total = 0.0;

        for (int i = 0; i < rolls; ++i)
        {
            const auto roll = rng.nextDouble();

            lowest = std::min (lowest, roll);
            highest = std::max (highest, roll);
            total += roll;
        }

        if (bias == Bias::low)
            return lowest;

        if (bias == Bias::high)
            return highest;

        return total / static_cast<double> (rolls);
    }

    /** A draw in [0, 1) onto [lo, hi], every integer given the same width of the line.
        The arithmetic is in double because a range spanning most of int -- which a script
        is free to ask for -- overflows the width of one. */
    static int biasedInt (double unit, int lo, int hi) noexcept
    {
        if (hi <= lo)
            return lo;

        const auto span = static_cast<double> (hi) - static_cast<double> (lo) + 1.0;
        return static_cast<int> (static_cast<double> (lo) + std::min (unit * span, span - 1.0));
    }

    /** `random.low`, `random.high` and `random.mid` are `random` with a lean: same three
        call shapes, one optional word after them for how far it leans. "soft" rolls twice
        and "strong" three times, so a script that wants a different weighting only has to
        learn the one extra word. */
    static int randomBiased (lua_State* L, Bias bias)
    {
        // random.low(...) and random:low(...) both arrive here, and only the second
        // carries the table -- nothing else that may be passed is one.
        const auto first = lua_istable (L, 1) ? 2 : 1;
        auto last = lua_gettop (L);
        auto rolls = 2;

        // `last >= first` before anything reads it: called with no arguments at all, last
        // is 0, and index 0 is not bounds-checked -- it reads the slot above the top,
        // which holds whatever the last call at this depth left there. A `type("hello")`
        // on the line above is enough to make random.low() find the string "string" and
        // refuse it as a strength.
        if (last >= first && lua_type (L, last) == LUA_TSTRING)
        {
            const auto* strength = lua_tostring (L, last);

            if (std::strcmp (strength, "strong") == 0)
                rolls = 3;
            else if (std::strcmp (strength, "soft") != 0)
                return luaL_error (L, "'%s' is not a strength: a biased draw is \"soft\" or \"strong\"",
                                   strength);

            --last;
        }

        const auto numbers = last - first + 1;

        if (numbers <= 0)
        {
            lua_pushnumber (L, biasedUnit (fromState (L)->rng, bias, rolls));
            return 1;
        }

        const auto bound = static_cast<int> (std::lround (luaL_checknumber (L, first)));

        // One number counts from 1 the way random(n) does; two are the range themselves.
        const auto lo = numbers == 1 ? 1 : bound;
        const auto hi = numbers == 1 ? bound
                                     : static_cast<int> (std::lround (luaL_checknumber (L, first + 1)));

        lua_pushinteger (L, biasedInt (biasedUnit (fromState (L)->rng, bias, rolls), lo, hi));
        return 1;
    }

    static int luaRandomLow  (lua_State* L) { return randomBiased (L, Bias::low); }
    static int luaRandomHigh (lua_State* L) { return randomBiased (L, Bias::high); }
    static int luaRandomMid  (lua_State* L) { return randomBiased (L, Bias::mid); }

    /** A pitch, however it was written. A number passes through, a name is parsed. */
    static int toPitch (lua_State* L, int index, const char* what)
    {
        if (lua_type (L, index) == LUA_TSTRING)
        {
            int number = 0;

            if (! parseNoteName (lua_tostring (L, index), number))
                return luaL_error (L, "'%s' is not a note name", lua_tostring (L, index));

            return number;
        }

        int isNumber = 0;
        const auto value = lua_tonumberx (L, index, &isNumber);

        if (isNumber == 0)
            return luaL_error (L, "%s wants a note number or a note name", what);

        return static_cast<int> (MidiEvent::clamp7 (static_cast<int> (std::lround (value))));
    }

    //==============================================================================
    // The event object. One per node, reused, so a handler never allocates.

    static int luaEventIndex (lua_State* L)
    {
        auto* self = fromState (L);
        const auto& e = *static_cast<const ScriptEvent*> (lua_touserdata (L, 1));
        const auto* key = lua_type (L, 2) == LUA_TSTRING ? lua_tostring (L, 2) : "";

        const auto number = [L] (double value) { lua_pushnumber (L, value); return 1; };

        if (std::strcmp (key, "chan") == 0)
            return number (e.kind == EventKind::release ? e.originalChannel : e.event.channel());

        if (std::strcmp (key, "at") == 0)
            return number (self->toBeats (e.event.sampleOffset));

        if (std::strcmp (key, "port") == 0)
            return number (e.port);

        switch (e.kind)
        {
            case EventKind::note:
                if (std::strcmp (key, "pitch") == 0) return number (e.event.noteNumber());
                if (std::strcmp (key, "vel") == 0)   return number (e.event.velocity());
                // The one field of a committed snapshot that stays live: whether the
                // key is still held is a question about now, not about then.
                if (std::strcmp (key, "down") == 0)
                {
                    lua_pushboolean (L, e.committed ? self->isKeyDown (e.originalChannel, e.originalNote)
                                                    : e.down);
                    return 1;
                }
                break;

            case EventKind::release:
                if (std::strcmp (key, "pitch") == 0) return number (e.originalNote);
                if (std::strcmp (key, "vel") == 0)   return number (e.event.velocity());
                if (std::strcmp (key, "held") == 0)  return number (e.held);
                break;

            case EventKind::cc:
                if (std::strcmp (key, "number") == 0) return number (e.event.ccNumber());
                if (std::strcmp (key, "value") == 0)  return number (e.event.ccValue());
                break;

            case EventKind::bend:
                if (std::strcmp (key, "value") == 0) return number (e.event.pitchBendValue() - 8192);
                break;

            case EventKind::touch:
                if (std::strcmp (key, "value") == 0)
                    return number (e.event.type() == MidiType::polyPressure ? e.event.data2 : e.event.data1);

                if (std::strcmp (key, "pitch") == 0)
                {
                    if (e.event.type() != MidiType::polyPressure)
                        return 0;   // channel pressure has no pitch, and does not pretend to

                    return number (e.event.data1);
                }
                break;

            case EventKind::program:
                if (std::strcmp (key, "number") == 0) return number (e.event.data1);
                break;

            case EventKind::other:
                if (std::strcmp (key, "status") == 0) return number (e.event.status);
                if (std::strcmp (key, "data1") == 0)  return number (e.event.data1);
                if (std::strcmp (key, "data2") == 0)  return number (e.event.data2);
                break;
        }

        return 0;   // nil: `n.velocity` fails on the next line rather than here
    }

    /** The event said the way somebody would say it out loud, for `log(n)`. It reads
        the fields the handler is holding rather than the bytes: a release says the
        pitch it was keyed by, which is the one that came in, and not where the note-on
        was moved to. */
    static int luaEventToString (lua_State* L)
    {
        const auto& e = *static_cast<const ScriptEvent*> (lua_touserdata (L, 1));

        std::array<char, 8> name {};

        const auto channel = e.kind == EventKind::release ? e.originalChannel : e.event.channel();
        const auto named = [&name] (int pitch)
        {
            formatNoteName (pitch, name.data(), name.size());
            return name.data();
        };

        switch (e.kind)
        {
            case EventKind::note:
                lua_pushfstring (L, "note %s vel %d ch %d", named (e.event.noteNumber()),
                                 e.event.velocity(), channel);
                break;

            case EventKind::release:
                lua_pushfstring (L, "release %s vel %d ch %d", named (e.originalNote),
                                 e.event.velocity(), channel);
                break;

            case EventKind::cc:
                lua_pushfstring (L, "cc %d value %d ch %d", e.event.ccNumber(),
                                 e.event.ccValue(), channel);
                break;

            case EventKind::bend:
                lua_pushfstring (L, "bend %d ch %d", e.event.pitchBendValue() - 8192, channel);
                break;

            case EventKind::touch:
                // Channel pressure has no pitch, and the line does not pretend it has one.
                if (e.event.type() == MidiType::polyPressure)
                    lua_pushfstring (L, "touch %s value %d ch %d", named (e.event.data1),
                                     e.event.data2, channel);
                else
                    lua_pushfstring (L, "touch value %d ch %d", e.event.data1, channel);
                break;

            case EventKind::program:
                lua_pushfstring (L, "program %d ch %d", e.event.data1, channel);
                break;

            case EventKind::other:
                lua_pushfstring (L, "event %d %d %d ch %d", e.event.status,
                                 e.event.data1, e.event.data2, channel);
                break;
        }

        return 1;
    }

    static int luaEventNewIndex (lua_State* L)
    {
        auto* self = fromState (L);
        auto& e = *static_cast<ScriptEvent*> (lua_touserdata (L, 1));
        const auto* key = lua_type (L, 2) == LUA_TSTRING ? lua_tostring (L, 2) : "";

        // Once a rest has committed the event it has left, so what the line holds is
        // a snapshot: writing to it is a mistake worth naming rather than a change
        // nobody will ever hear.
        if (e.committed)
            return luaL_error (L, "the event was committed at the rest, so it cannot be changed now");

        const auto integer = [L] { return static_cast<int> (std::lround (luaL_checknumber (L, 3))); };

        if (std::strcmp (key, "at") == 0)
        {
            const auto offset = static_cast<int32_t> (std::lround (luaL_checknumber (L, 3) * self->samplesPerBeat));
            e.event.sampleOffset = offset < 0 ? 0 : offset;
            return 0;
        }

        if (std::strcmp (key, "chan") == 0)
        {
            if (e.routingReadOnly)
                return self->warnReadOnly ("chan");

            e.event.setChannel (integer());
            return 0;
        }

        // Which output an event leaves by is routing, like its channel: settled at
        // note-on so that the note-off cannot take a different way out.
        if (std::strcmp (key, "port") == 0)
        {
            if (e.routingReadOnly)
                return self->warnReadOnly ("port");

            e.port = self->checkPort (L, static_cast<double> (integer()));
            return 0;
        }

        switch (e.kind)
        {
            case EventKind::note:
                if (std::strcmp (key, "pitch") == 0) { e.event.setNoteNumber (toPitch (L, 3, "pitch")); return 0; }

                // A note-on with velocity 0 is a note-off, so the floor is 1: silencing
                // a note is `return false`, not a velocity.
                if (std::strcmp (key, "vel") == 0) { e.event.setVelocity (std::max (1, integer())); return 0; }
                break;

            case EventKind::release:
                if (std::strcmp (key, "pitch") == 0) return self->warnReadOnly ("pitch");
                if (std::strcmp (key, "vel") == 0)   { e.event.setVelocity (integer()); return 0; }
                if (std::strcmp (key, "held") == 0)  return self->warnReadOnly ("held");
                break;

            case EventKind::cc:
                if (std::strcmp (key, "number") == 0) { e.event.data1 = MidiEvent::clamp7 (integer()); return 0; }
                if (std::strcmp (key, "value") == 0)  { e.event.data2 = MidiEvent::clamp7 (integer()); return 0; }
                break;

            case EventKind::bend:
                if (std::strcmp (key, "value") == 0) { e.event.setPitchBendValue (integer() + 8192); return 0; }
                break;

            case EventKind::touch:
                if (std::strcmp (key, "value") == 0)
                {
                    (e.event.type() == MidiType::polyPressure ? e.event.data2 : e.event.data1)
                        = MidiEvent::clamp7 (integer());
                    return 0;
                }

                if (std::strcmp (key, "pitch") == 0)
                {
                    if (e.event.type() != MidiType::polyPressure)
                        return luaL_error (L, "channel pressure has no pitch");

                    e.event.data1 = MidiEvent::clamp7 (toPitch (L, 3, "pitch"));
                    return 0;
                }
                break;

            case EventKind::program:
                if (std::strcmp (key, "number") == 0) { e.event.data1 = MidiEvent::clamp7 (integer()); return 0; }
                break;

            case EventKind::other:
                if (std::strcmp (key, "status") == 0) { e.event.status = static_cast<uint8_t> (integer()); return 0; }
                if (std::strcmp (key, "data1") == 0)  { e.event.data1 = MidiEvent::clamp7 (integer()); return 0; }
                if (std::strcmp (key, "data2") == 0)  { e.event.data2 = MidiEvent::clamp7 (integer()); return 0; }
                break;
        }

        return luaL_error (L, "an %s event has no field called '%s'", callbackName (e.kind), key);
    }

    /** Routing settled at note-on and cannot be changed here: doing so would be a
        request for a stuck note. Said once, then ignored, rather than aborting the
        script over it. */
    int warnReadOnly (const char* field)
    {
        if (! warnedAboutReadOnly)
        {
            warnedAboutReadOnly = true;

            std::array<char, LogRing::slotSize> line {};
            std::snprintf (line.data(), line.size(),
                           "on.release: '%s' was settled at note-on and cannot be changed", field);
            log.push (line.data());
        }

        return 0;
    }

    //==============================================================================
    // Emitting.

    static int luaEmit (lua_State* L)
    {
        auto* self = fromState (L);
        const auto kind = static_cast<EmitKind> (lua_tointeger (L, lua_upvalueindex (1)));

        if (! lua_istable (L, 1))
            return luaL_error (L, "%s wants a table", emitterName (kind));

        if (self->currentIo == nullptr)
            return luaL_error (L, "%s only works while the script is handling something", emitterName (kind));

        self->emitEvent (L, kind);
        return 0;
    }

    //==============================================================================
    /** `emit.signal { outlet = "echoed", value = 1 }`.

        The outlet is named rather than numbered, like everything else in this API, and
        `value` defaults to 1 so that a bare `emit.signal { outlet = "gate" }` is a
        trigger and reads like one. Nothing here can reach the MIDI stream: the value
        lands in the node's outlet buffer, which only a signal cable is wired to. */
    static int luaEmitSignal (lua_State* L)
    {
        auto* self = fromState (L);

        if (! lua_istable (L, 1))
            return luaL_error (L, "emit.signal wants a table");

        if (self->currentIo == nullptr)
            return luaL_error (L, "emit.signal only works while the script is handling something");

        static const char* const allowed[] = { "outlet", "value", "at", nullptr };
        checkKeysAgainst (L, "emit.signal", allowed);

        const auto outlet = self->checkOutlet (L, "emit.signal");
        const auto atBeats = numberField (L, "at", 0.0);

        if (atBeats < 0.0 || atBeats > maxLookaheadBeats)
        {
            const NumberText asked { atBeats };
            const NumberText limit { maxLookaheadBeats };

            return luaL_error (L, "emit.signal: at is %s beats, which is outside the %s beats "
                                  "the engine schedules ahead", asked.get(), limit.get());
        }

        SignalEvent signal;
        signal.value = numberField (L, "value", 1.0);
        signal.sampleOffset = self->currentBaseOffset
                            + static_cast<int32_t> (std::lround (atBeats * self->samplesPerBeat));
        signal.outlet = static_cast<uint8_t> (outlet);

        self->addSignal (signal);
        return 0;
    }

    /** The signal counterpart of add(): out now, or held by the node until it is due. */
    void addSignal (const SignalEvent& signal)
    {
        if (currentIo == nullptr)
            return;

        if (blockSamples <= 0 || signal.sampleOffset < blockSamples)
        {
            if (auto* out = currentIo->signalOut (static_cast<size_t> (signal.outlet)))
                if (! out->add (signal))
                    warnCounted ("more signals were sent in one block than an outlet can carry");

            return;
        }

        for (auto& entry : scheduledSignals)
        {
            if (entry.active)
                continue;

            entry = { signal, signal.sampleOffset, true };
            return;
        }

        warnCounted ("the script has scheduled more signals at once than the engine will hold");
    }

    /** An outlet the node does not have is a mistake in the script, the same way a port
        it does not have is. Absent means the first one, which is the only one most
        nodes have. The outlet names are the caller's first upvalue, so `emit.signal` and
        `ramp.signal` share this without either knowing about the other. */
    int checkOutlet (lua_State* L, const char* what)
    {
        lua_getfield (L, 1, "outlet");

        if (lua_isnil (L, -1))
        {
            lua_pop (L, 1);

            if (description.outlets.empty())
                luaL_error (L, "%s, but this node has no outlets: say what it "
                               "announces with node.outlets = { \"name\" }", what);

            return 0;
        }

        if (lua_type (L, -1) != LUA_TSTRING)
        {
            lua_pop (L, 1);
            luaL_error (L, "%s: outlet is the name of an outlet", what);
        }

        lua_gettable (L, lua_upvalueindex (1));

        if (! lua_isinteger (L, -1))
        {
            lua_pop (L, 1);
            lua_getfield (L, 1, "outlet");
            const auto* name = lua_tostring (L, -1);
            luaL_error (L, "this node has no outlet called '%s'", name != nullptr ? name : "?");
        }

        const auto index = static_cast<int> (lua_tointeger (L, -1));
        lua_pop (L, 1);
        return index;
    }

    /** Rejects any key an emitter does not know, given the list it does. */
    static void checkKeysAgainst (lua_State* L, const char* what, const char* const* allowed)
    {
        lua_pushnil (L);

        while (lua_next (L, 1) != 0)
        {
            lua_pop (L, 1);

            if (lua_type (L, -1) != LUA_TSTRING)
                luaL_error (L, "%s only takes named fields", what);

            const auto* key = lua_tostring (L, -1);
            auto known = false;

            for (const auto* const* name = allowed; *name != nullptr; ++name)
                known = known || std::strcmp (*name, key) == 0;

            if (! known)
                luaL_error (L, "%s has no field called '%s'", what, key);
        }
    }

    /** Rejects any key the emitter does not know. There is nothing to gain by guessing
        what `velocity` meant, and a default velocity would hide the typo for good. */
    static void checkKeys (lua_State* L, EmitKind kind)
    {
        const auto* const* allowed = emitKeys (kind);

        lua_pushnil (L);

        while (lua_next (L, 1) != 0)
        {
            lua_pop (L, 1);

            if (lua_type (L, -1) != LUA_TSTRING)
                luaL_error (L, "%s only takes named fields", emitterName (kind));

            const auto* key = lua_tostring (L, -1);
            auto known = false;

            for (const auto* const* name = allowed; *name != nullptr; ++name)
                known = known || std::strcmp (*name, key) == 0;

            if (! known)
                luaL_error (L, "%s has no field called '%s'", emitterName (kind), key);
        }
    }

    static bool hasField (lua_State* L, const char* key)
    {
        lua_getfield (L, 1, key);
        const auto present = ! lua_isnil (L, -1);
        lua_pop (L, 1);
        return present;
    }

    static double numberField (lua_State* L, const char* key, double fallback)
    {
        lua_getfield (L, 1, key);

        int isNumber = 0;
        const auto value = lua_tonumberx (L, -1, &isNumber);
        lua_pop (L, 1);

        return isNumber != 0 ? value : fallback;
    }

    /** An output the node does not have is a mistake in the script, not an event that
        quietly leaves by the first one. */
    int checkPort (lua_State* L, double value)
    {
        const auto port = static_cast<int> (std::lround (value));

        if (port < 0 || static_cast<size_t> (port) >= numOutputs)
            luaL_error (L, "port %d, but this node has %d output%s", port,
                        static_cast<int> (numOutputs), numOutputs == 1 ? "" : "s");

        return port;
    }

    void emitEvent (lua_State* L, EmitKind kind)
    {
        checkKeys (L, kind);

        const auto port = checkPort (L, numberField (L, "port", 0.0));

        const auto atBeats = numberField (L, "at", 0.0);

        if (atBeats < 0.0 || atBeats > maxLookaheadBeats)
        {
            const NumberText asked { atBeats };
            const NumberText limit { maxLookaheadBeats };

            luaL_error (L, "%s: at is %s beats, which is outside the %s beats the engine schedules ahead",
                        emitterName (kind), asked.get(), limit.get());
        }

        const auto offset = currentBaseOffset + static_cast<int32_t> (std::lround (atBeats * samplesPerBeat));

        // An emitter sends on one channel, so `all` -- which is 0, and the default of
        // every Channel() control -- means the channel of the event being handled,
        // the same as leaving `chan` out. Clamped, because everything downstream
        // assumes 1..16 and an owed note keyed by 0 would never be found again.
        auto channel = static_cast<int> (std::lround (numberField (L, "chan", currentChannel)));

        if (channel <= 0)
            channel = currentChannel;

        channel = std::clamp (channel, 1, 16);

        switch (kind)
        {
            case EmitKind::note:
            case EmitKind::noteOn:
            case EmitKind::noteOff:
                emitNote (L, kind, offset, channel, port);
                return;

            case EmitKind::cc:
                requireField (L, kind, "number");
                requireField (L, kind, "value");
                add (MidiEvent::controlChange (channel,
                                               static_cast<int> (std::lround (numberField (L, "number", 0.0))),
                                               static_cast<int> (std::lround (numberField (L, "value", 0.0))),
                                               offset),
                     port);
                return;

            case EmitKind::bend:
            {
                requireField (L, kind, "value");
                auto event = MidiEvent::make (MidiType::pitchBend, channel, 0, 0, offset);
                event.setPitchBendValue (static_cast<int> (std::lround (numberField (L, "value", 0.0))) + 8192);
                add (event, port);
                return;
            }

            case EmitKind::touch:
            {
                requireField (L, kind, "value");
                const auto value = static_cast<int> (std::lround (numberField (L, "value", 0.0)));

                if (hasField (L, "pitch"))
                {
                    lua_getfield (L, 1, "pitch");
                    const auto pitch = toPitch (L, lua_gettop (L), "pitch");
                    lua_pop (L, 1);
                    add (MidiEvent::make (MidiType::polyPressure, channel, pitch, value, offset), port);
                }
                else
                {
                    add (MidiEvent::make (MidiType::channelPressure, channel, value, 0, offset), port);
                }

                return;
            }

            case EmitKind::program:
                requireField (L, kind, "number");
                add (MidiEvent::make (MidiType::programChange, channel,
                                      static_cast<int> (std::lround (numberField (L, "number", 0.0))), 0, offset),
                     port);
                return;
        }
    }

    void emitNote (lua_State* L, EmitKind kind, int32_t offset, int channel, int port)
    {
        requireField (L, kind, "pitch");

        lua_getfield (L, 1, "pitch");
        const auto pitch = toPitch (L, lua_gettop (L), "pitch");
        lua_pop (L, 1);

        const auto velocity = static_cast<int> (std::lround (numberField (L, "vel", 80.0)));

        if (kind == EmitKind::noteOff)
        {
            // Whatever the script was holding at that pitch, it is not holding now. Only
            // what had begun by now has an ending to announce: a note-on still on its way
            // has not sounded, and telling on.note_end it is over would be the one thing
            // this handler could say that is not true. Asked of the note rather than of
            // the schedule, because a delay parks several note-ons at one pitch and
            // nothing outside the note itself can say which of them is meant.
            // Known edge case: clearing `owed` here does not cancel a still-parked future
            // note-on (`emit.note { at = ... }` followed by `emit.note_off` before it
            // sounds), which can leave that note-on sounding later without a paired off.
            for (auto& owed : owedNotes)
            {
                if (owed.active && owed.channel == channel && owed.note == pitch)
                {
                    if (owed.startsIn <= offset)
                        noteEnded (owed, offset, NoteEnd::off);

                    owed = OwedNote {};
                }
            }

            add (MidiEvent::noteOff (channel, pitch, MidiEvent::clamp7 (velocity), offset), port);
            return;
        }

        auto samplesLeft = int32_t { -1 };
        auto triggerChannel = 0;
        auto triggerNote = 0;
        Tag tag {};

        if (hasField (L, "tag"))
        {
            lua_getfield (L, 1, "tag");

            if (lua_type (L, -1) != LUA_TSTRING)
                luaL_error (L, "emit.note: tag is a name, so on.note_end can say which note ended");

            const auto* text = lua_tostring (L, -1);

            if (*text == '\0')
                luaL_error (L, "emit.note: tag is empty, and an unnamed note is one without a tag");

            // Truncating would be the one bad tag that is not an error, and it would make
            // two names that share a prefix the same name in on.note_end.
            if (std::strlen (text) >= tag.size())
                luaL_error (L, "emit.note: tag is longer than the %d characters a name has room for",
                            static_cast<int> (tag.size() - 1));

            std::strncpy (tag.data(), text, tag.size() - 1);
            lua_pop (L, 1);
        }

        if (kind == EmitKind::note)
        {
            lua_getfield (L, 1, "dur");

            if (lua_type (L, -1) == LUA_TSTRING)
            {
                if (std::strcmp (lua_tostring (L, -1), "gate") != 0)
                    luaL_error (L, "emit.note: dur is a note value, or \"gate\" to end with the note being handled");

                if (currentTriggerChannel == 0)
                    luaL_error (L, "emit.note: dur = \"gate\" needs a note to tie to, and there is none here");

                triggerChannel = currentTriggerChannel;
                triggerNote = currentTriggerNote;
            }
            else
            {
                int isNumber = 0;
                const auto duration = lua_tonumberx (L, -1, &isNumber);

                if (isNumber == 0)
                {
                    if (lua_isnil (L, -1))
                        luaL_error (L, "emit.note needs a dur -- the engine owns the note-off, so it has to know when");

                    // A dur that is there but is not a length is usually a name standing
                    // for something else where it is written -- on.step(sixteenth) shadows
                    // the note value of that name -- and "needs a dur" sends somebody
                    // looking for the line they have already written.
                    luaL_error (L, "emit.note: dur is a note value, and %s is not one",
                                luaL_typename (L, -1));
                }

                if (duration <= 0.0 || duration > maxLookaheadBeats)
                {
                    const NumberText asked { duration };

                    luaL_error (L, "emit.note: dur is %s beats, which is not a length the engine can schedule",
                                asked.get());
                }

                samplesLeft = offset + static_cast<int32_t> (std::lround (duration * samplesPerBeat));
            }

            lua_pop (L, 1);
        }

        // The note-on goes out last, once nothing between here and its end can fail.
        // Emitting it first and then raising on a bad `dur` left it sounding with
        // nobody left to stop it -- the one thing this emitter exists to prevent.
        const auto serial = nextNoteSerial++;

        if (nextNoteSerial == 0)   // a wrap after four billion notes still owes zero to nobody
            nextNoteSerial = 1;

        if (! oweNote (channel, pitch, port, samplesLeft, triggerChannel, triggerNote, offset,
                       serial, tag))
            luaL_error (L, "the script is holding %d notes at once, which is all there is room for",
                        static_cast<int> (maxOwedNotes));

        add (MidiEvent::noteOn (channel, pitch, std::max (1, velocity), offset), port, false, serial);
    }

    static void requireField (lua_State* L, EmitKind kind, const char* key)
    {
        if (! hasField (L, key))
            luaL_error (L, "%s needs a %s", emitterName (kind), key);
    }

    void add (const MidiEvent& event, int port, bool routed = false, uint32_t serial = 0)
    {
        if (currentIo == nullptr)
            return;

        if (blockSamples <= 0 || event.sampleOffset < blockSamples)
        {
            currentIo->out (static_cast<size_t> (port)).add (event);
            return;
        }

        for (auto& entry : scheduled)
        {
            if (entry.active)
                continue;

            entry = { event, event.sampleOffset, port, routed, true, serial };
            return;
        }

        warnCounted ("the script has scheduled more events at once than the engine will hold");
    }

    /** Lets out whatever came due during this block, and moves the rest a block closer
        to their own time. */
    void releaseScheduled (int numSamples)
    {
        for (auto& entry : scheduled)
        {
            if (! entry.active)
                continue;

            if (numSamples > 0 && entry.samplesLeft < numSamples)
            {
                auto event = entry.event;
                event.sampleOffset = entry.samplesLeft;

                if (currentIo != nullptr)
                    currentIo->out (static_cast<size_t> (entry.port)).add (event);

                entry.active = false;
            }
            else
            {
                entry.samplesLeft -= numSamples;
            }
        }
    }

    /** Lets out the signals that came due during this block, and moves the rest a block
        closer to their own time. */
    void releaseScheduledSignals (int numSamples)
    {
        for (auto& entry : scheduledSignals)
        {
            if (! entry.active)
                continue;

            if (numSamples > 0 && entry.samplesLeft < numSamples)
            {
                auto signal = entry.signal;
                signal.sampleOffset = entry.samplesLeft;

                if (currentIo != nullptr)
                    if (auto* out = currentIo->signalOut (static_cast<size_t> (signal.outlet)))
                        out->add (signal);

                entry.active = false;
            }
            else
            {
                entry.samplesLeft -= numSamples;
            }
        }
    }

    void dropScheduled() noexcept
    {
        for (auto& entry : scheduled)
            entry.active = false;

        for (auto& entry : scheduledSignals)
            entry.active = false;
    }

    //==============================================================================
    // Ramps: a controller that moves over time.

    static const char* rampName (RampKind kind) noexcept
    {
        switch (kind)
        {
            case RampKind::cc:     return "ramp.cc";
            case RampKind::bend:   return "ramp.bend";
            case RampKind::touch:  return "ramp.touch";
            case RampKind::signal: return "ramp.signal";
        }

        return "ramp";
    }

    /** The fields of the emitter it mirrors, plus the four that make it take time. */
    static const char* const* rampKeys (RampKind kind) noexcept
    {
        static const char* const cc[]     = { "number", "from", "to", "over", "curve",
                                              "chan", "port", "at", nullptr };
        static const char* const bend[]   = { "from", "to", "over", "curve",
                                              "chan", "port", "at", nullptr };
        static const char* const touch[]  = { "pitch", "from", "to", "over", "curve",
                                              "chan", "port", "at", nullptr };
        static const char* const signal[] = { "outlet", "from", "to", "over", "curve",
                                              "at", nullptr };

        switch (kind)
        {
            case RampKind::cc:     return cc;
            case RampKind::bend:   return bend;
            case RampKind::touch:  return touch;
            case RampKind::signal: return signal;
        }

        return cc;
    }

    static int luaRamp (lua_State* L)
    {
        auto* self = fromState (L);
        const auto kind = static_cast<RampKind> (lua_tointeger (L, lua_upvalueindex (2)));

        if (! lua_istable (L, 1))
            return luaL_error (L, "%s wants a table", rampName (kind));

        if (self->currentIo == nullptr)
            return luaL_error (L, "%s only works while the script is handling something", rampName (kind));

        if (self->inCurve)
            return luaL_error (L, "%s from inside a curve, which is arithmetic rather than "
                                  "a place to start things", rampName (kind));

        self->startRamp (L, kind);
        return 0;
    }

    void startRamp (lua_State* L, RampKind kind)
    {
        const auto* const what = rampName (kind);

        checkKeysAgainst (L, what, rampKeys (kind));

        if (! hasField (L, "to"))
            luaL_error (L, "%s needs a to -- a ramp is a journey, and that is where it ends", what);

        if (! hasField (L, "over"))
            luaL_error (L, "%s needs an over -- how long it takes is the whole of what a ramp adds", what);

        const auto overBeats = numberField (L, "over", 0.0);

        if (! (overBeats > 0.0) || overBeats > maxRampBeats)
        {
            const NumberText asked { overBeats };
            const NumberText limit { maxRampBeats };

            luaL_error (L, "%s: over is %s beats, and a ramp takes between nothing at all and %s",
                        what, asked.get(), limit.get());
        }

        const auto atBeats = numberField (L, "at", 0.0);

        if (atBeats < 0.0 || atBeats > maxLookaheadBeats)
        {
            const NumberText asked { atBeats };
            const NumberText limit { maxLookaheadBeats };

            luaL_error (L, "%s: at is %s beats, which is outside the %s beats the engine schedules ahead",
                        what, asked.get(), limit.get());
        }

        // What this ramp drives, which is also its name: starting a second one on the
        // same target replaces the first rather than fighting it.
        auto port = 0;
        auto channel = 1;
        auto number = 0;
        uint8_t outlet = 0;

        if (kind == RampKind::signal)
        {
            outlet = static_cast<uint8_t> (checkOutlet (L, what));
        }
        else
        {
            port = checkPort (L, numberField (L, "port", 0.0));

            channel = static_cast<int> (std::lround (numberField (L, "chan", currentChannel)));

            if (channel <= 0)
                channel = currentChannel;

            channel = std::clamp (channel, 1, 16);

            if (kind == RampKind::cc)
            {
                if (! hasField (L, "number"))
                    luaL_error (L, "%s needs a number -- which controller is it moving?", what);

                number = MidiEvent::clamp7 (static_cast<int> (std::lround (numberField (L, "number", 0.0))));
            }
            else if (kind == RampKind::touch)
            {
                // As emit.touch: a pitch makes it poly aftertouch, and no pitch makes it
                // the channel's own pressure. They are different targets.
                number = -1;

                if (hasField (L, "pitch"))
                {
                    lua_getfield (L, 1, "pitch");
                    number = toPitch (L, lua_gettop (L), "pitch");
                    lua_pop (L, 1);
                }
            }
        }

        const auto curve = readCurve (L, what);   // leaves a function on L's stack, nothing else

        auto* const ramp = acquireRamp (kind, number, channel, port, outlet);

        if (ramp == nullptr)
        {
            if (curve == Curve::custom)
                lua_pop (L, 1);

            return;   // acquireRamp has already said why
        }

        keepCurve (L, *ramp, curve);

        // Left out, a ramp starts from wherever this node last left that target -- the
        // value the ramp it replaces had reached, or the one the last finished ramp
        // ended on. That is what makes a retrigger carry on rather than snap back.
        ramp->from = hasField (L, "from") ? numberField (L, "from", 0.0)
                   : ramp->everSent       ? ramp->lastValue
                                          : 0.0;

        ramp->to = numberField (L, "to", 0.0);
        ramp->curve = curve;
        ramp->overBeats = overBeats;
        ramp->startBeat = runningBeat + toBeats (currentBaseOffset) + atBeats;
        ramp->steps = stepsFor (overBeats);
        ramp->nextStep = 1;
        ramp->moving = true;
    }

    /** 128 steps, and never closer together than five milliseconds. Both numbers are
        the engine's to decide: 128 is what a seven-bit controller can say, and the floor
        is what keeps a twenty-millisecond ramp from asking the wire for more than it
        wants. Fixed when the ramp starts -- the steps themselves are beat positions, so a
        tempo change still moves them. */
    int stepsFor (double overBeats) const noexcept
    {
        const auto floorBeats = toBeats (static_cast<int32_t> (minRampStepMs * 0.001 * sampleRate));

        if (! (floorBeats > 0.0))
            return rampSteps;

        return std::clamp (static_cast<int> (overBeats / floorBeats), 1, rampSteps);
    }

    /** A name, or a function of x in 0..1. A function is left on the stack for
        keepCurve; every other answer takes nothing with it. */
    Curve readCurve (lua_State* L, const char* what)
    {
        lua_getfield (L, 1, "curve");

        if (lua_isnil (L, -1))
        {
            lua_pop (L, 1);
            return Curve::linear;
        }

        if (lua_isfunction (L, -1))
            return Curve::custom;

        if (lua_type (L, -1) != LUA_TSTRING)
        {
            lua_pop (L, 1);
            luaL_error (L, "%s: curve is a name -- \"linear\", \"ease_in\", \"ease_out\", "
                           "\"ease\" -- or a function of x", what);
        }

        const struct { const char* name; Curve curve; } shapes[] = {
            { "linear",   Curve::linear },
            { "ease_in",  Curve::easeIn },
            { "ease_out", Curve::easeOut },
            { "ease",     Curve::ease },
        };

        const auto* const name = lua_tostring (L, -1);

        for (const auto& shape : shapes)
        {
            if (std::strcmp (shape.name, name) == 0)
            {
                lua_pop (L, 1);
                return shape.curve;
            }
        }

        luaL_error (L, "%s: there is no curve called '%s'. The names are \"linear\", "
                       "\"ease_in\", \"ease_out\" and \"ease\", and anything else is a "
                       "function of x", what, name);
        return Curve::linear;
    }

    /** A curve function has to be reachable from the block loop, which may be running on
        no coroutine at all. It moves to the main state, into the slot this ramp owns --
        the table was built to its full size, so nothing here allocates. */
    void keepCurve (lua_State* L, Ramp& ramp, Curve curve)
    {
        lua_rawgeti (state, LUA_REGISTRYINDEX, curvesRef);

        if (curve == Curve::custom)
            lua_xmove (L, state, 1);
        else
            lua_pushboolean (state, 0);

        lua_rawseti (state, -2, slotOf (ramp) + 1);
        lua_pop (state, 1);
    }

    lua_Integer slotOf (const Ramp& ramp) const noexcept
    {
        return static_cast<lua_Integer> (&ramp - ramps.data());
    }

    Ramp* acquireRamp (RampKind kind, int number, int channel, int port, uint8_t outlet)
    {
        // One target, one ramp. The slot is kept rather than reset, because what it last
        // sent is where the new ramp carries on from.
        for (auto& ramp : ramps)
            if (ramp.matches (kind, number, channel, port, outlet))
                return &ramp;

        const auto claim = [&] (Ramp& ramp) -> Ramp*
        {
            ramp = Ramp {};
            ramp.kind = kind;
            ramp.number = number;
            ramp.channel = channel;
            ramp.port = port;
            ramp.outlet = outlet;
            ramp.used = true;

            return &ramp;
        };

        for (auto& ramp : ramps)
            if (! ramp.used)
                return claim (ramp);

        // Nothing free, so a finished ramp gives up its slot: all it was holding was the
        // memory of where it left a target, and a target nobody has touched since is the
        // cheapest thing here to forget.
        for (auto& ramp : ramps)
            if (! ramp.moving)
                return claim (ramp);

        warnCounted ("there are already 16 ramps running, which is all there is room for");
        return nullptr;
    }

    /** `ramp.stop { … }` stops every ramp matching the fields it is given, and all of
        them when given none. A stopped ramp leaves its target where it stood: there is
        no note-off to send, and the last value it sent is still true. */
    static int luaRampStop (lua_State* L)
    {
        auto* self = fromState (L);

        if (self->inCurve)
            return luaL_error (L, "ramp.stop from inside a curve, which is arithmetic rather "
                                  "than a place to stop things");

        const auto given = lua_gettop (L) > 0 && ! lua_isnil (L, 1);

        if (given && ! lua_istable (L, 1))
            return luaL_error (L, "ramp.stop wants a table saying which, or nothing at all");

        auto number = 0;
        auto pitch = 0;
        auto channel = 0;
        auto outlet = 0;

        auto byNumber = false;
        auto byPitch = false;
        auto byChannel = false;
        auto byOutlet = false;

        if (given)
        {
            static const char* const allowed[] = { "number", "pitch", "chan", "outlet", nullptr };
            checkKeysAgainst (L, "ramp.stop", allowed);

            byNumber = hasField (L, "number");
            byPitch = hasField (L, "pitch");
            byChannel = hasField (L, "chan");
            byOutlet = hasField (L, "outlet");

            number = static_cast<int> (std::lround (numberField (L, "number", 0.0)));
            channel = static_cast<int> (std::lround (numberField (L, "chan", 0.0)));

            if (byPitch)
            {
                lua_getfield (L, 1, "pitch");
                pitch = toPitch (L, lua_gettop (L), "pitch");
                lua_pop (L, 1);
            }

            if (byOutlet)
                outlet = self->checkOutlet (L, "ramp.stop");
        }

        for (auto& ramp : self->ramps)
        {
            if (! ramp.moving)
                continue;

            if (byNumber && ! (ramp.kind == RampKind::cc && ramp.number == number))
                continue;

            if (byPitch && ! (ramp.kind == RampKind::touch && ramp.number == pitch))
                continue;

            if (byChannel && ! (ramp.kind != RampKind::signal && ramp.channel == channel))
                continue;

            if (byOutlet && ! (ramp.kind == RampKind::signal && ramp.outlet == outlet))
                continue;

            ramp.moving = false;
        }

        return 0;
    }

    /** The ramp with the earliest step inside this block, or null when none is due.
        Asked again after every step, the way lines are, because anything that runs in
        between may have started, replaced or stopped one. */
    Ramp* dueRamp() noexcept
    {
        if (blockSamples <= 0)
            return nullptr;

        const auto blockEnd = runningBeat + blockBeats();
        Ramp* next = nullptr;

        for (auto& ramp : ramps)
            if (ramp.moving && rampStepBeat (ramp) < blockEnd)
                if (next == nullptr || rampStepBeat (ramp) < rampStepBeat (*next))
                    next = &ramp;

        return next;
    }

    /** Step i of n sits at i/n, so the last one lands on exactly `to`. Measured from the
        start rather than from the previous step, so nothing accumulates. */
    double rampStepBeat (const Ramp& ramp) const noexcept
    {
        return ramp.startBeat + ramp.overBeats * ramp.nextStep / ramp.steps;
    }

    int32_t rampOffset (const Ramp& ramp) const noexcept
    {
        return static_cast<int32_t> (std::clamp ((rampStepBeat (ramp) - runningBeat) * samplesPerBeat,
                                                 0.0, static_cast<double> (blockSamples - 1)));
    }

    void stepRamp (Ramp& ramp, int32_t offset)
    {
        const auto x = static_cast<double> (ramp.nextStep) / ramp.steps;

        // Advanced before anything that can fail, so that a curve which errors ends the
        // ramp rather than being asked the same question again next block.
        ++ramp.nextStep;

        if (ramp.nextStep > ramp.steps)
            ramp.moving = false;

        auto shaped = 0.0;

        if (! curveValue (ramp, x, shaped))
        {
            ramp.moving = false;
            return;
        }

        sendRampValue (ramp, ramp.from + (ramp.to - ramp.from) * shaped, offset);
    }

    bool curveValue (Ramp& ramp, double x, double& out)
    {
        switch (ramp.curve)
        {
            case Curve::linear:  out = x;                             return true;
            case Curve::easeIn:  out = x * x;                         return true;
            case Curve::easeOut: out = 1.0 - (1.0 - x) * (1.0 - x);   return true;
            case Curve::ease:    out = x * x * (3.0 - 2.0 * x);       return true;
            case Curve::custom:  break;
        }

        // The traceback handler is pushed rather than addressed at tracebackIndex: this
        // runs wherever the block loop happens to be, and a positive index means the
        // running frame. Everything below is relative to what was just pushed, which is
        // the one way to be right from both places.
        lua_pushcfunction (state, &ScriptNode::luaTraceback);
        const auto handler = lua_gettop (state);

        lua_rawgeti (state, LUA_REGISTRYINDEX, curvesRef);
        lua_rawgeti (state, -1, slotOf (ramp) + 1);
        lua_remove (state, -2);
        lua_pushnumber (state, x);

        // On the main state and outside any line, so the count hook stops a curve that
        // loops the way it stops a handler that does -- and `rest` inside one says what
        // it always says, because there is no line to rest.
        inCurve = true;
        const auto status = lua_pcall (state, 1, 1, handler);
        inCurve = false;

        if (status != LUA_OK)
        {
            reportRuntimeFailure();
            lua_pop (state, 1);
            lua_remove (state, handler);
            return false;
        }

        int isNumber = 0;
        out = lua_tonumberx (state, -1, &isNumber);
        lua_pop (state, 1);
        lua_remove (state, handler);

        if (isNumber != 0)
            return true;

        warnCounted ("a curve answered with something that is not a number, and its ramp stopped");
        return false;
    }

    /** What the target is told, and the one place that decides not to tell it anything.
        A seven-bit controller repeating itself is the commonest thing a hand-written
        sweep does wrong, and the wire does not need telling twice. */
    void sendRampValue (Ramp& ramp, double value, int32_t offset)
    {
        if (ramp.kind == RampKind::signal)
        {
            SignalEvent signal;
            signal.value = value;
            signal.sampleOffset = offset;
            signal.outlet = ramp.outlet;

            addSignal (signal);

            ramp.lastValue = value;
            ramp.everSent = true;
            return;
        }

        const auto quantised = ramp.kind == RampKind::bend
                             ? std::clamp (static_cast<int> (std::lround (value)), -8192, 8191)
                             : MidiEvent::clamp7 (static_cast<int> (std::lround (value)));

        if (ramp.everSent && quantised == static_cast<int> (ramp.lastValue))
            return;

        ramp.lastValue = static_cast<double> (quantised);
        ramp.everSent = true;

        switch (ramp.kind)
        {
            case RampKind::cc:
                add (MidiEvent::controlChange (ramp.channel, ramp.number, quantised, offset), ramp.port);
                return;

            case RampKind::bend:
            {
                auto event = MidiEvent::make (MidiType::pitchBend, ramp.channel, 0, 0, offset);
                event.setPitchBendValue (quantised + 8192);
                add (event, ramp.port);
                return;
            }

            case RampKind::touch:
                add (ramp.number < 0
                         ? MidiEvent::make (MidiType::channelPressure, ramp.channel, quantised, 0, offset)
                         : MidiEvent::make (MidiType::polyPressure, ramp.channel, ramp.number, quantised, offset),
                     ramp.port);
                return;

            case RampKind::signal:
                return;   // answered above
        }
    }

    /** A reset takes every ramp with it, memory included: whatever this node knew about
        where it had left a controller, it does not know any more. What it already sent
        stands -- there is nothing to send that would take a sweep back. */
    void dropRamps()
    {
        lua_rawgeti (state, LUA_REGISTRYINDEX, curvesRef);

        for (size_t i = 0; i < maxRamps; ++i)
        {
            ramps[i] = Ramp {};

            lua_pushboolean (state, 0);
            lua_rawseti (state, -2, static_cast<lua_Integer> (i) + 1);
        }

        lua_pop (state, 1);
    }

    /** Lets a note-off out, unless the note-on it belongs to is still parked and would
        arrive after it. A note whose end comes before its beginning has not happened:
        the player let go before the note was due, so both halves go rather than one
        sounding at a pitch nobody can stop. */
    void commitRelease (const MidiEvent& event, int port)
    {
        if (! cancelParkedNoteOn (event.channel(), event.noteNumber(), event.sampleOffset, true))
            add (event, port);
    }

    /** Takes a parked note-on out of the schedule if its note-off would beat it out of
        the node, and says whether it found one.

        Three things about which note-on is meant, and all of them matter. `routed` picks
        the kind: the event being handled, pushed forward with `at`, belongs to the
        note-off the player is sending, while a note the script emitted belongs to the
        note-off the engine owes for it. `serial` then picks the one note among that
        kind, because pitch does not: an echo -- `emit.note { … }` and the same pitch
        again with `at` -- parks a second note-on while the first is still sounding, and
        matching on pitch alone let the first note's note-off cancel the echo, so two
        sixteenths came out as one note held across both. Zero means no note in
        particular, which is the routed case: the event being handled is one note-on, not
        several. And `offset` is the time the note-off leaves at: a note-on still parked
        but due *before* it is an ordinary short note, not one to be cancelled, which is
        what lets a script push a note-on late and its release with it. */
    bool cancelParkedNoteOn (int channel, int note, int32_t offset, bool routed,
                             uint32_t serial = 0) noexcept
    {
        for (auto& entry : scheduled)
        {
            if (! entry.active || ! entry.event.isNoteOn() || entry.routed != routed)
                continue;

            if (entry.event.channel() != channel || entry.event.noteNumber() != note)
                continue;

            if (serial != 0 && entry.serial != serial)
                continue;

            if (entry.samplesLeft < offset)
                continue;

            entry.active = false;
            return true;
        }

        return false;
    }

    double toBeats (int32_t samples) const noexcept
    {
        return samplesPerBeat > 0.0 ? samples / samplesPerBeat : 0.0;
    }

    //==============================================================================
    static int luaLog (lua_State* L)
    {
        auto* self = fromState (L);

        if (self == nullptr)
            return 0;

        LogLine line;

        for (int i = 1, count = lua_gettop (L); i <= count; ++i)
        {
            if (i > 1)
                line.put (" ");

            writeLoggedValue (L, i, line, 0);
        }

        self->log.push (line.text());

        return 0;
    }

    //==============================================================================
    //==============================================================================
    void updateGlobals (const ProcessContext& ctx)
    {
        const auto set = [this] (int table, const char* key, double value)
        {
            lua_pushnumber (state, value);
            lua_setfield (state, table, key);
        };

        updateDeclaredParams();
        sampleRate = ctx.sampleRate;

        set (transportIndex, "bpm", ctx.transport.bpm);
        set (transportIndex, "beat", ctx.transport.ppqPosition);
        set (transportIndex, "sample_rate", ctx.sampleRate);

        // A bar of no beats is not a time signature: a host reporting one is reporting
        // that it has nothing to say, and four is what the API already assumes when
        // nobody has said otherwise (the prelude opens with `bar = 4.0`). Corrected here
        // rather than by every script that divides by it -- the alternative is `bar` at
        // zero, and a position divided by that is NaN, which spreads silently through
        // the arithmetic and back out through an emit.
        const auto numerator = ctx.transport.timeSigNumerator > 0 ? ctx.transport.timeSigNumerator : 4;
        const auto denominator = ctx.transport.timeSigDenominator > 0 ? ctx.transport.timeSigDenominator : 4;

        // A time signature is counted, not measured, so it reads back as 4 and not 4.0.
        lua_pushinteger (state, numerator);
        lua_setfield (state, transportIndex, "sig_num");
        lua_pushinteger (state, denominator);
        lua_setfield (state, transportIndex, "sig_den");

        lua_pushboolean (state, ctx.transport.isPlaying);
        lua_setfield (state, transportIndex, "playing");

        // `bar` follows the time signature, so a script written in 4/4 does something
        // sensible in 7/8 without being told.
        lua_pushnumber (state, 4.0 * numerator / denominator);
        lua_setglobal (state, "bar");
    }

    /** Names go in, numbers come out -- except where a number would mean nothing.
        A Choice reads back as the string the user picked, and a Toggle as a boolean,
        because `if params.latch then` has to work and `if 0 then` is true in Lua.

        Every key and every Choice string was interned at compile time and every slot
        already exists in `valuesIndex`, so this loop never allocates on the audio thread. */
    void updateDeclaredParams()
    {
        if (declaredParams.empty())
            return;

        lua_rawgeti (state, LUA_REGISTRYINDEX, paramKeysRef);
        const auto keysTable = lua_gettop (state);
        lua_rawgeti (state, LUA_REGISTRYINDEX, choiceStringsRef);
        const auto choicesTable = lua_gettop (state);

        for (size_t i = 0; i < declaredParams.size(); ++i)
        {
            const auto& p = declaredParams[i];

            // Text and code are read once, when the node is built: they are not
            // automatable, and rewriting them per block would be work for nobody.
            if (p.isTextual())
                continue;

            const auto luaIndex = static_cast<lua_Integer> (i) + 1;
            const auto value = parameters.get (i);

            lua_rawgeti (state, keysTable, luaIndex);

            switch (p.type)
            {
                case ParamType::toggle:
                    lua_pushboolean (state, value >= 0.5);
                    break;

                case ParamType::choice:
                {
                    const auto index = std::clamp (static_cast<size_t> (std::lround (value)),
                                                   size_t { 0 }, p.choices.size() - 1);
                    lua_rawgeti (state, choicesTable, luaIndex);
                    lua_rawgeti (state, -1, static_cast<lua_Integer> (index) + 1);
                    lua_remove (state, -2);
                    break;
                }

                // The textual ones never arrive here -- the isTextual() skip above sent
                // them home -- but every type is named rather than left to a default, so
                // that a new one has to be given its answer here instead of quietly
                // becoming a number.
                case ParamType::number:
                case ParamType::integer:
                case ParamType::note:
                case ParamType::channel:
                case ParamType::cc:
                case ParamType::text:
                case ParamType::textarea:
                case ParamType::code:
                    lua_pushnumber (state, value);
                    break;
            }

            lua_rawset (state, valuesIndex);
        }

        lua_pop (state, 2);
    }

    /** on.param is where anything derived from a parameter belongs -- a lookup table,
        a scale, a grid. It fires once after compile and again on every change, with
        the name of the parameter that moved. */
    void runParamCallbacks()
    {
        if (declaredParams.empty())
            return;

        if (firstParamCallback)
        {
            firstParamCallback = false;

            for (size_t i = 0; i < declaredParams.size(); ++i)
                lastParamValues[i] = parameters.get (i);

            callParamHandler (-1);
            return;
        }

        for (size_t i = 0; i < declaredParams.size(); ++i)
        {
            if (declaredParams[i].isTextual())
                continue;

            const auto value = parameters.get (i);

            if (isExactly (value, lastParamValues[i]))
                continue;

            lastParamValues[i] = value;
            callParamHandler (static_cast<int> (i));
        }
    }

    void callParamHandler (int paramIndex)
    {
        lua_getfield (state, handlersIndex, "param");

        if (! lua_isfunction (state, -1))
        {
            lua_pop (state, 1);
            return;
        }

        if (paramIndex >= 0)
        {
            lua_rawgeti (state, LUA_REGISTRYINDEX, paramKeysRef);
            lua_rawgeti (state, -1, static_cast<lua_Integer> (paramIndex) + 1);
            lua_remove (state, -2);
        }
        else
        {
            lua_pushnil (state);
        }

        currentBaseOffset = 0;
        startPlainLine (1);
    }

    static int luaStep (lua_State* L)
    {
        lua_gc (L, LUA_GCSTEP, static_cast<int> (lua_tointeger (L, 1)));
        return 0;
    }

    /** Pays for as much collection as the block's own allocations earned, so the cost of
        the collector tracks what the script does rather than landing wherever it lands.
        Protected like everything else: running out of memory *while collecting* is
        exactly the case the ceiling exists to produce. */
    void stepCollector()
    {
        const auto kilobytes = static_cast<lua_Integer> (heap.grown / 1024) + 1;
        heap.grown = 0;

        lua_pushcfunction (state, &ScriptNode::luaStep);
        lua_pushinteger (state, kilobytes);

        if (lua_pcall (state, 1, 0, tracebackIndex) != LUA_OK)
        {
            reportRuntimeFailure();
            lua_pop (state, 1);
        }
    }

    //==============================================================================
    /** Message thread. Takes the error left on the stack by a failed pcall. */
    std::string takeErrorText()
    {
        const auto* text = lua_type (state, -1) == LUA_TSTRING ? lua_tostring (state, -1) : nullptr;
        std::string result = text != nullptr ? text : "unknown error";

        lua_pop (state, 1);
        return result;
    }

    /** Audio thread. Writes the message first, then publishes it, so a reader either
        sees no failure or a complete one. */
    void publishRuntimeFailure (const char* text) noexcept
    {
        std::strncpy (runtimeError.data(), text, runtimeError.size() - 1);
        runtimeError[runtimeError.size() - 1] = '\0';

        runtimeFailed.store (true, std::memory_order_release);
    }

    /** Audio thread. The error object is left on the stack for the caller to pop. */
    void reportRuntimeFailure()
    {
        const auto* text = lua_type (state, -1) == LUA_TSTRING ? lua_tostring (state, -1) : nullptr;

        if (text == nullptr)
            text = interruptBudget <= 0 ? "the script ran too long and was stopped"
                                        : "the script ran out of memory";

        publishRuntimeFailure (text);
    }

    //==============================================================================
    Heap heap;
    lua_State* state = nullptr;
    int handlersIndex = 0;
    int declarationsIndex = 0;
    int descriptionIndex = 0;
    int valuesIndex = 0;
    int partsIndex = 0;
    int partOrderIndex = 0;
    int bodiesIndex = 0;
    int sealIndex = 0;
    int outletNamesIndex = 0;
    int inletNamesIndex = 0;
    int senderNamesIndex = 0;
    int senderOutletsIndex = 0;
    int transportIndex = 0;
    int vocabularyIndex = 0;
    int entryIndex = 0;

    const bool fromLibrary;
    bool scriptReady = false;
    std::string compileError;

    std::atomic<bool> runtimeFailed { false };
    std::array<char, 512> runtimeError {};

    int interruptBudget = maxHookCallsPerBlock;

    /** The ports of the block being processed. Null between blocks, which is how
        `emit` knows it was called from somewhere it cannot mean anything. */
    NodeIO* currentIo = nullptr;
    EventBuffer mergedInput;
    SignalBuffer mergedSignals;
    LogRing log;

    // Callback-API state.
    ScriptInterface description;
    NodeDeclaration selfDeclaration;
    size_t numOutputs = 1;
    std::vector<ParamDescriptor> declaredParams;
    std::vector<double> lastParamValues;
    bool firstParamCallback = true;
    NoteRouter router;
    Rng rng;
    std::array<OwedNote, maxOwedNotes> owedNotes {};
    std::array<EndedNote, maxEndedNotes> endedNotes {};
    size_t endedCount = 0;      ///< written to as notes end, reset once per block
    size_t endedDrained = 0;    ///< how far on.note_end has got through them
    std::array<Scheduled, maxScheduledEvents> scheduled {};
    std::array<ScheduledSignal, maxScheduledSignals> scheduledSignals {};

    /** Names the next emitted note, so an owed note and the parked note-on it belongs to
        can find each other. Never zero, which is the "no note in particular" the lookup
        reads as "do not match on this". */
    uint32_t nextNoteSerial = 1;
    std::array<const char*, 8> warnings {};
    std::array<CountedWarning, 12> counted {};
    std::array<Line, maxLines> linePool {};
    Line* currentLine = nullptr;

    std::array<Ramp, maxRamps> ramps {};

    /** True while a curve function is running. A curve is arithmetic, and a script that
        starts or stops a ramp from inside one would be editing the array being walked. */
    bool inCurve = false;

    /** on.block's line while it lives, and the span its rests have claimed. The clock
        owns one line: a block that falls while the line runs, or inside a rest it took,
        does not fire (see runBlockCallback). */
    Line* blockLine = nullptr;
    double blockBusyUntil = 0.0;
    YieldReason yieldReason = YieldReason::rest;
    int lineAnchor = 0;
    int paramKeysRef = 0;
    int choiceStringsRef = 0;
    int curvesRef = 0;
    int blockSamples = 0;
    bool playingNow = false;
    std::array<std::array<bool, 128>, 16> keyDown {};
    std::array<std::array<double, 128>, 16> noteOnBeat {};

    double sampleRate = 44100.0;
    double samplesPerBeat = 1.0;

    /** Whether there is a tempo to convert wall-clock against yet. False while the
        script's top level runs, which happens when the node is built. */
    bool tempoKnown = false;
    double runningBeat = 0.0;
    double lastPpq = 0.0;
    double lastBlockBeats = 0.0;
    bool lastBlockHadTempo = false;
    int32_t currentBaseOffset = 0;
    int currentChannel = 1;
    int currentTriggerChannel = 0;
    int currentTriggerNote = 0;
    bool wasPlaying = false;
    bool partsRunning = false;
    bool resetRequested = true;
    bool warnedAboutReadOnly = false;
    bool failureHandled = false;
};

} // anonymous namespace

//==============================================================================
std::string checkScriptSyntax (const std::string& source)
{
    // Parsing only: the chunk is loaded and dropped, never called. That is what makes
    // this safe to run on somebody's keystrokes -- a half-written script cannot loop
    // forever or declare anything if it is never executed -- and it is why the answer
    // is narrower than inspectScript's. A script with no handler yet is not a mistake
    // while it is being typed; a missing `end` is one the moment it is.
    Heap heap;
    auto* state = lua_newstate (&Heap::allocate, &heap);

    if (state == nullptr)
        return "could not create the Lua state";

    heap.limit = heap.inUse + syntaxCheckMemoryBudget;

    std::string error;

    // Loaded under the chunk name the node compiles under, so the line the message
    // points at is the line the editor lights up.
    if (luaL_loadbuffer (state, source.c_str(), source.size(), "=script") != LUA_OK)
    {
        const auto* message = lua_tostring (state, -1);
        error = message != nullptr ? message : "the script did not compile";
    }

    lua_close (state);
    return error;
}

ScriptInterface inspectScript (const std::string& source)
{
    NodeConfig config;
    config.id = "inspect";

    // Building the node is how you ask: the description and the controls are what its
    // top level produced, so there is no second, simpler way to read them that could
    // disagree with what the node itself will do.
    return ScriptNode (config, &source).getInterface();
}

std::unique_ptr<Node> makeScriptNode (const NodeConfig& config, const std::string& source)
{
    return std::make_unique<ScriptNode> (config, &source);
}

//==============================================================================
void registerScriptNode (NodeRegistry& registry)
{
    ParamDescriptor code;
    code.id = "code";
    code.name = "Script";
    code.type = ParamType::code;
    code.defaultText = defaultScriptSource;

    NodeDescriptor d;
    d.type = "script";
    d.name = "Script";
    // The same category a script that says nothing about itself lands in
    // (`ScriptRegistry`'s default), so the palette has one group for writing rather than
    // two whose names differ by three letters.
    d.category = "Scripts";
    d.description = "Runs Lua on the events passing through, and on the beat.";
    // What an instance gets when its script says nothing, and what the palette draws.
    // A script that names its own ports is answered by the node, not by this.
    d.inputs = { { "in" } };
    d.outputs = { { "out" } };

    // Everything else a script node has, it declares. Node::declaredParameters() is
    // how the instance says so, and the graph compiler asks it before this.
    d.parameters = { code };
    d.factory = [] (const NodeConfig& config) -> std::unique_ptr<Node>
    {
        return std::make_unique<ScriptNode> (config);
    };

    registry.add (std::move (d));
}

} // namespace mops
