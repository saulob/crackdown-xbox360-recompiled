crackdown_add_test(sdk_patch_guards_tests SOURCES sdk_patch_guards_tests.cpp)
target_compile_definitions(sdk_patch_guards_tests PRIVATE
    CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}"
    CRACKDOWN_SDK_SRC_DIR="${CRACKDOWN_SDK_SRC_DIR}"
)
