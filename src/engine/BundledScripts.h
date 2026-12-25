#pragma once

#include <cstddef>

namespace mops
{

/** One script compiled into the binary. The table is generated at build time from the
    files in `scripts/`, in the order src/CMakeLists.txt lists them -- which is the
    order the palette shows them in. */
struct BundledScript
{
    const char* name;
    const char* source;
};

extern const BundledScript bundledScripts[];
extern const size_t numBundledScripts;

} // namespace mops
