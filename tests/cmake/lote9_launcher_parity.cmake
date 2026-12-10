set(CRACKDOWN_TEST_PAGE_ICON_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/play.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/dlc.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/display.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/graphics.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/gameplay.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/cheats.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/controls.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/online.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/achievements.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/bug-report.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/../assets/launcher/icons/about.svg"
)
set(CRACKDOWN_TEST_PAGE_ICONS_LIST "${CMAKE_CURRENT_BINARY_DIR}/page_icons_test.txt")
set(CRACKDOWN_TEST_PAGE_ICONS_CPP "${CMAKE_CURRENT_BINARY_DIR}/page_icons_test_data.cpp")
file(WRITE "${CRACKDOWN_TEST_PAGE_ICONS_LIST}" "${CRACKDOWN_TEST_PAGE_ICON_FILES}")
add_custom_command(
    OUTPUT "${CRACKDOWN_TEST_PAGE_ICONS_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DINPUT_LIST=${CRACKDOWN_TEST_PAGE_ICONS_LIST}"
        "-DOUTPUT=${CRACKDOWN_TEST_PAGE_ICONS_CPP}"
        "-DSYMBOL=kPageIconFiles"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/../src/embed_files.cmake"
    DEPENDS ${CRACKDOWN_TEST_PAGE_ICON_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/../src/embed_files.cmake"
    VERBATIM
)

find_package(Threads REQUIRED)

crackdown_add_test(lote9_launcher_parity_tests
    SOURCES
        lote9_launcher_parity_tests.cpp
        ../src/hang_report.cpp
        ../src/launcher_bug_report.cpp
        ../src/launcher_bug_report_client.cpp
        ../src/log_path.cpp
        ../src/log_retention.cpp
        ../src/updater/json.cpp
        ../src/launcher_l10n.cpp
        ../src/page_icons.cpp
        ../src/build_diagnostics.cpp
        ../src/game_files.cpp
        ../src/install_ownership.cpp
        ../src/content_fs.cpp
        ../src/xdvdfs.cpp
        ../src/stfs.cpp
        "${CRACKDOWN_TEST_PAGE_ICONS_CPP}"
)
target_link_libraries(lote9_launcher_parity_tests PRIVATE Threads::Threads)
