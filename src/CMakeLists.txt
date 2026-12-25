# --------------------------------------------------------------------------------------------------
# The script library -- the built-in nodes, bundled into the binary
# --------------------------------------------------------------------------------------------------
#
# Every node type mops ships with is a Lua script in scripts/. This list is written
# out rather than globbed because its order is the order the palette shows them in.

set(MOPS_BUNDLED_SCRIPTS
    midi.in
    midi.out
    through
    transpose
    velocity
    velocityToCC
    noteFilter
    channel
    probability
    humanize
    delay
    split
    merge
    value
    listen
    range)

set(MOPS_SCRIPT_FILES "")

foreach(script IN LISTS MOPS_BUNDLED_SCRIPTS)
    list(APPEND MOPS_SCRIPT_FILES "${CMAKE_SOURCE_DIR}/scripts/${script}.lua")
endforeach()

set(MOPS_BUNDLED_CPP "${CMAKE_CURRENT_BINARY_DIR}/BundledScripts.cpp")

add_custom_command(
    OUTPUT "${MOPS_BUNDLED_CPP}"
    COMMAND "${CMAKE_COMMAND}"
            "-DMOPS_SCRIPTS=${MOPS_SCRIPT_FILES}"
            "-DMOPS_OUTPUT=${MOPS_BUNDLED_CPP}"
            -P "${CMAKE_SOURCE_DIR}/cmake/BundleScripts.cmake"
    DEPENDS ${MOPS_SCRIPT_FILES} "${CMAKE_SOURCE_DIR}/cmake/BundleScripts.cmake"
    COMMENT "Bundling the script library"
    VERBATIM)

# Compiled into every target that needs them rather than made a library of their own,
# the way GraphJson.cpp is: a static library built with JUCE's standalone defines and
# then linked into a plugin is a way to have two of every JUCE symbol.
set(MOPS_AI_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/AiConfig.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/AiService.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/ChatStore.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/HttpTransport.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/OpenAiClient.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/PatchDiff.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/PromptBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/Reference.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/Tools.cpp"
    PARENT_SCOPE)

set(MOPS_AI_SOURCES_LOCAL
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/AiConfig.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/AiService.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/ChatStore.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/HttpTransport.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/OpenAiClient.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/PatchDiff.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/PromptBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/Reference.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/ai/Tools.cpp")

# --------------------------------------------------------------------------------------------------
# The engine
# --------------------------------------------------------------------------------------------------

# The engine is deliberately free of JUCE: it only needs the standard library and
# Lua, which keeps it fast to compile and easy to test on its own.
add_library(mops_engine STATIC
    engine/NodeRegistry.cpp
    engine/Graph.cpp
    engine/Macros.cpp
    engine/ScriptRegistry.cpp
    engine/ScriptNode.cpp
    engine/ScriptPrelude.cpp
    "${MOPS_BUNDLED_CPP}")

target_include_directories(mops_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# The same warnings the plugin target is held to. It is an interface target of compile
# options and nothing else, so it brings no JUCE into the engine -- and without it the
# engine compiled with no -Wall at all, which is a quiet place for a warning to sit.
target_link_libraries(mops_engine
    PRIVATE
        lua
        juce::juce_recommended_warning_flags)
target_compile_features(mops_engine PUBLIC cxx_std_20)
set_target_properties(mops_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The JUCE side: audio processor, editor, the JSON bridge to the web UI, and the
# assistant. None of the last is in the engine, and it must not be: the engine has no
# JUCE in it and no business knowing there is a network.
target_sources(mops PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
    GraphJson.cpp
    MacroParameter.cpp
    UiSettings.cpp
    ${MOPS_AI_SOURCES_LOCAL})

target_include_directories(mops PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
