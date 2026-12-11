if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos/performance_summary.h")
    crackdown_add_test(gpu_performance_summary_tests SOURCES gpu_performance_summary_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(gpu_performance_summary_tests)
endif()
