crackdown_add_test(stored_settings_tests SOURCES stored_settings_tests.cpp ../src/settings_file.cpp
    ../third_party/trg-launcher/src/settings.cpp SDK_HEADERS)
target_compile_definitions(stored_settings_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
target_include_directories(stored_settings_tests PRIVATE "${CRACKDOWN_REPO_ROOT}/third_party/trg-launcher/include")
