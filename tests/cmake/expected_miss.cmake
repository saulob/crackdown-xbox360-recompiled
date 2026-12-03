# The classifier header ships in the patched SDK source tree the build prepares.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/include/rex/filesystem/expected_miss.h")
    crackdown_add_test(expected_miss_tests SOURCES expected_miss_tests.cpp SDK_HEADERS)
endif()
