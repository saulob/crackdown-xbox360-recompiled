# Pure-logic regression tests and headless microbenchmarks for Lote 6 GPU performance optimizations.
set(_lote6_sdk_include "${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src/include")
if(EXISTS "${_lote6_sdk_include}/rex/math.h")
    crackdown_add_test(lote6_gpu_performance_tests SOURCES lote6_gpu_performance_tests.cpp)
    target_include_directories(lote6_gpu_performance_tests PRIVATE "${_lote6_sdk_include}")
    target_compile_definitions(lote6_gpu_performance_tests PRIVATE
        CRACKDOWN_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../patches/rexglue-sdk"
        CRACKDOWN_SDK_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src"
        CRACKDOWN_GENERATED_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../generated"
    )
endif()
