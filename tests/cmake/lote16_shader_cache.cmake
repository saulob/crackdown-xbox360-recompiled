crackdown_add_test(lote16_shader_cache_tests
    SOURCES
        lote16_shader_cache_tests.cpp
)
target_compile_definitions(lote16_shader_cache_tests PRIVATE
    CRACKDOWN_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
)
