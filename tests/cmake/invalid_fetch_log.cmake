# The tracker header is private to the patched SDK source tree (src/gpu/xenos).
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos/pipeline/texture/invalid_fetch_log.h")
    crackdown_add_test(invalid_fetch_log_tests SOURCES invalid_fetch_log_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(invalid_fetch_log_tests)
endif()
