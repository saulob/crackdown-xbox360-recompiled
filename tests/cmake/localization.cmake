set(CRACKDOWN_TEST_PTBR_CATALOG_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/game_strings.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/game_strings_dlc.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/subtitles.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/scenes.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/dlc_scenes.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/credits.tsv"
    "${CMAKE_CURRENT_SOURCE_DIR}/../localization/pt-BR/achievements.tsv"
)
set(CRACKDOWN_TEST_PTBR_CATALOG_LIST "${CMAKE_CURRENT_BINARY_DIR}/ptbr_catalogs_test.txt")
set(CRACKDOWN_TEST_PTBR_CATALOG_CPP "${CMAKE_CURRENT_BINARY_DIR}/ptbr_catalogs_test_data.cpp")
file(WRITE "${CRACKDOWN_TEST_PTBR_CATALOG_LIST}" "${CRACKDOWN_TEST_PTBR_CATALOG_FILES}")
add_custom_command(
    OUTPUT "${CRACKDOWN_TEST_PTBR_CATALOG_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT_LIST=${CRACKDOWN_TEST_PTBR_CATALOG_LIST}"
        "-DOUTPUT=${CRACKDOWN_TEST_PTBR_CATALOG_CPP}"
        "-DSYMBOL=kPtBrCatalogFiles"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/../src/embed_files.cmake"
    DEPENDS ${CRACKDOWN_TEST_PTBR_CATALOG_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/../src/embed_files.cmake"
    VERBATIM
)

crackdown_add_test(localization_tests
    SOURCES
        localization_tests.cpp
        ../src/localization/online_names.cpp
        ../src/localization/pt_br_resources.cpp
        ../src/localization/text_catalog.cpp
        ../src/localization/text_formats.cpp
        ../src/localization/xur_text.cpp
        ../src/localization/xur_layout.cpp
        ../src/localization/xur_menu.cpp
        "${CRACKDOWN_TEST_PTBR_CATALOG_CPP}"
)
target_compile_definitions(localization_tests PRIVATE CRACKDOWN_REPO_ROOT="${CRACKDOWN_REPO_ROOT}")
