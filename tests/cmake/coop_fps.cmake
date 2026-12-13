crackdown_add_test(coop_fps_tests SOURCES coop_fps_tests.cpp)
target_compile_definitions(coop_fps_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
