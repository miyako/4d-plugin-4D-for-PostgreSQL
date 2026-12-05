# Fails the build unless SOURCE_DIR is checked out at the EXPECTED commit.
# Used to bind the shallow clone of a release tag to its pinned commit.
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SOURCE_DIR}" rev-parse HEAD
                OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
if(NOT rc EQUAL 0 OR NOT actual STREQUAL EXPECTED)
    message(FATAL_ERROR "Pinned source mismatch in ${SOURCE_DIR}: expected ${EXPECTED}, got '${actual}'")
endif()
message(STATUS "Verified ${SOURCE_DIR} at ${actual}")
