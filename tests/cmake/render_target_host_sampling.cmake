if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos/render_target_sampling.h")
    crackdown_add_test(render_target_host_sampling_tests SOURCES render_target_host_sampling_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(render_target_host_sampling_tests)
endif()
