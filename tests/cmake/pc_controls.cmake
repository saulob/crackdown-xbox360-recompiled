crackdown_add_test(pc_controls_tests SOURCES pc_controls_tests.cpp SDK_HEADERS)
target_include_directories(pc_controls_tests PRIVATE "${CRACKDOWN_SRC_DIR}/../third_party/trg-launcher/include")

# The wheel pulse header is private to the patched SDK source tree (src/hid).
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/hid/wheel_pulse.h")
    crackdown_add_test(wheel_pulse_tests SOURCES wheel_pulse_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(wheel_pulse_tests)
endif()
