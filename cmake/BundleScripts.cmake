# Turns the script library into a C++ source.
#
# The built-in nodes are Lua scripts, and a built-in node has to be there whether or
# not anything was installed -- so they are compiled into the binary as raw string
# literals rather than read from disk. Scripts the *user* writes are read from a
# directory; see ScriptRegistry.
#
# Run in script mode from src/CMakeLists.txt:
#   cmake -DMOPS_SCRIPTS=<list> -DMOPS_OUTPUT=<file> -P cmake/BundleScripts.cmake

if(NOT MOPS_SCRIPTS OR NOT MOPS_OUTPUT)
    message(FATAL_ERROR "BundleScripts.cmake needs MOPS_SCRIPTS and MOPS_OUTPUT")
endif()

set(generated "// Generated from scripts/*.lua by cmake/BundleScripts.cmake. Do not edit.\n\n")
string(APPEND generated "#include \"engine/BundledScripts.h\"\n\nnamespace mops\n{\n\n")
string(APPEND generated "const BundledScript bundledScripts[] =\n{\n")

foreach(path IN LISTS MOPS_SCRIPTS)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "bundled script missing: ${path}")
    endif()

    get_filename_component(filename "${path}" NAME)
    string(REGEX REPLACE "\\.lua$" "" name "${filename}")

    file(READ "${path}" source)

    # The delimiter has to be one no script contains, and this is the cheap way to
    # be sure of it rather than to hope.
    if(source MATCHES "\\)mops\\(")
        message(FATAL_ERROR "${path} contains the raw string delimiter used to bundle it")
    endif()

    string(APPEND generated "    { \"${name}\", R\"mops(${source})mops\" },\n")
endforeach()

string(APPEND generated "};\n\n")
string(APPEND generated "const size_t numBundledScripts = sizeof (bundledScripts) / sizeof (bundledScripts[0]);\n\n")
string(APPEND generated "} // namespace mops\n")

# Written through a compare-and-copy so that an unchanged library does not rebuild
# everything that includes it.
file(WRITE "${MOPS_OUTPUT}.tmp" "${generated}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MOPS_OUTPUT}.tmp" "${MOPS_OUTPUT}")
file(REMOVE "${MOPS_OUTPUT}.tmp")
