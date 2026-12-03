# Exercises the production device_loss.h policy (private gpu/xenos header) and the Lote 2 patch guards.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/src/gpu/xenos/device_loss.h")
    crackdown_add_test(lote2_gpu_hardening_tests SOURCES lote2_gpu_hardening_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(lote2_gpu_hardening_tests)
endif()
