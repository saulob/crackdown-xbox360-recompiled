# Exercises the production device_loss.h policy from patches/rexglue-sdk/0113 and Lote 2 patch guards.
set(_lote2_sdk_include "${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src/include")
if(EXISTS "${_lote2_sdk_include}/rex/graphics/device_loss.h")
    crackdown_add_test(lote2_gpu_hardening_tests SOURCES lote2_gpu_hardening_tests.cpp)
    target_include_directories(lote2_gpu_hardening_tests PRIVATE "${_lote2_sdk_include}")
    target_compile_definitions(lote2_gpu_hardening_tests PRIVATE CRACKDOWN_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../patches/rexglue-sdk")
endif()
