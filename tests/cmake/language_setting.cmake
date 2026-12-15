find_package(Threads REQUIRED)

crackdown_add_test(language_setting_tests SOURCES language_setting_tests.cpp ../src/settings_file.cpp ../src/game_files.cpp ../src/install_ownership.cpp ../src/content_fs.cpp ../src/xdvdfs.cpp SDK_HEADERS)
target_link_libraries(language_setting_tests PRIVATE Threads::Threads)
target_compile_definitions(language_setting_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
