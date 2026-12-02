crackdown_add_test(lote16_cpu_compat_tests
    SOURCES
        lote16_cpu_compat_tests.cpp
        ../src/cpu_features.cpp
)
target_compile_definitions(lote16_cpu_compat_tests PRIVATE
    CRACKDOWN_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set_property(SOURCE ../src/cpu_features.cpp APPEND PROPERTY COMPILE_OPTIONS
        "$<$<COMPILE_LANG_AND_ID:CXX,Clang,AppleClang,GNU>:-mno-avx;-mno-avx2;-mno-fma>")
endif()
