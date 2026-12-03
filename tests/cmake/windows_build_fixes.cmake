# Source-level checks of the Windows Release build fixes: launcher C++23, VsDevCmd PATH, SDL3 linker options, toml++.
crackdown_add_test(windows_build_fixes_tests SOURCES windows_build_fixes_tests.cpp)
target_compile_definitions(windows_build_fixes_tests PRIVATE CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}" CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
