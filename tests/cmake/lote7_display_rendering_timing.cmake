# Pure-logic regression tests for Lote 7 (frame pacing, presentation, display, True Ultrawide, high-res rendering).
crackdown_add_test(lote7_display_rendering_timing_tests SOURCES lote7_display_rendering_timing_tests.cpp)
target_compile_definitions(lote7_display_rendering_timing_tests PRIVATE
    CRACKDOWN_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../patches/rexglue-sdk"
    CRACKDOWN_SDK_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../out/rexglue-sdk-src"
)
