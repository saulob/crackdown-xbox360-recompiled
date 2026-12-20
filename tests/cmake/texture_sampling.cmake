if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos/pipeline/shader/title_lod_bias.h")
    crackdown_add_test(texture_sampling_tests
        SOURCES texture_sampling_tests.cpp
                "${CRACKDOWN_SDK_SRC_DIR}/src/xenos/texture_layout.cpp"
                "${CRACKDOWN_SDK_SRC_DIR}/src/xenos/texture_info_format.cpp"
        SDK_HEADERS)
    crackdown_use_pinned_sdk_source(texture_sampling_tests)
endif()
