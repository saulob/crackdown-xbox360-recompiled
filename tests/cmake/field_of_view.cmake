crackdown_add_test(field_of_view_tests SOURCES field_of_view_tests.cpp ../src/launcher_l10n.cpp ../src/settings_file.cpp
    ../third_party/trg-launcher/src/settings.cpp SDK_HEADERS)
target_compile_definitions(field_of_view_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
target_include_directories(field_of_view_tests PRIVATE "${CRACKDOWN_REPO_ROOT}/third_party/trg-launcher/include")
