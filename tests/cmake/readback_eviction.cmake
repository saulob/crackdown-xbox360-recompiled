set(_crackdown_patch_headers "${CMAKE_CURRENT_BINARY_DIR}/patch_headers")
crackdown_extract_patch_file("${CRACKDOWN_PATCH_DIR}/0189-gpu-readback-eviction-fence.patch"
    "src/gpu/xenos/readback_eviction.h" "${_crackdown_patch_headers}")
crackdown_add_test(readback_eviction_tests SOURCES readback_eviction_tests.cpp)
target_include_directories(readback_eviction_tests PRIVATE "${_crackdown_patch_headers}/src")
