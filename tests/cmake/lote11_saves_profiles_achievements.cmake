crackdown_add_test(lote11_saves_profiles_achievements_tests
    SOURCES
        lote11_saves_profiles_achievements_tests.cpp
        ../src/user_data.cpp
        ../src/save_compat.cpp
        ../src/save_generation.cpp
        ../src/launcher_achievements.cpp
        ../src/launcher_l10n.cpp
    SDK_HEADERS
)
target_compile_definitions(lote11_saves_profiles_achievements_tests PRIVATE
    CRACKDOWN_PATCH_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../patches/rexglue-sdk"
    CRACKDOWN_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
)
