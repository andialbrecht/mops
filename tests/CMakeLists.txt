# Every test target is held to the same warnings as the plugin, with one exception.
# `-Wfloat-equal` is what an assertion here is made of: a test saying a velocity arrived
# as 0.5 means exactly 0.5, and an epsilon in its place would test something weaker than
# what the engine promises. The files named after the target are the ones excused.
function(mops_test_warnings target)
    target_link_libraries(${target} PRIVATE juce::juce_recommended_warning_flags)

    if(NOT MSVC)
        # On the sources rather than on the target: CMake puts a target's own options
        # ahead of the ones a linked interface carries, so a target-level -Wno-float-equal
        # is overruled by the -Wfloat-equal arriving behind it. This also keeps the
        # exemption off the engine and plugin sources these targets compile in.
        set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS -Wno-float-equal)
    endif()
endfunction()

add_executable(mops_tests EngineTests.cpp)

target_link_libraries(mops_tests PRIVATE mops_engine)
target_compile_features(mops_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_tests EngineTests.cpp)

add_test(NAME mops_engine_tests COMMAND mops_tests)

# The script library: the registry that finds node types, and what the node types mops
# ships with do. They are Lua scripts, so this is what says a built-in still behaves
# like one.
add_executable(mops_library_tests LibraryTests.cpp)

target_link_libraries(mops_library_tests PRIVATE mops_engine)
target_compile_features(mops_library_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_library_tests LibraryTests.cpp)

add_test(NAME mops_library_tests COMMAND mops_library_tests)

# The JSON layer between the web UI and the engine needs juce_core, so it gets its
# own target rather than dragging JUCE into the engine tests.
add_executable(mops_json_tests
    JsonTests.cpp
    "${CMAKE_SOURCE_DIR}/src/GraphJson.cpp")

target_link_libraries(mops_json_tests PRIVATE
    mops_engine
    juce::juce_core
    juce::juce_recommended_config_flags)

target_include_directories(mops_json_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(mops_json_tests PRIVATE JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
target_compile_features(mops_json_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_json_tests JsonTests.cpp)

add_test(NAME mops_json_tests COMMAND mops_json_tests)

# Drives the real AudioProcessor. Its sources are compiled straight in rather than
# linking the plugin target, which would pull in a format wrapper and its entry point.
add_executable(mops_processor_tests
    ProcessorTests.cpp
    "${CMAKE_SOURCE_DIR}/src/PluginProcessor.cpp"
    "${CMAKE_SOURCE_DIR}/src/PluginEditor.cpp"
    "${CMAKE_SOURCE_DIR}/src/GraphJson.cpp"
    "${CMAKE_SOURCE_DIR}/src/MacroParameter.cpp"
    "${CMAKE_SOURCE_DIR}/src/UiSettings.cpp"
    ${MOPS_AI_SOURCES})


target_link_libraries(mops_processor_tests PRIVATE
    mops_engine
    mops_ui_data
    juce::juce_audio_utils
    juce::juce_gui_extra
    juce::juce_recommended_config_flags)

# Take the generated JucePlugin_* definitions from the plugin target without linking
# it: linking the format wrapper would drag in a plugin entry point we have no use for.
target_compile_definitions(mops_processor_tests PRIVATE
    $<TARGET_PROPERTY:mops,INTERFACE_COMPILE_DEFINITIONS>)

target_include_directories(mops_processor_tests PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    $<TARGET_PROPERTY:mops,INTERFACE_INCLUDE_DIRECTORIES>)

# These tests compile the editor, and the editor is a web view. JUCE links what that
# needs on Linux -- webkit and gtk -- privately onto the plugin target, so taking the
# plugin's interface properties above does not bring it along.
# Same again for curl, which the assistant's transport needs: the plugin asks for it
# with NEEDS_CURL, and NEEDS_CURL links it privately onto the plugin target.
if(TARGET juce::pkgconfig_JUCE_CURL_LINUX_DEPS)
    target_link_libraries(mops_processor_tests PRIVATE juce::pkgconfig_JUCE_CURL_LINUX_DEPS)
endif()

if(TARGET juce::pkgconfig_JUCE_BROWSER_LINUX_DEPS)
    target_link_libraries(mops_processor_tests PRIVATE juce::pkgconfig_JUCE_BROWSER_LINUX_DEPS)

    # JUCE's Linux web view runs in a helper process that it embeds in the binary. It
    # does that automatically for plugin targets and not for a plain executable, so an
    # executable that compiles the editor has to ask.
    juce_link_with_embedded_linux_subprocess(mops_processor_tests)
endif()
target_compile_features(mops_processor_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_processor_tests ProcessorTests.cpp)

add_test(NAME mops_processor_tests COMMAND mops_processor_tests)

# The example scripts in examples/, compiled against the real engine, and the API
# truths they stand on.
add_executable(mops_example_tests ExampleTests.cpp)

target_link_libraries(mops_example_tests PRIVATE mops_engine)
target_compile_definitions(mops_example_tests PRIVATE MOPS_REPO_ROOT="${CMAKE_SOURCE_DIR}")
target_compile_features(mops_example_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_example_tests ExampleTests.cpp)

add_test(NAME mops_example_tests COMMAND mops_example_tests)

# The assistant. Everything below the network: the prompt, the wire format, the tool
# dispatch, the conversation store and what a proposal says about itself -- all against
# a fake transport that replays a recorded stream, so no test here opens a socket.
#
# `AiService` itself is not in here. It is orchestration over these pieces, it needs a
# message loop and a live processor to be worth driving, and `mops_processor_tests` is
# where that already exists.
add_executable(mops_ai_tests
    AiTests.cpp
    ${MOPS_AI_SOURCES})


target_link_libraries(mops_ai_tests PRIVATE
    mops_engine
    juce::juce_core
    juce::juce_events
    juce::juce_recommended_config_flags)

target_include_directories(mops_ai_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(mops_ai_tests PRIVATE JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=1)
target_compile_features(mops_ai_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_ai_tests AiTests.cpp)

if(TARGET juce::pkgconfig_JUCE_CURL_LINUX_DEPS)
    target_link_libraries(mops_ai_tests PRIVATE juce::pkgconfig_JUCE_CURL_LINUX_DEPS)
endif()

add_test(NAME mops_ai_tests COMMAND mops_ai_tests)

# The Lua callback API. Its own target because it is the biggest single surface in
# the engine and the tests read as a specification of it.
add_executable(mops_script_tests ScriptTests.cpp)

target_link_libraries(mops_script_tests PRIVATE mops_engine)
target_compile_features(mops_script_tests PRIVATE cxx_std_20)
mops_test_warnings(mops_script_tests ScriptTests.cpp)

add_test(NAME mops_script_tests COMMAND mops_script_tests)

# The editor's own model, in the language it is written in. Everything above the JSON
# layer -- what a document becomes on the canvas, what the canvas gives back, which
# edits the engine has to be told about -- is TypeScript, and none of the targets above
# can reach it. A Script node lost every parameter its script declared for want of this,
# so it is a test target now.
#
# Vitest comes with the UI's own dependencies, and `npm install` is part of building the
# UI -- which the test build already does, mops_processor_tests links the bundle. Running
# ctest without having built is the one way this fails for a reason that is not a bug.
if(MOPS_NPM_EXECUTABLE)
    add_test(NAME mops_ui_tests
             COMMAND "${MOPS_NPM_EXECUTABLE}" test --silent
             WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/ui")
endif()
