# Packs the Vite output into a flat zip whose entry names are relative to dist/,
# so the resource provider can look up "index.html" and "assets/..." directly.

if(NOT EXISTS "${DIST}/index.html")
    message(FATAL_ERROR "The UI build produced no index.html in ${DIST}")
endif()

file(GLOB_RECURSE UI_FILES RELATIVE "${DIST}" "${DIST}/*")

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUTPUT}" --format=zip -- ${UI_FILES}
    WORKING_DIRECTORY "${DIST}"
    RESULT_VARIABLE result)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "Packing the UI bundle failed: ${result}")
endif()
