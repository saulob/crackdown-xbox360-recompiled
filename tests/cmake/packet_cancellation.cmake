set(_crackdown_patch_headers "${CMAKE_CURRENT_BINARY_DIR}/patch_headers")
crackdown_extract_patch_file("${CRACKDOWN_PATCH_DIR}/0186-command-processor-wait-cancellation.patch"
    "src/gpu/xenos/packet_cancellation.h" "${_crackdown_patch_headers}")
crackdown_add_test(packet_cancellation_tests SOURCES packet_cancellation_tests.cpp)
target_include_directories(packet_cancellation_tests PRIVATE "${_crackdown_patch_headers}/src")
target_compile_definitions(packet_cancellation_tests PRIVATE CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}")
