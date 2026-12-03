# Pure-logic regression tests and headless microbenchmarks for Lote 6 GPU performance optimizations.
if(CRACKDOWN_SDK_SRC_READY AND EXISTS "${CRACKDOWN_SDK_SRC_DIR}/include/rex/bit.h")
    crackdown_add_test(lote6_gpu_performance_tests SOURCES lote6_gpu_performance_tests.cpp SDK_HEADERS)
    crackdown_use_pinned_sdk_source(lote6_gpu_performance_tests)
endif()
