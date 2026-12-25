# Builds the React app with Vite and packs the result into a zip, which the plugin
# embeds and serves from memory through the web view's resource provider.

find_program(MOPS_NPM_EXECUTABLE NAMES npm npm.cmd)

if(NOT MOPS_NPM_EXECUTABLE)
    message(FATAL_ERROR
        "npm was not found, but it is needed to build the mops user interface. "
        "Install Node.js and configure again.")
endif()

set(MOPS_UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(MOPS_UI_DIST "${CMAKE_CURRENT_SOURCE_DIR}/dist")
set(MOPS_UI_ZIP "${CMAKE_CURRENT_BINARY_DIR}/mops_ui.zip")

file(GLOB_RECURSE MOPS_UI_SOURCES CONFIGURE_DEPENDS
    "${MOPS_UI_DIR}/src/*.ts"
    "${MOPS_UI_DIR}/src/*.tsx"
    "${MOPS_UI_DIR}/src/*.css")

add_custom_command(
    OUTPUT "${MOPS_UI_ZIP}"
    COMMAND "${CMAKE_COMMAND}" -E echo "Building the mops web UI..."
    COMMAND "${MOPS_NPM_EXECUTABLE}" install --no-audit --no-fund
    COMMAND "${MOPS_NPM_EXECUTABLE}" run build
    COMMAND "${CMAKE_COMMAND}"
            -D "DIST=${MOPS_UI_DIST}"
            -D "OUTPUT=${MOPS_UI_ZIP}"
            -P "${CMAKE_SOURCE_DIR}/cmake/PackUi.cmake"
    WORKING_DIRECTORY "${MOPS_UI_DIR}"
    DEPENDS ${MOPS_UI_SOURCES}
            "${MOPS_UI_DIR}/package.json"
            "${MOPS_UI_DIR}/index.html"
            "${MOPS_UI_DIR}/vite.config.ts"
    COMMENT "mops: building the web UI"
    VERBATIM)

add_custom_target(mops_ui DEPENDS "${MOPS_UI_ZIP}")

set(MOPS_UI_BUNDLE "${MOPS_UI_ZIP}" PARENT_SCOPE)
