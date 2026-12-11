# The classifier header is read from the patch that adds it, so the test runs against the amended series before the
# SDK is prepared or rebuilt from it.
set(_crackdown_patch_headers "${CMAKE_CURRENT_BINARY_DIR}/patch_headers")
crackdown_extract_patch_file("${CRACKDOWN_PATCH_DIR}/0066-quiet-expected-file-probe-misses.patch"
    "include/rex/filesystem/expected_miss.h" "${_crackdown_patch_headers}")
crackdown_add_test(expected_miss_tests SOURCES expected_miss_tests.cpp SDK_HEADERS)
target_include_directories(expected_miss_tests SYSTEM BEFORE PRIVATE "${_crackdown_patch_headers}/include")
