# Source-level checks of the project's use of the APIs SDK patches 0158-0163 add.
crackdown_add_test(sdk_api_users_tests SOURCES sdk_api_users_tests.cpp)
target_compile_definitions(sdk_api_users_tests PRIVATE CRACKDOWN_PATCH_DIR="${CRACKDOWN_PATCH_DIR}")
