cmake_minimum_required(VERSION 3.22)

project(mops VERSION 0.1.0 LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures" FORCE)
endif()

# --------------------------------------------------------------------------------------------------
# Dependencies
# --------------------------------------------------------------------------------------------------

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/JUCE/CMakeLists.txt")
    message(FATAL_ERROR "JUCE submodule missing. Run: git submodule update --init --recursive")
endif()

add_subdirectory(external/JUCE)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# Lua ships no CMake build, so cmake/Lua.cmake describes the subset we compile.
include(cmake/Lua.cmake)

# --------------------------------------------------------------------------------------------------
# Plugin formats
# --------------------------------------------------------------------------------------------------

set(MOPS_FORMATS VST3 Standalone)

# AU needs a full Xcode installation (the Command Line Tools alone are not enough).
if(APPLE)
    execute_process(COMMAND xcode-select -p
                    OUTPUT_VARIABLE MOPS_XCODE_PATH
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)

    if(MOPS_XCODE_PATH MATCHES "\\.app/")
        list(APPEND MOPS_FORMATS AU)
        message(STATUS "mops: Xcode found at ${MOPS_XCODE_PATH} -- building AU as well")
    else()
        message(STATUS "mops: no full Xcode installation found -- skipping AU target")
    endif()
endif()

# --------------------------------------------------------------------------------------------------
# Plugin target
# --------------------------------------------------------------------------------------------------

# How the plugin presents itself to the host.
#
# A pure MIDI effect is the honest description of what mops does, and it is what
# Logic and Live want. Cubase, however, only lets a MIDI track be routed to an
# *instrument*, and refuses VST3 plugins that have no audio bus -- so there it has to
# announce itself as an instrument that happens to produce silence and MIDI. That is
# how every MIDI processor works in Cubase, and it is the default here.
option(MOPS_AS_INSTRUMENT "Build as an instrument with MIDI output (required for Cubase)" ON)

if(MOPS_AS_INSTRUMENT)
    set(MOPS_IS_SYNTH TRUE)
    set(MOPS_IS_MIDI_EFFECT FALSE)
    set(MOPS_VST3_CATEGORIES Instrument Tools)
    set(MOPS_AU_MAIN_TYPE kAudioUnitType_MusicDevice)
    message(STATUS "mops: building as an instrument with MIDI output (Cubase-compatible)")
else()
    set(MOPS_IS_SYNTH FALSE)
    set(MOPS_IS_MIDI_EFFECT TRUE)
    set(MOPS_VST3_CATEGORIES Tools)
    set(MOPS_AU_MAIN_TYPE kAudioUnitType_MIDIProcessor)
    message(STATUS "mops: building as a pure MIDI effect")
endif()

option(MOPS_COPY_PLUGIN_AFTER_BUILD "Install built plugins into the system plugin folder" ON)

juce_add_plugin(mops
    COMPANY_NAME                "phasenpunkt"
    BUNDLE_ID                   "de.phasenpunkt.mops"
    PLUGIN_MANUFACTURER_CODE    Phpk
    PLUGIN_CODE                 Mops
    PRODUCT_NAME                "mops"
    DESCRIPTION                 "A workbench for MIDI pipelines"
    FORMATS                     ${MOPS_FORMATS}
    IS_MIDI_EFFECT              ${MOPS_IS_MIDI_EFFECT}
    IS_SYNTH                    ${MOPS_IS_SYNTH}
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     ${MOPS_COPY_PLUGIN_AFTER_BUILD}
    NEEDS_WEB_BROWSER           TRUE
    NEEDS_WEBVIEW2              TRUE
    # The assistant makes HTTPS requests from C++. Without curl, JUCE's Linux
    # WebInputStream is a raw-socket implementation with no TLS at all, so every hosted
    # endpoint fails to connect and only a local model over plain HTTP would work. macOS
    # and Windows go through their own stacks and do not care.
    NEEDS_CURL                  TRUE
    VST3_CATEGORIES             ${MOPS_VST3_CATEGORIES}
    AU_MAIN_TYPE                ${MOPS_AU_MAIN_TYPE})

add_subdirectory(src)

option(MOPS_DEV_SERVER "Load the UI from the Vite dev server instead of the embedded bundle" OFF)

target_compile_definitions(mops PUBLIC
    MOPS_DEV_SERVER=$<BOOL:${MOPS_DEV_SERVER}>
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1)

target_link_libraries(mops
    PRIVATE
        mops_engine
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# --------------------------------------------------------------------------------------------------
# Web UI -- built by Vite, embedded as a zip in the binary
# --------------------------------------------------------------------------------------------------

add_subdirectory(ui)

juce_add_binary_data(mops_ui_data
    HEADER_NAME MopsUiData.h
    NAMESPACE MopsUiData
    SOURCES "${MOPS_UI_BUNDLE}")

add_dependencies(mops_ui_data mops_ui)
set_target_properties(mops_ui_data PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
target_link_libraries(mops PRIVATE mops_ui_data)

# --------------------------------------------------------------------------------------------------
# Tests
# --------------------------------------------------------------------------------------------------

option(MOPS_BUILD_TESTS "Build the mops engine tests" ON)

if(MOPS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
