#pragma once

namespace mops
{

/**
    The Lua half of the script API.

    Everything here could have been written in C++ and none of it should be: the
    vocabulary is a table of constants, a scale is seven numbers and a modulo, and a
    script reads better against a prelude that looks like the documentation than
    against a binding layer that does not. It runs once per node, before the user's
    script, in the same environment.

    The C side installs its own functions (note_number, emit, log, ...) first, so the
    prelude may use them. The chunk returns the table the handlers actually live in;
    ScriptNode keeps that and indexes it directly, which is why `on` can be a proxy
    that rejects typos without costing anything per event.
*/
extern const char* const scriptPreludeSource;

} // namespace mops
